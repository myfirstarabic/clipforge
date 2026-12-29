#include "timeline_export.hpp"

#include "encoders.hpp"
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
#include <cmath>
#include <deque>
#include <cstdio>
#include <cstring>

namespace cf {
namespace {

constexpr int kAudioRate = 48000;

// Output frame and sample counts come from the timeline clock, not from the
// sources: that is what keeps a cut on the frame the project says it is on, even
// when the two files have different frame rates.
int64_t framesAt(int64_t ms, int fps) { return llround(double(ms) * double(fps) / 1000.0); }
int64_t samplesAt(int64_t ms) { return llround(double(ms) * double(kAudioRate) / 1000.0); }

struct Input {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* vDec = nullptr;
    AVCodecContext* aDec = nullptr;
    AVStream* vst = nullptr;
    AVStream* ast = nullptr;
    int vIdx = -1;
    int aIdx = -1;

    ~Input() {
        if (vDec) avcodec_free_context(&vDec);
        if (aDec) avcodec_free_context(&aDec);
        if (fmt) avformat_close_input(&fmt);
    }

    bool open(const std::string& path, bool wantAudio, std::string* error) {
        int rc = avformat_open_input(&fmt, path.c_str(), nullptr, nullptr);
        if (rc < 0) {
            *error = "cannot open " + path + ": " + avError(rc);
            return false;
        }
        rc = avformat_find_stream_info(fmt, nullptr);
        if (rc < 0) {
            *error = "cannot read the stream information of " + path + ": " + avError(rc);
            return false;
        }
        vIdx = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (vIdx >= 0) {
            vst = fmt->streams[vIdx];
            const AVCodec* dec = avcodec_find_decoder(vst->codecpar->codec_id);
            if (!dec) {
                *error = "no decoder for the video codec in " + path;
                return false;
            }
            vDec = avcodec_alloc_context3(dec);
            if (!vDec || avcodec_parameters_to_context(vDec, vst->codecpar) < 0 ||
                avcodec_open2(vDec, dec, nullptr) < 0) {
                *error = "cannot open the video decoder for " + path;
                return false;
            }
        }
        if (!wantAudio) return true;
        aIdx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (aIdx < 0) return true;  // a silent file is allowed
        ast = fmt->streams[aIdx];
        const AVCodec* adec = avcodec_find_decoder(ast->codecpar->codec_id);
        if (!adec) {
            aIdx = -1;
            return true;
        }
        aDec = avcodec_alloc_context3(adec);
        if (!aDec || avcodec_parameters_to_context(aDec, ast->codecpar) < 0 ||
            avcodec_open2(aDec, adec, nullptr) < 0) {
            avcodec_free_context(&aDec);
            aIdx = -1;
            ast = nullptr;
        }
        return true;
    }
};

struct Session {
    AVFormatContext* out = nullptr;
    AVCodecContext* vEnc = nullptr;
    AVCodecContext* aEnc = nullptr;
    AVStream* ovst = nullptr;
    AVStream* oast = nullptr;
    AVFrame* rgba = nullptr;
    AVFrame* yuv = nullptr;
    AVFrame* audioFrame = nullptr;
    AVPacket* pkt = nullptr;
    SwsContext* toYuv = nullptr;
    SwrContext* swr = nullptr;
    AVAudioFifo* fifo = nullptr;
    SubtitleRenderer subs;
    // The frame index each sent frame should carry. openh264 numbers packets with
    // its own counter, so the encoder's pts is thrown away and this queue puts the
    // timeline's own numbering back on the packet - which is what keeps a cut on
    // the frame the project says it is on, gaps included.
    std::deque<int64_t> pendingPts;
    int W = 0;
    int H = 0;
    int fps = 25;

    ~Session() {
        if (fifo) av_audio_fifo_free(fifo);
        if (swr) swr_free(&swr);
        if (toYuv) sws_freeContext(toYuv);
        if (rgba) av_frame_free(&rgba);
        if (yuv) av_frame_free(&yuv);
        if (audioFrame) av_frame_free(&audioFrame);
        if (pkt) av_packet_free(&pkt);
        if (vEnc) avcodec_free_context(&vEnc);
        if (aEnc) avcodec_free_context(&aEnc);
        if (out) {
            if (out->pb) avio_closep(&out->pb);
            avformat_free_context(out);
        }
    }
};

TimelineExportResult runExport(const TimelineExportSettings& s, Session& c,
                               const ExportProgress& progress, const ExportCancel& cancel) {
    TimelineExportResult res;
    bool cancelled = false;
    auto fail = [&](const std::string& message) {
        res.status = TimelineExportStatus::Failed;
        res.error = message;
        return res;
    };

    if (s.segments.empty()) return fail("the timeline has no clip to export");
    c.fps = s.fps > 0 ? s.fps : 25;
    int W = s.width;
    int H = s.height;
    if (W <= 0 || H <= 0) {
        for (const TimelineSegment& seg : s.segments) {
            if (seg.source.empty()) continue;
            MediaInfo info;
            std::string probeError;
            if (!probeMedia(seg.source, info, &probeError)) return fail(probeError);
            if (info.width > 0 && info.height > 0) {
                W = info.width;
                H = info.height;
                break;
            }
        }
    }
    if (W <= 0 || H <= 0) return fail("cannot tell the output size: no segment has a video stream");
    c.W = W;
    c.H = H;

    int64_t totalMs = s.totalMs;
    if (totalMs <= 0) {
        for (const TimelineSegment& seg : s.segments)
            totalMs = std::max(totalMs, seg.timelineStartMs + seg.durationMs);
    }
    if (totalMs <= 0) return fail("the timeline has no duration");
    const int64_t expected = std::max<int64_t>(1, framesAt(totalMs, c.fps));

    // ---- output -----------------------------------------------------------
    int rc = avformat_alloc_output_context2(&c.out, nullptr, "mp4", s.output.c_str());
    if (rc < 0 || !c.out) return fail("cannot create an MP4 muxer");

    const AVCodec* vcodec = nullptr;
    std::string encoderName;
    std::string skipped;
    for (const std::string& candidate : h264Candidates()) {
        const AVCodec* codec = avcodec_find_encoder_by_name(candidate.c_str());
        if (!codec) {
            skipped += candidate + " is not in this FFmpeg build; ";
            continue;
        }
        c.vEnc = avcodec_alloc_context3(codec);
        if (!c.vEnc) {
            skipped += candidate + " could not be allocated; ";
            continue;
        }
        c.vEnc->width = W;
        c.vEnc->height = H;
        c.vEnc->time_base = AVRational{1, c.fps};
        c.vEnc->framerate = AVRational{c.fps, 1};
        c.vEnc->pix_fmt = AV_PIX_FMT_YUV420P;
        c.vEnc->bit_rate = int64_t(s.videoBitrateKbps) * 1000;
        c.vEnc->gop_size = c.fps * 2;
        c.vEnc->max_b_frames = 0;
        if (c.out->oformat->flags & AVFMT_GLOBALHEADER) c.vEnc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        rc = avcodec_open2(c.vEnc, codec, nullptr);
        if (rc < 0) {
            skipped += candidate + " failed to open (" + avError(rc) + "); ";
            avcodec_free_context(&c.vEnc);
            continue;
        }
        if (c.vEnc->pix_fmt != AV_PIX_FMT_YUV420P) {
            skipped += candidate + " needs frames this renderer cannot produce; ";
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

    c.ovst = avformat_new_stream(c.out, nullptr);
    if (!c.ovst) return fail("cannot add the output video stream");
    c.ovst->time_base = c.vEnc->time_base;
    rc = avcodec_parameters_from_context(c.ovst->codecpar, c.vEnc);
    if (rc < 0) return fail("cannot describe the output video stream: " + avError(rc));

    const AVCodec* aac = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (aac) {
        c.aEnc = avcodec_alloc_context3(aac);
        if (c.aEnc) {
            c.aEnc->sample_fmt = AV_SAMPLE_FMT_FLTP;
            c.aEnc->sample_rate = kAudioRate;
            av_channel_layout_default(&c.aEnc->ch_layout, 2);
            c.aEnc->bit_rate = int64_t(s.audioBitrateKbps) * 1000;
            c.aEnc->time_base = AVRational{1, kAudioRate};
            if (c.out->oformat->flags & AVFMT_GLOBALHEADER)
                c.aEnc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            if (avcodec_open2(c.aEnc, aac, nullptr) < 0) avcodec_free_context(&c.aEnc);
        }
        if (c.aEnc) {
            c.oast = avformat_new_stream(c.out, nullptr);
            if (!c.oast || avcodec_parameters_from_context(c.oast->codecpar, c.aEnc) < 0)
                return fail("cannot describe the output audio stream");
            c.oast->time_base = c.aEnc->time_base;
        }
    }

    rc = avio_open(&c.out->pb, s.output.c_str(), AVIO_FLAG_WRITE);
    if (rc < 0) return fail("cannot create " + s.output + ": " + avError(rc));
    rc = avformat_write_header(c.out, nullptr);
    if (rc < 0) return fail("cannot write the MP4 header: " + avError(rc));

    c.rgba = av_frame_alloc();
    c.yuv = av_frame_alloc();
    c.pkt = av_packet_alloc();
    if (!c.rgba || !c.yuv || !c.pkt) return fail("cannot allocate the frame buffers");
    c.rgba->format = AV_PIX_FMT_RGBA;
    c.rgba->width = W;
    c.rgba->height = H;
    if (av_frame_get_buffer(c.rgba, 32) < 0) return fail("cannot allocate the RGBA frame");
    c.yuv->format = AV_PIX_FMT_YUV420P;
    c.yuv->width = W;
    c.yuv->height = H;
    if (av_frame_get_buffer(c.yuv, 32) < 0) return fail("cannot allocate the encoder frame");
    c.toYuv = sws_getContext(W, H, AV_PIX_FMT_RGBA, W, H, AV_PIX_FMT_YUV420P, SWS_BILINEAR, nullptr,
                             nullptr, nullptr);
    if (!c.toYuv) return fail("cannot create the pixel format converter");

    if (!s.assText.empty()) {
        std::string subError;
        if (!c.subs.init(W, H, s.assText, s.fontFile, s.fontDir, &subError)) return fail(subError);
    }

    auto drainVideo = [&]() -> bool {
        while (true) {
            const int r = avcodec_receive_packet(c.vEnc, c.pkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return true;
            if (r < 0) return false;
            c.pkt->stream_index = c.ovst->index;
            if (!c.pendingPts.empty()) {
                c.pkt->pts = c.pendingPts.front();
                c.pkt->dts = c.pendingPts.front();
                c.pendingPts.pop_front();
            }
            av_packet_rescale_ts(c.pkt, c.vEnc->time_base, c.ovst->time_base);
            const int w = av_interleaved_write_frame(c.out, c.pkt);
            av_packet_unref(c.pkt);
            if (w < 0) return false;
        }
    };

    // One output frame: the RGBA buffer already holds the picture, libass draws
    // the cues at this timeline time on top of it, and the encoder takes the YUV.
    auto encodeRgba = [&](int64_t index, int64_t absMs) -> bool {
        if (c.subs.valid()) c.subs.render(c.rgba->data[0], W, H, absMs);
        if (av_frame_make_writable(c.yuv) < 0) return false;
        sws_scale(c.toYuv, c.rgba->data, c.rgba->linesize, 0, H, c.yuv->data, c.yuv->linesize);
        c.yuv->pts = index;
        if (avcodec_send_frame(c.vEnc, c.yuv) < 0) return false;
        c.pendingPts.push_back(index);
        ++res.framesWritten;
        if (progress) progress(std::min(1.0, double(res.framesWritten) / double(expected)));
        return drainVideo();
    };

    auto fillBlack = [&]() {
        for (int y = 0; y < H; ++y) std::memset(c.rgba->data[0] + size_t(y) * c.rgba->linesize[0], 0, size_t(W) * 4);
    };

    // A gap is not a segment: it is the space the timeline has between clips, and
    // it still has to be filled with frames and samples or every later cut moves.
    auto emitGapVideo = [&](int64_t fromMs, int64_t toMs) -> bool {
        const int64_t first = framesAt(fromMs, c.fps);
        const int64_t last = framesAt(toMs, c.fps);
        for (int64_t i = first; i < last; ++i) {
            if (cancel && cancel()) return false;
            fillBlack();
            if (!encodeRgba(i, (i * 1000) / c.fps)) return false;
        }
        return true;
    };

    // ---- audio ------------------------------------------------------------
    const int frameSize = c.aEnc && c.aEnc->frame_size > 0 ? c.aEnc->frame_size : 1024;
    if (c.aEnc) {
        c.fifo = av_audio_fifo_alloc(AV_SAMPLE_FMT_FLTP, c.aEnc->ch_layout.nb_channels, 1);
        c.audioFrame = av_frame_alloc();
        if (!c.fifo || !c.audioFrame) return fail("cannot allocate the audio buffer");
    }

    auto drainAudio = [&](bool flushAll) -> bool {
        if (!c.aEnc) return true;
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
                c.pkt->stream_index = c.oast->index;
                av_packet_rescale_ts(c.pkt, c.aEnc->time_base, c.oast->time_base);
                const int w = av_interleaved_write_frame(c.out, c.pkt);
                av_packet_unref(c.pkt);
                if (w < 0) return false;
            }
        }
    };

    auto pushSilence = [&](int64_t samples) -> bool {
        if (!c.aEnc || samples <= 0) return true;
        while (samples > 0) {
            const int chunk = int(std::min<int64_t>(samples, frameSize));
            uint8_t** planes = nullptr;
            if (av_samples_alloc_array_and_samples(&planes, nullptr, c.aEnc->ch_layout.nb_channels,
                                                   chunk, AV_SAMPLE_FMT_FLTP, 0) < 0)
                return false;
            for (int ch = 0; ch < c.aEnc->ch_layout.nb_channels; ++ch)
                std::memset(planes[ch], 0, size_t(chunk) * sizeof(float));
            const int wrote = av_audio_fifo_write(c.fifo, reinterpret_cast<void**>(planes), chunk);
            av_freep(&planes[0]);
            av_freep(&planes);
            if (wrote < chunk) return false;
            samples -= chunk;
            if (!drainAudio(false)) return false;
        }
        return true;
    };

    // The gain a clip contributes at a timeline time: zero outside it, the clip's
    // own gain in the middle, a linear ramp through each fade. Same rule as
    // cf::clipGainAt() in the engine, applied to the exporter's own struct.
    auto envelope = [](const TimelineAudioClip& ac, int64_t tMs) -> double {
        if (tMs < ac.timelineStartMs || tMs >= ac.timelineStartMs + ac.durationMs) return 0.0;
        double gain = ac.gain;
        const int64_t into = tMs - ac.timelineStartMs;
        const int64_t left = ac.timelineStartMs + ac.durationMs - tMs;
        if (ac.fadeInMs > 0 && into < ac.fadeInMs) gain *= double(into) / double(ac.fadeInMs);
        if (ac.fadeOutMs > 0 && left < ac.fadeOutMs) gain *= double(left) / double(ac.fadeOutMs);
        return gain;
    };

    // Every clip that carries audio is decoded on its own and summed into one
    // stereo stream, which is what makes several audio tracks and a video clip's
    // own sound one mix instead of one stream at a time.
    auto mixAllAudio = [&]() -> bool {
        if (!c.aEnc) return true;
        struct Voice {
            TimelineAudioClip clip;
            Input in;
            SwrContext* swr = nullptr;
            bool opened = false;
            bool silent = false;   // opened, but the file has no audio stream
            bool eof = false;
            int channels = 1;             // the source's own channel count
            std::vector<float> pending;   // interleaved, `channels` per sample
            int64_t pendingSample = 0;
            int64_t firstSample = 0;
            int64_t wanted = 0;
            ~Voice() {
                if (swr) swr_free(&swr);
            }
        };

        std::deque<Voice> voices;
        for (const TimelineAudioClip& ac : s.audio) {
            if (ac.source.empty() || ac.durationMs <= 0) continue;
            voices.emplace_back();
            Voice& v = voices.back();
            v.clip = ac;
            v.firstSample = samplesAt(ac.timelineStartMs);
            v.wanted = samplesAt(ac.timelineStartMs + ac.durationMs) - v.firstSample;
            v.pendingSample = v.firstSample;
        }
        if (voices.empty()) return true;

        auto openVoice = [&](Voice& v) -> bool {
            if (v.opened) return !v.silent;
            v.opened = true;
            std::string err;
            if (!v.in.open(v.clip.source, true, &err)) return false;
            if (v.in.aIdx < 0 || !v.in.aDec) {
                v.silent = true;
                return false;
            }
            const int64_t seekTs =
                av_rescale_q(v.clip.sourceInMs, AVRational{1, 1000}, v.in.ast->time_base);
            if (av_seek_frame(v.in.fmt, v.in.aIdx, seekTs, AVSEEK_FLAG_BACKWARD) < 0) {
                v.silent = true;
                return false;
            }
            avcodec_flush_buffers(v.in.aDec);
            // Converted at the source's own channel count, not straight to stereo:
            // libswresample up-mixes mono to stereo at -3 dB per channel to keep
            // the energy, which would quietly make every mono clip quieter than it
            // is. Mono is duplicated in the mixer instead, which is unity gain.
            v.channels = v.in.aDec->ch_layout.nb_channels > 0 ? v.in.aDec->ch_layout.nb_channels : 1;
            if (v.channels > 2) v.channels = 2;
            AVChannelLayout outLayout;
            av_channel_layout_default(&outLayout, v.channels);
            const int rcSwr = swr_alloc_set_opts2(
                &v.swr, &outLayout, AV_SAMPLE_FMT_FLT, kAudioRate, &v.in.aDec->ch_layout,
                v.in.aDec->sample_fmt, v.in.aDec->sample_rate, 0, nullptr);
            av_channel_layout_uninit(&outLayout);
            if (rcSwr < 0 || !v.swr || swr_init(v.swr) < 0) {
                v.silent = true;
                return false;
            }
            return true;
        };

        // Decode until the voice holds every sample it needs before `upto`.
        auto fillVoice = [&](Voice& v, int64_t upto) -> void {
            if (v.eof || v.silent) return;
            AVFrame* decoded = av_frame_alloc();
            if (!decoded) {
                v.eof = true;
                return;
            }
            bool flushed = false;
            while (!v.eof) {
                const int64_t have = v.pendingSample + int64_t(v.pending.size() / size_t(v.channels));
                if (have >= upto) break;
                const int got = avcodec_receive_frame(v.in.aDec, decoded);
                if (got == AVERROR(EAGAIN)) {
                    const int r = av_read_frame(v.in.fmt, c.pkt);
                    if (r < 0) {
                        if (!flushed) {
                            avcodec_send_packet(v.in.aDec, nullptr);
                            flushed = true;
                            continue;
                        }
                        v.eof = true;
                        break;
                    }
                    if (c.pkt->stream_index != v.in.aIdx) {
                        av_packet_unref(c.pkt);
                        continue;
                    }
                    const int sent = avcodec_send_packet(v.in.aDec, c.pkt);
                    av_packet_unref(c.pkt);
                    if (sent < 0) {
                        v.eof = true;
                        break;
                    }
                    continue;
                }
                if (got < 0) {
                    v.eof = true;
                    break;
                }
                int64_t pts = decoded->best_effort_timestamp;
                if (pts == AV_NOPTS_VALUE) pts = decoded->pts;
                const int64_t tMs =
                    pts == AV_NOPTS_VALUE ? v.clip.sourceInMs
                                          : av_rescale_q(pts, v.in.ast->time_base, AVRational{1, 1000});
                const int converted = swr_get_out_samples(v.swr, decoded->nb_samples);
                if (converted > 0) {
                    std::vector<float> block(size_t(converted) * size_t(v.channels), 0.0f);
                    uint8_t* out[1] = {reinterpret_cast<uint8_t*>(block.data())};
                    const int produced = swr_convert(v.swr, out, converted,
                                                     (const uint8_t**)decoded->data,
                                                     decoded->nb_samples);
                    if (produced > 0) {
                        const int64_t at =
                            v.firstSample + (tMs - v.clip.sourceInMs) * kAudioRate / 1000;
                        const int64_t target = std::max(at, v.pendingSample);
                        const int64_t skip = target - at;
                        if (skip < produced) {
                            const int64_t gap =
                                target - (v.pendingSample + int64_t(v.pending.size() / v.channels));
                            if (gap > 0) v.pending.resize(v.pending.size() + size_t(gap) * v.channels, 0.0f);
                            v.pending.insert(v.pending.end(), block.begin() + skip * v.channels,
                                             block.begin() + int64_t(produced) * v.channels);
                        }
                    }
                }
                av_frame_unref(decoded);
                if (v.pendingSample + int64_t(v.pending.size() / size_t(v.channels)) >=
                    v.firstSample + v.wanted) {
                    v.eof = true;
                    break;
                }
            }
            av_frame_free(&decoded);
        };

        const int64_t totalSamples = samplesAt(totalMs);
        const int blockSize = frameSize;
        std::vector<float> mix(size_t(blockSize) * 2, 0.0f);
        for (int64_t b0 = 0; b0 < totalSamples; b0 += blockSize) {
            if (cancel && cancel()) return false;
            const int64_t b1 = std::min(b0 + blockSize, totalSamples);
            const int count = int(b1 - b0);
            std::fill(mix.begin(), mix.end(), 0.0f);
            for (Voice& v : voices) {
                const int64_t vEnd = v.firstSample + v.wanted;
                if (b1 <= v.firstSample || b0 >= vEnd) continue;
                if (!openVoice(v) || v.silent) continue;
                fillVoice(v, std::min(b1, vEnd));
                const int64_t from = std::max(b0, v.firstSample);
                const int64_t to = std::min(b1, vEnd);
                for (int64_t sample = from; sample < to; ++sample) {
                    const int64_t offset = sample - v.pendingSample;
                    if (offset < 0 || (offset + 1) * v.channels > int64_t(v.pending.size())) continue;
                    const int64_t tMs = sample * 1000 / kAudioRate;
                    const double gain = envelope(v.clip, tMs) * v.clip.trackGain;
                    if (gain == 0.0) continue;
                    const size_t base = size_t(offset) * size_t(v.channels);
                    const float l = v.pending[base];
                    const float r = v.channels > 1 ? v.pending[base + 1] : l;
                    mix[size_t(sample - b0) * 2] += float(l * gain);
                    mix[size_t(sample - b0) * 2 + 1] += float(r * gain);
                }
            }
            // Two loud clips can add up past full scale; the encoder gets a
            // clipped signal rather than a broken one.
            uint8_t** planes = nullptr;
            if (av_samples_alloc_array_and_samples(&planes, nullptr, 2, count, AV_SAMPLE_FMT_FLTP, 0) < 0)
                return false;
            float* left = reinterpret_cast<float*>(planes[0]);
            float* right = reinterpret_cast<float*>(planes[1]);
            for (int i = 0; i < count; ++i) {
                float l = mix[size_t(i) * 2];
                float r = mix[size_t(i) * 2 + 1];
                left[i] = l > 1.0f ? 1.0f : (l < -1.0f ? -1.0f : l);
                right[i] = r > 1.0f ? 1.0f : (r < -1.0f ? -1.0f : r);
            }
            const int wrote = av_audio_fifo_write(c.fifo, reinterpret_cast<void**>(planes), count);
            av_freep(&planes[0]);
            av_freep(&planes);
            if (wrote < count) return false;
            if (!drainAudio(false)) return false;
        }
        return true;
    };

    auto writeSegmentAudio = [&](const TimelineSegment& seg) -> bool {
        if (!c.aEnc) return true;
        const int64_t wanted = samplesAt(seg.timelineStartMs + seg.durationMs) -
                               samplesAt(seg.timelineStartMs);
        if (wanted <= 0) return true;
        int64_t written = 0;
        const int64_t segStart = seg.sourceInMs;
        const int64_t segEnd = seg.sourceInMs + seg.durationMs;

        Input in;
        std::string err;
        if (!seg.source.empty() && !in.open(seg.source, true, &err)) return false;
        if (in.aIdx >= 0 && in.aDec) {
            rc = av_seek_frame(in.fmt, in.aIdx,
                               av_rescale_q(segStart, AVRational{1, 1000}, in.ast->time_base),
                               AVSEEK_FLAG_BACKWARD);
            if (rc < 0) return false;
            avcodec_flush_buffers(in.aDec);
            if (!c.swr) {
                rc = swr_alloc_set_opts2(&c.swr, &c.aEnc->ch_layout, c.aEnc->sample_fmt,
                                         c.aEnc->sample_rate, &in.aDec->ch_layout,
                                         in.aDec->sample_fmt, in.aDec->sample_rate, 0, nullptr);
                if (rc < 0 || !c.swr || swr_init(c.swr) < 0)
                    return false;
            }

            AVFrame* decoded = av_frame_alloc();
            bool flushed = false;
            bool done = false;
            while (!done && decoded) {
                const int got = avcodec_receive_frame(in.aDec, decoded);
                if (got == AVERROR(EAGAIN)) {
                    int r = av_read_frame(in.fmt, c.pkt);
                    if (r < 0) {
                        if (!flushed) {
                            avcodec_send_packet(in.aDec, nullptr);
                            flushed = true;
                            continue;
                        }
                        break;
                    }
                    if (c.pkt->stream_index != in.aIdx) {
                        av_packet_unref(c.pkt);
                        continue;
                    }
                    const int sent = avcodec_send_packet(in.aDec, c.pkt);
                    av_packet_unref(c.pkt);
                    if (sent < 0) break;
                    continue;
                }
                if (got < 0) break;

                int64_t pts = decoded->best_effort_timestamp;
                if (pts == AV_NOPTS_VALUE) pts = decoded->pts;
                const int64_t tMs = pts == AV_NOPTS_VALUE
                                        ? segStart
                                        : av_rescale_q(pts, in.ast->time_base, AVRational{1, 1000});
                const int converted = swr_get_out_samples(c.swr, decoded->nb_samples);
                if (converted > 0) {
                    uint8_t** planes = nullptr;
                    if (av_samples_alloc_array_and_samples(&planes, nullptr,
                                                           c.aEnc->ch_layout.nb_channels, converted,
                                                           AV_SAMPLE_FMT_FLTP, 0) < 0) {
                        av_frame_unref(decoded);
                        av_frame_free(&decoded);
                        return false;
                    }
                    const int produced = swr_convert(c.swr, planes, converted,
                                                     (const uint8_t**)decoded->data,
                                                     decoded->nb_samples);
                    int64_t skip = 0;
                    int64_t keep = produced;
                    if (tMs < segStart) {
                        skip = (segStart - tMs) * kAudioRate / 1000;
                        if (skip > produced) skip = produced;
                        keep = produced - skip;
                    }
                    if (tMs + (produced * 1000) / kAudioRate > segEnd) {
                        const int64_t allowed = (segEnd - tMs) * kAudioRate / 1000 - skip;
                        if (allowed < keep) keep = std::max<int64_t>(0, allowed);
                    }
                    keep = std::min(keep, wanted - written);
                    if (keep > 0) {
                        uint8_t* shifted[AV_NUM_DATA_POINTERS] = {nullptr};
                        for (int ch = 0; ch < c.aEnc->ch_layout.nb_channels; ++ch)
                            shifted[ch] = planes[ch] + skip * sizeof(float);
                        const int wrote =
                            av_audio_fifo_write(c.fifo, reinterpret_cast<void**>(shifted), int(keep));
                        written += keep;
                        if (wrote < keep) {
                            av_freep(&planes[0]);
                            av_freep(&planes);
                            av_frame_unref(decoded);
                            av_frame_free(&decoded);
                            return false;
                        }
                    }
                    av_freep(&planes[0]);
                    av_freep(&planes);
                }
                const bool past = tMs >= segEnd;
                av_frame_unref(decoded);
                if (past || written >= wanted) done = true;
                if (!drainAudio(false)) {
                    av_frame_free(&decoded);
                    return false;
                }
            }
            av_frame_free(&decoded);
        }
        if (written < wanted && !pushSilence(wanted - written)) return false;
        return drainAudio(false);
    };

    // ---- the timeline, segment by segment ---------------------------------
    int64_t cursor = 0;
    for (const TimelineSegment& seg : s.segments) {
        if (cancel && cancel()) {
            cancelled = true;
            break;
        }
        if (seg.timelineStartMs > cursor) {
            if (!emitGapVideo(cursor, seg.timelineStartMs)) {
                if (cancel && cancel()) {
                    cancelled = true;
                    break;
                }
                return fail("the encoder rejected a gap frame");
            }
            if (s.audio.empty() &&
                !pushSilence(samplesAt(seg.timelineStartMs) - samplesAt(cursor)))
                return fail("cannot encode the silence of a gap");
            cursor = seg.timelineStartMs;
        }
        const int64_t first = framesAt(seg.timelineStartMs, c.fps);
        const int64_t last = framesAt(seg.timelineStartMs + seg.durationMs, c.fps);
        const int64_t segEndMs = seg.sourceInMs + seg.durationMs;

        if (seg.source.empty() || last <= first) {
            for (int64_t i = first; i < last; ++i) {
                if (cancel && cancel()) {
                    cancelled = true;
                    break;
                }
                fillBlack();
                if (!encodeRgba(i, (i * 1000) / c.fps)) return fail("the encoder rejected a gap frame");
            }
        } else {
            Input in;
            std::string err;
            if (!in.open(seg.source, false, &err)) return fail(err);
            if (in.vIdx < 0) return fail("no video stream in " + seg.source);
            rc = av_seek_frame(in.fmt, in.vIdx,
                               av_rescale_q(seg.sourceInMs, AVRational{1, 1000}, in.vst->time_base),
                               AVSEEK_FLAG_BACKWARD);
            if (rc < 0) return fail("cannot seek " + seg.source + ": " + avError(rc));
            avcodec_flush_buffers(in.vDec);

            const int srcW = in.vst->codecpar->width;
            const int srcH = in.vst->codecpar->height;
            const AVPixelFormat srcFmt = in.vDec->pix_fmt != AV_PIX_FMT_NONE
                                             ? in.vDec->pix_fmt
                                             : AVPixelFormat(in.vst->codecpar->format);
            SwsContext* toRgba = sws_getCachedContext(nullptr, srcW, srcH, srcFmt, W, H,
                                                      AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr,
                                                      nullptr, nullptr);
            if (!toRgba) return fail("cannot create the pixel format converter for " + seg.source);

            AVFrame* cur = av_frame_alloc();
            AVFrame* next = av_frame_alloc();
            if (!cur || !next) {
                sws_freeContext(toRgba);
                return fail("cannot allocate the decoder frames");
            }
            bool have = false;
            bool flushed = false;
            bool eof = false;
            int64_t outIndex = first;

            auto targetFor = [&](int64_t index) {
                return seg.sourceInMs + ((index - first) * 1000) / c.fps;
            };
            auto emitCurrent = [&](bool haveFrame) -> bool {
                if (haveFrame) {
                    sws_scale(toRgba, cur->data, cur->linesize, 0, srcH, c.rgba->data,
                              c.rgba->linesize);
                } else {
                    fillBlack();
                }
                return encodeRgba(outIndex, (outIndex * 1000) / c.fps);
            };

            while (!eof) {
                if (cancel && cancel()) {
                    cancelled = true;
                    break;
                }
                const int got = avcodec_receive_frame(in.vDec, next);
                if (got == AVERROR(EAGAIN)) {
                    const int r = av_read_frame(in.fmt, c.pkt);
                    if (r < 0) {
                        if (!flushed) {
                            avcodec_send_packet(in.vDec, nullptr);
                            flushed = true;
                            continue;
                        }
                        break;
                    }
                    if (c.pkt->stream_index != in.vIdx) {
                        av_packet_unref(c.pkt);
                        continue;
                    }
                    const int sent = avcodec_send_packet(in.vDec, c.pkt);
                    av_packet_unref(c.pkt);
                    if (sent < 0) break;
                    continue;
                }
                if (got < 0) break;

                int64_t pts = next->best_effort_timestamp;
                if (pts == AV_NOPTS_VALUE) pts = next->pts;
                const int64_t tMs =
                    pts == AV_NOPTS_VALUE ? seg.sourceInMs
                                          : av_rescale_q(pts, in.vst->time_base, AVRational{1, 1000});
                if (tMs < seg.sourceInMs - 1) {
                    av_frame_unref(next);
                    continue;
                }
                // Every output frame that should still show the previous picture
                // is written before this decoded frame takes over.
                if (have) {
                    while (outIndex < last && targetFor(outIndex) < tMs) {
                        if (!emitCurrent(true)) {
                            sws_freeContext(toRgba);
                            av_frame_free(&cur);
                            av_frame_free(&next);
                            return fail("the encoder rejected a frame of " + seg.source);
                        }
                        ++outIndex;
                    }
                }
                av_frame_unref(cur);
                av_frame_move_ref(cur, next);
                have = true;
                if (tMs >= segEndMs) break;
            }
            // A source that ends early keeps its last picture on screen; one that
            // never produced a frame shows black. Either way the frame count is
            // the timeline's, not the file's.
            while (!cancelled && outIndex < last) {
                if (!emitCurrent(have)) {
                    sws_freeContext(toRgba);
                    av_frame_free(&cur);
                    av_frame_free(&next);
                    return fail("the encoder rejected a frame of " + seg.source);
                }
                ++outIndex;
            }
            sws_freeContext(toRgba);
            av_frame_free(&cur);
            av_frame_free(&next);
        }

        if (cancelled) break;
        if (s.audio.empty() && !writeSegmentAudio(seg))
            return fail("cannot encode the audio of the timeline");
        cursor = std::max(cursor, seg.timelineStartMs + seg.durationMs);
    }

    if (!cancelled && totalMs > cursor) {
        if (!emitGapVideo(cursor, totalMs)) {
            if (cancel && cancel()) {
                cancelled = true;
            } else {
                return fail("the encoder rejected a gap frame");
            }
        }
        if (!cancelled && s.audio.empty() &&
            !pushSilence(samplesAt(totalMs) - samplesAt(cursor)))
            return fail("cannot encode the silence at the end of the timeline");
    }

    if (cancelled) {
        res.status = TimelineExportStatus::Cancelled;
        return res;
    }

    if (!cancelled && !s.audio.empty()) {
        if (!mixAllAudio()) {
            if (cancel && cancel()) {
                cancelled = true;
            } else {
                return fail("cannot mix the audio of the timeline");
            }
        }
    }

    if (cancelled) {
        res.status = TimelineExportStatus::Cancelled;
        return res;
    }

    avcodec_send_frame(c.vEnc, nullptr);
    if (!drainVideo()) return fail("cannot finish the video stream");
    if (c.aEnc) {
        if (!drainAudio(true)) return fail("cannot finish the audio stream");
        avcodec_send_frame(c.aEnc, nullptr);
        while (true) {
            const int r = avcodec_receive_packet(c.aEnc, c.pkt);
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) break;
            if (r < 0) break;
            c.pkt->stream_index = c.oast->index;
            av_packet_rescale_ts(c.pkt, c.aEnc->time_base, c.oast->time_base);
            av_interleaved_write_frame(c.out, c.pkt);
            av_packet_unref(c.pkt);
        }
    }

    rc = av_write_trailer(c.out);
    if (rc < 0) return fail("cannot finish the MP4: " + avError(rc));
    if (res.framesWritten == 0) return fail("no frame was encoded for this timeline");

    res.status = TimelineExportStatus::Ok;
    res.width = W;
    res.height = H;
    res.fps = c.fps;
    res.videoEncoder = encoderName;
    res.audioEncoder = c.oast ? "aac" : "";
    return res;
}

} // namespace

TimelineExportResult exportTimeline(const TimelineExportSettings& settings,
                                    const ExportProgress& progress, const ExportCancel& cancel) {
    TimelineExportResult result;
    {
        Session session;
        result = runExport(settings, session, progress, cancel);
    }
    if (result.status != TimelineExportStatus::Ok) std::remove(settings.output.c_str());
    return result;
}

} // namespace cf
