#include "export.hpp"

#include "subtitle_renderer.hpp"
#include "../media/media.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace cf {
namespace {

std::string avError(int err) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(err, buf, sizeof buf);
    return std::string(buf);
}

// The H.264 encoders this build tries, in order.
//
// On Android the platform encoder comes first: MediaCodec is the hardware path a
// phone can afford, and FFmpeg's h264_mediacodec wrapper drives it. It is only
// used when this FFmpeg was built with --enable-mediacodec and the encoder takes
// the planar frames the renderer produces; anything else falls back to openh264,
// which is what every platform used before this was wired. libx264 is GPL and is
// only reachable when the build opts in.
std::vector<std::string> h264Candidates() {
    std::vector<std::string> out;
#if defined(CLIPFORGE_HAVE_MEDIACODEC)
    out.push_back("h264_mediacodec");
#endif
    out.push_back("libopenh264");
#ifdef CLIPFORGE_ALLOW_GPL_ENCODERS
    out.push_back("libx264");
#endif
    return out;
}

// A hardware encoder that only accepts surface frames cannot be fed from here:
// the renderer produces ordinary YUV420P in memory. Such an encoder is skipped
// rather than opened and fed frames it will reject.
bool encoderTakesPlanarFrames(const AVCodec* codec) {
    if (!codec->pix_fmts) return true;  // no published list: let avcodec_open2 decide
    for (const AVPixelFormat* p = codec->pix_fmts; *p != AV_PIX_FMT_NONE; ++p)
        if (*p == AV_PIX_FMT_YUV420P) return true;
    return false;
}

struct Session {
    AVFormatContext* in = nullptr;
    AVFormatContext* out = nullptr;
    AVCodecContext* vDec = nullptr;
    AVCodecContext* aDec = nullptr;
    AVCodecContext* vEnc = nullptr;
    AVCodecContext* aEnc = nullptr;
    SwsContext* toRgba = nullptr;
    SwsContext* toYuv = nullptr;
    SwrContext* swr = nullptr;
    AVAudioFifo* fifo = nullptr;
    AVFrame* decoded = nullptr;
    AVFrame* rgba = nullptr;
    AVFrame* yuv = nullptr;
    AVFrame* audioFrame = nullptr;
    AVPacket* pkt = nullptr;

    ~Session() {
        if (fifo) av_audio_fifo_free(fifo);
        if (swr) swr_free(&swr);
        if (toRgba) sws_freeContext(toRgba);
        if (toYuv) sws_freeContext(toYuv);
        av_frame_free(&decoded);
        av_frame_free(&rgba);
        av_frame_free(&yuv);
        av_frame_free(&audioFrame);
        av_packet_free(&pkt);
        avcodec_free_context(&vDec);
        avcodec_free_context(&aDec);
        avcodec_free_context(&vEnc);
        avcodec_free_context(&aEnc);
        if (out) {
            if (out->pb) avio_closep(&out->pb);
            avformat_free_context(out);
            out = nullptr;
        }
        if (in) avformat_close_input(&in);
    }
};

ExportResult runExport(ExportSettings s, Session& c, const ExportProgress& progress,
                       const ExportCancel& cancel) {
    ExportResult res;
    auto fail = [&res](const std::string& msg) {
        res.status = ExportStatus::Failed;
        res.error = msg;
        return res;
    };

    if (s.input.empty() || s.output.empty()) return fail("input and output paths are required");
    if (s.outMs <= s.inMs) return fail("the export range is empty");

    MediaInfo info;
    std::string probeError;
    if (!probeMedia(s.input, info, &probeError)) return fail(probeError);
    if (s.outMs > info.durationMs && info.durationMs > 0) s.outMs = info.durationMs;
    if (s.outMs <= s.inMs) return fail("the export range is outside the file");

    const int W = s.width > 0 ? s.width : info.width;
    const int H = s.height > 0 ? s.height : info.height;
    const int fps = s.fps > 0 ? s.fps : std::max(1, int(info.fps + 0.5));

    // ---- input ------------------------------------------------------------
    int rc = avformat_open_input(&c.in, s.input.c_str(), nullptr, nullptr);
    if (rc < 0) return fail("cannot open " + s.input + ": " + avError(rc));
    rc = avformat_find_stream_info(c.in, nullptr);
    if (rc < 0) return fail("cannot read stream information: " + avError(rc));

    const int vIdx = av_find_best_stream(c.in, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (vIdx < 0) return fail("no video stream in " + s.input);
    const int aIdx = av_find_best_stream(c.in, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    AVStream* vst = c.in->streams[vIdx];

    const AVCodec* vdec = avcodec_find_decoder(vst->codecpar->codec_id);
    if (!vdec) return fail("no decoder for the source video codec");
    c.vDec = avcodec_alloc_context3(vdec);
    if (!c.vDec) return fail("cannot allocate the video decoder");
    rc = avcodec_parameters_to_context(c.vDec, vst->codecpar);
    if (rc < 0) return fail("cannot configure the video decoder: " + avError(rc));
    rc = avcodec_open2(c.vDec, vdec, nullptr);
    if (rc < 0) return fail("cannot open the video decoder: " + avError(rc));

    // ---- output -----------------------------------------------------------
    rc = avformat_alloc_output_context2(&c.out, nullptr, "mp4", s.output.c_str());
    if (rc < 0 || !c.out) return fail("cannot create an MP4 muxer");

    // ---- the H.264 encoder ------------------------------------------------
    // Every candidate is tried in turn. One that this FFmpeg does not carry, or
    // that cannot take planar frames, or that refuses to open, is skipped and
    // named in the error if nothing else works - so a phone that cannot give us
    // MediaCodec still exports, and the log says which encoder it used.
    const AVCodec* vcodec = nullptr;
    std::string encoderName;
    std::string skipped;
    for (const std::string& candidate : h264Candidates()) {
        const AVCodec* codec = avcodec_find_encoder_by_name(candidate.c_str());
        if (!codec) {
            skipped += candidate + " is not in this FFmpeg build; ";
            continue;
        }
        if (!encoderTakesPlanarFrames(codec)) {
            skipped += candidate + " wants hardware frames; ";
            continue;
        }
        c.vEnc = avcodec_alloc_context3(codec);
        if (!c.vEnc) {
            skipped += candidate + " could not be allocated; ";
            continue;
        }
        c.vEnc->width = W;
        c.vEnc->height = H;
        c.vEnc->time_base = AVRational{1, fps};
        c.vEnc->framerate = AVRational{fps, 1};
        c.vEnc->pix_fmt = AV_PIX_FMT_YUV420P;
        c.vEnc->bit_rate = int64_t(s.videoBitrateKbps) * 1000;
        c.vEnc->gop_size = fps * 2;
        c.vEnc->max_b_frames = 0;
        if (c.out->oformat->flags & AVFMT_GLOBALHEADER) c.vEnc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        rc = avcodec_open2(c.vEnc, codec, nullptr);
        if (rc < 0) {
            skipped += candidate + " failed to open (" + avError(rc) + "); ";
            avcodec_free_context(&c.vEnc);
            continue;
        }
        vcodec = codec;
        encoderName = candidate;
        break;
    }
    if (!vcodec)
        return fail("no usable H.264 encoder: " + skipped +
                    "build FFmpeg with libopenh264, or configure with "
                    "-DCLIPFORGE_ALLOW_GPL_ENCODERS=ON to use libx264 and accept GPL terms.");

    AVStream* ovst = avformat_new_stream(c.out, nullptr);
    if (!ovst) return fail("cannot add the output video stream");
    ovst->time_base = c.vEnc->time_base;
    rc = avcodec_parameters_from_context(ovst->codecpar, c.vEnc);
    if (rc < 0) return fail("cannot describe the output video stream: " + avError(rc));

    AVStream* oast = nullptr;
    if (aIdx >= 0) {
        AVStream* ast = c.in->streams[aIdx];
        const AVCodec* adec = avcodec_find_decoder(ast->codecpar->codec_id);
        if (adec) {
            c.aDec = avcodec_alloc_context3(adec);
            if (c.aDec && avcodec_parameters_to_context(c.aDec, ast->codecpar) >= 0 &&
                avcodec_open2(c.aDec, adec, nullptr) >= 0) {
                const AVCodec* aac = avcodec_find_encoder(AV_CODEC_ID_AAC);
                if (aac) {
                    c.aEnc = avcodec_alloc_context3(aac);
                    c.aEnc->sample_fmt = AV_SAMPLE_FMT_FLTP;
                    c.aEnc->sample_rate = 48000;
                    av_channel_layout_default(&c.aEnc->ch_layout, 2);
                    c.aEnc->bit_rate = int64_t(s.audioBitrateKbps) * 1000;
                    c.aEnc->time_base = AVRational{1, 48000};
                    if (c.out->oformat->flags & AVFMT_GLOBALHEADER)
                        c.aEnc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
                    if (avcodec_open2(c.aEnc, aac, nullptr) >= 0) {
                        oast = avformat_new_stream(c.out, nullptr);
                        oast->time_base = c.aEnc->time_base;
                        if (avcodec_parameters_from_context(oast->codecpar, c.aEnc) < 0) oast = nullptr;
                    } else {
                        avcodec_free_context(&c.aEnc);
                    }
                }
            } else {
                avcodec_free_context(&c.aDec);
            }
        }
    }

    rc = avio_open(&c.out->pb, s.output.c_str(), AVIO_FLAG_WRITE);
    if (rc < 0) return fail("cannot create " + s.output + ": " + avError(rc));
    rc = avformat_write_header(c.out, nullptr);
    if (rc < 0) return fail("cannot write the MP4 header: " + avError(rc));

    // ---- frame buffers ----------------------------------------------------
    c.decoded = av_frame_alloc();
    c.rgba = av_frame_alloc();
    c.yuv = av_frame_alloc();
    c.pkt = av_packet_alloc();
    if (!c.decoded || !c.rgba || !c.yuv || !c.pkt) return fail("cannot allocate frame buffers");

    c.rgba->format = AV_PIX_FMT_RGBA;
    c.rgba->width = W;
    c.rgba->height = H;
    rc = av_frame_get_buffer(c.rgba, 32);
    if (rc < 0) return fail("cannot allocate the RGBA frame: " + avError(rc));

    c.yuv->format = AV_PIX_FMT_YUV420P;
    c.yuv->width = W;
    c.yuv->height = H;
    rc = av_frame_get_buffer(c.yuv, 32);
    if (rc < 0) return fail("cannot allocate the encoder frame: " + avError(rc));

    const int srcW = vst->codecpar->width;
    const int srcH = vst->codecpar->height;
    const AVPixelFormat srcFmt = c.vDec->pix_fmt != AV_PIX_FMT_NONE
                                     ? c.vDec->pix_fmt
                                     : AVPixelFormat(vst->codecpar->format);
    c.toRgba = sws_getContext(srcW, srcH, srcFmt, W, H, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr,
                              nullptr, nullptr);
    c.toYuv = sws_getContext(W, H, AV_PIX_FMT_RGBA, W, H, AV_PIX_FMT_YUV420P, SWS_BILINEAR, nullptr,
                             nullptr, nullptr);
    if (!c.toRgba || !c.toYuv) return fail("cannot create the pixel format converters");

    SubtitleRenderer subs;
    if (!s.assText.empty()) {
        std::string subError;
        if (!subs.init(W, H, s.assText, s.fontFile, s.fontDir, &subError)) return fail(subError);
    }

    const int64_t inMs = s.inMs;
    const int64_t outMs = s.outMs;
    const int64_t expected = std::max<int64_t>(1, (outMs - inMs) * fps / 1000);
    int64_t lastIndex = -1;

    auto drainVideo = [&]() -> bool {
        while (true) {
            const int r = avcodec_receive_packet(c.vEnc, c.pkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return true;
            if (r < 0) return false;
            c.pkt->stream_index = ovst->index;
            av_packet_rescale_ts(c.pkt, c.vEnc->time_base, ovst->time_base);
            const int w = av_interleaved_write_frame(c.out, c.pkt);
            av_packet_unref(c.pkt);
            if (w < 0) return false;
        }
    };

    auto encodeFrame = [&](AVFrame* src, int64_t tMs) -> bool {
        if (src->width != srcW || src->height != srcH) return false;
        sws_scale(c.toRgba, src->data, src->linesize, 0, srcH, c.rgba->data, c.rgba->linesize);
        if (subs.valid()) subs.render(c.rgba->data[0], W, H, tMs - inMs);
        if (av_frame_make_writable(c.yuv) < 0) return false;
        sws_scale(c.toYuv, c.rgba->data, c.rgba->linesize, 0, H, c.yuv->data, c.yuv->linesize);

        const int64_t index = (tMs - inMs) * fps / 1000;
        if (index <= lastIndex) return true;
        lastIndex = index;
        c.yuv->pts = index;
        if (avcodec_send_frame(c.vEnc, c.yuv) < 0) return false;
        ++res.framesWritten;
        if (progress) progress(std::min(1.0, double(res.framesWritten) / double(expected)));
        return drainVideo();
    };

    // ---- video pass -------------------------------------------------------
    rc = av_seek_frame(c.in, vIdx, av_rescale_q(inMs, AVRational{1, 1000}, vst->time_base),
                       AVSEEK_FLAG_BACKWARD);
    if (rc < 0) return fail("cannot seek to " + std::to_string(inMs) + " ms: " + avError(rc));
    avcodec_flush_buffers(c.vDec);

    bool videoDone = false;
    bool cancelled = false;
    while (!videoDone) {
        if (cancel && cancel()) {
            cancelled = true;
            break;
        }
        const int r = av_read_frame(c.in, c.pkt);
        if (r < 0) break;
        if (c.pkt->stream_index != vIdx) {
            av_packet_unref(c.pkt);
            continue;
        }
        const int sent = avcodec_send_packet(c.vDec, c.pkt);
        av_packet_unref(c.pkt);
        if (sent < 0) break;
        while (true) {
            const int got = avcodec_receive_frame(c.vDec, c.decoded);
            if (got == AVERROR(EAGAIN) || got == AVERROR_EOF) break;
            if (got < 0) {
                videoDone = true;
                break;
            }
            int64_t pts = c.decoded->best_effort_timestamp;
            if (pts == AV_NOPTS_VALUE) pts = c.decoded->pts;
            const int64_t tMs = pts == AV_NOPTS_VALUE
                                    ? -1
                                    : av_rescale_q(pts, vst->time_base, AVRational{1, 1000});
            if (tMs >= inMs && tMs < outMs) {
                if (!encodeFrame(c.decoded, tMs)) {
                    av_frame_unref(c.decoded);
                    return fail("the H.264 encoder rejected a frame");
                }
            }
            const bool past = tMs >= outMs;
            av_frame_unref(c.decoded);
            if (past) {
                videoDone = true;
                break;
            }
        }
    }

    if (cancelled) {
        res.status = ExportStatus::Cancelled;
        return res;
    }

    avcodec_send_frame(c.vEnc, nullptr);
    if (!drainVideo()) return fail("cannot finish the video stream");

    // ---- audio pass -------------------------------------------------------
    if (oast && c.aDec && c.aEnc) {
        AVStream* ast = c.in->streams[aIdx];
        const int frameSize = c.aEnc->frame_size > 0 ? c.aEnc->frame_size : 1024;
        if (c.aEnc->ch_layout.nb_channels <= 0 ||
            c.aEnc->ch_layout.nb_channels > AV_NUM_DATA_POINTERS)
            return fail("unsupported output channel count");
        c.fifo = av_audio_fifo_alloc(AV_SAMPLE_FMT_FLTP, c.aEnc->ch_layout.nb_channels, 1);
        if (!c.fifo) return fail("cannot allocate the audio buffer");
        c.audioFrame = av_frame_alloc();
        if (!c.audioFrame) return fail("cannot allocate the audio frame");

        rc = swr_alloc_set_opts2(&c.swr, &c.aEnc->ch_layout, c.aEnc->sample_fmt, c.aEnc->sample_rate,
                                 &c.aDec->ch_layout, c.aDec->sample_fmt, c.aDec->sample_rate, 0,
                                 nullptr);
        if (rc < 0 || !c.swr) return fail("cannot create the audio converter");
        rc = swr_init(c.swr);
        if (rc < 0) return fail("cannot initialise the audio converter: " + avError(rc));

        rc = av_seek_frame(c.in, aIdx, av_rescale_q(inMs, AVRational{1, 1000}, ast->time_base),
                           AVSEEK_FLAG_BACKWARD);
        if (rc < 0) return fail("cannot seek the audio stream: " + avError(rc));
        avcodec_flush_buffers(c.aDec);

        auto drainAudio = [&](bool flushAll) -> bool {
            while (true) {
                const int queued = av_audio_fifo_size(c.fifo);
                if (queued < frameSize && !(flushAll && queued > 0)) return true;
                AVFrame* f = c.audioFrame;
                av_frame_unref(f);
                f->nb_samples = std::min(frameSize, queued);
                f->format = c.aEnc->sample_fmt;
                f->sample_rate = c.aEnc->sample_rate;
                av_channel_layout_copy(&f->ch_layout, &c.aEnc->ch_layout);
                if (av_frame_get_buffer(f, 0) < 0) return false;
                if (av_audio_fifo_read(c.fifo, reinterpret_cast<void**>(f->data), f->nb_samples) <
                    f->nb_samples)
                    return false;
                f->pts = res.audioSamples;
                res.audioSamples += f->nb_samples;
                if (avcodec_send_frame(c.aEnc, f) < 0) return false;
                while (true) {
                    const int r = avcodec_receive_packet(c.aEnc, c.pkt);
                    if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
                    if (r < 0) return false;
                    c.pkt->stream_index = oast->index;
                    av_packet_rescale_ts(c.pkt, c.aEnc->time_base, oast->time_base);
                    const int w = av_interleaved_write_frame(c.out, c.pkt);
                    av_packet_unref(c.pkt);
                    if (w < 0) return false;
                }
            }
        };

        bool audioDone = false;
        while (!audioDone) {
            if (cancel && cancel()) {
                res.status = ExportStatus::Cancelled;
                return res;
            }
            const int r = av_read_frame(c.in, c.pkt);
            if (r < 0) break;
            if (c.pkt->stream_index != aIdx) {
                av_packet_unref(c.pkt);
                continue;
            }
            const int sent = avcodec_send_packet(c.aDec, c.pkt);
            av_packet_unref(c.pkt);
            if (sent < 0) break;
            while (true) {
                const int got = avcodec_receive_frame(c.aDec, c.decoded);
                if (got == AVERROR(EAGAIN) || got == AVERROR_EOF) break;
                if (got < 0) {
                    audioDone = true;
                    break;
                }
                int64_t pts = c.decoded->best_effort_timestamp;
                if (pts == AV_NOPTS_VALUE) pts = c.decoded->pts;
                const int64_t tMs = pts == AV_NOPTS_VALUE
                                        ? inMs
                                        : av_rescale_q(pts, ast->time_base, AVRational{1, 1000});
                const int converted = swr_get_out_samples(c.swr, c.decoded->nb_samples);
                if (converted <= 0) {
                    av_frame_unref(c.decoded);
                    continue;
                }
                uint8_t** planes = nullptr;
                if (av_samples_alloc_array_and_samples(&planes, nullptr,
                                                       c.aEnc->ch_layout.nb_channels, converted,
                                                       AV_SAMPLE_FMT_FLTP, 0) < 0) {
                    av_frame_unref(c.decoded);
                    return fail("cannot allocate the resampled audio buffer");
                }
                const int produced = swr_convert(c.swr, planes, converted,
                                                 (const uint8_t**)c.decoded->data,
                                                 c.decoded->nb_samples);
                int64_t skip = 0;
                int64_t keep = produced;
                if (tMs < inMs) {
                    skip = (inMs - tMs) * c.aEnc->sample_rate / 1000;
                    if (skip > produced) skip = produced;
                    keep = produced - skip;
                }
                if (tMs + (produced * 1000) / c.aEnc->sample_rate > outMs) {
                    const int64_t allowed = (outMs - tMs) * c.aEnc->sample_rate / 1000 - skip;
                    if (allowed < keep) keep = std::max<int64_t>(0, allowed);
                }
                if (keep > 0) {
                    // Shifted channel pointers live in their own array: planes[0]
                    // must stay the allocation base so the free below is valid.
                    uint8_t* shifted[AV_NUM_DATA_POINTERS] = {nullptr};
                    for (int ch = 0; ch < c.aEnc->ch_layout.nb_channels; ++ch)
                        shifted[ch] = planes[ch] + skip * sizeof(float);
                    if (av_audio_fifo_write(c.fifo, reinterpret_cast<void**>(shifted), int(keep)) <
                        keep) {
                        av_freep(&planes[0]);
                        av_freep(&planes);
                        av_frame_unref(c.decoded);
                        return fail("cannot buffer the audio samples");
                    }
                }
                av_freep(&planes[0]);
                av_freep(&planes);
                const bool past = tMs >= outMs;
                av_frame_unref(c.decoded);
                if (!drainAudio(false)) return fail("the AAC encoder rejected a frame");
                if (past) {
                    audioDone = true;
                    break;
                }
            }
        }
        if (!drainAudio(true)) return fail("cannot finish the audio stream");
        avcodec_send_frame(c.aEnc, nullptr);
        while (true) {
            const int r = avcodec_receive_packet(c.aEnc, c.pkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
            if (r < 0) break;
            c.pkt->stream_index = oast->index;
            av_packet_rescale_ts(c.pkt, c.aEnc->time_base, oast->time_base);
            av_interleaved_write_frame(c.out, c.pkt);
            av_packet_unref(c.pkt);
        }
    }

    rc = av_write_trailer(c.out);
    if (rc < 0) return fail("cannot finish the MP4: " + avError(rc));

    if (res.framesWritten == 0) return fail("no frame was encoded for this range");

    res.status = ExportStatus::Ok;
    res.width = W;
    res.height = H;
    res.fps = fps;
    res.videoEncoder = encoderName;
    res.audioEncoder = oast ? "aac" : "";
    return res;
}

} // namespace

ExportResult exportClip(const ExportSettings& settings, const ExportProgress& progress,
                        const ExportCancel& cancel) {
    ExportResult result;
    {
        Session session;
        result = runExport(settings, session, progress, cancel);
    }
    if (result.status != ExportStatus::Ok) std::remove(settings.output.c_str());
    return result;
}

} // namespace cf
