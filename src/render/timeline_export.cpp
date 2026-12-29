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

    void close() {
        if (vDec) avcodec_free_context(&vDec);
        if (aDec) avcodec_free_context(&aDec);
        if (fmt) avformat_close_input(&fmt);
        vst = nullptr;
        ast = nullptr;
        vIdx = -1;
        aIdx = -1;
    }

    ~Input() { close(); }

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
        const int64_t clipDur = ac.clipDurationMs > 0 ? ac.clipDurationMs : ac.durationMs;
        double gain = ac.gain;
        const int64_t into = ac.offsetMs + (tMs - ac.timelineStartMs);
        const int64_t left = clipDur - into;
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

    // ---- the timeline: frame by frame, layer by layer ----------------------
    // Tracks stack in the order the project stores them: the later a video track
    // appears, the higher it sits, and a lower track shows through wherever the
    // higher one has no clip. That is a rule the user can see in the timeline.
    // No blending, no per-clip opacity.
    int maxLayer = 0;
    for (const TimelineSegment& seg : s.segments) maxLayer = std::max(maxLayer, seg.layer);
    std::vector<std::vector<TimelineSegment>> layers(size_t(maxLayer + 1));
    for (const TimelineSegment& seg : s.segments) layers[size_t(seg.layer)].push_back(seg);
    for (std::vector<TimelineSegment>& layer : layers)
        std::sort(layer.begin(), layer.end(),
                  [](const TimelineSegment& a, const TimelineSegment& b) {
                      return a.timelineStartMs < b.timelineStartMs;
                  });

    // One reader per layer: the file it has open, the picture it is showing, and
    // one decoded frame of lookahead so a frame is never thrown away by mistake.
    struct LayerReader {
        std::vector<TimelineSegment> segs;
        std::size_t index = 0;
        const TimelineSegment* active = nullptr;
        Input in;
        SwsContext* toRgba = nullptr;
        AVFrame* cur = nullptr;
        AVFrame* pending = nullptr;
        bool have = false;
        bool hasPending = false;
        bool flushed = false;
        bool eof = false;
        int64_t pendingMs = 0;
        int srcW = 0;
        int srcH = 0;
        std::vector<uint8_t> pixels;  // W*H*4, tightly packed

        ~LayerReader() {
            if (toRgba) sws_freeContext(toRgba);
            if (cur) av_frame_free(&cur);
            if (pending) av_frame_free(&pending);
        }
    };

    std::deque<LayerReader> readers;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        readers.emplace_back();
        LayerReader& layer = readers.back();
        layer.segs = layers[i];
        layer.cur = av_frame_alloc();
        layer.pending = av_frame_alloc();
        layer.pixels.assign(size_t(W) * size_t(H) * 4, 0);
        if (!layer.cur || !layer.pending) return fail("cannot allocate the layer frames");
    }

    auto frameMsOf = [](AVFrame* frame, AVStream* stream, int64_t fallback) {
        int64_t pts = frame->best_effort_timestamp;
        if (pts == AV_NOPTS_VALUE) pts = frame->pts;
        return pts == AV_NOPTS_VALUE ? fallback
                                     : av_rescale_q(pts, stream->time_base, AVRational{1, 1000});
    };

    // Draws one layer at a timeline time into its own buffer. False means the
    // layer has nothing to show there, and whatever is under it stays visible.
    auto drawLayer = [&](LayerReader& layer, int64_t tMs) -> bool {
        while (layer.index < layer.segs.size() &&
               layer.segs[layer.index].timelineStartMs + layer.segs[layer.index].durationMs <= tMs)
            ++layer.index;
        if (layer.index >= layer.segs.size()) return false;
        const TimelineSegment& seg = layer.segs[layer.index];
        if (tMs < seg.timelineStartMs) return false;  // a gap on this layer
        if (seg.source.empty()) return false;

        if (layer.active != &seg) {
            layer.active = &seg;
            layer.in.close();
            layer.have = false;
            layer.hasPending = false;
            layer.flushed = false;
            layer.eof = false;
            std::string err;
            if (!layer.in.open(seg.source, false, &err) || layer.in.vIdx < 0) {
                layer.eof = true;
                return false;
            }
            const int64_t seekTs =
                av_rescale_q(seg.sourceInMs, AVRational{1, 1000}, layer.in.vst->time_base);
            if (av_seek_frame(layer.in.fmt, layer.in.vIdx, seekTs, AVSEEK_FLAG_BACKWARD) < 0) {
                layer.eof = true;
                return false;
            }
            avcodec_flush_buffers(layer.in.vDec);
            layer.srcW = layer.in.vst->codecpar->width;
            layer.srcH = layer.in.vst->codecpar->height;
            const AVPixelFormat srcFmt = layer.in.vDec->pix_fmt != AV_PIX_FMT_NONE
                                             ? layer.in.vDec->pix_fmt
                                             : AVPixelFormat(layer.in.vst->codecpar->format);
            layer.toRgba = sws_getCachedContext(layer.toRgba, layer.srcW, layer.srcH, srcFmt, W, H,
                                                AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr,
                                                nullptr);
            if (!layer.toRgba) {
                layer.eof = true;
                return false;
            }
        }

        const int64_t targetMs = seg.sourceInMs + (tMs - seg.timelineStartMs);
        while (true) {
            if (!layer.hasPending) {
                if (layer.eof) break;
                bool got = false;
                while (!got) {
                    const int r = avcodec_receive_frame(layer.in.vDec, layer.pending);
                    if (r == AVERROR(EAGAIN)) {
                        const int read = av_read_frame(layer.in.fmt, c.pkt);
                        if (read < 0) {
                            if (!layer.flushed) {
                                avcodec_send_packet(layer.in.vDec, nullptr);
                                layer.flushed = true;
                                continue;
                            }
                            layer.eof = true;
                            break;
                        }
                        if (c.pkt->stream_index != layer.in.vIdx) {
                            av_packet_unref(c.pkt);
                            continue;
                        }
                        const int sent = avcodec_send_packet(layer.in.vDec, c.pkt);
                        av_packet_unref(c.pkt);
                        if (sent < 0) {
                            layer.eof = true;
                            break;
                        }
                        continue;
                    }
                    if (r < 0) {
                        layer.eof = true;
                        break;
                    }
                    got = true;
                }
                if (!got) break;
                layer.pendingMs = frameMsOf(layer.pending, layer.in.vst, targetMs);
                layer.hasPending = true;
            }
            if (layer.pendingMs > targetMs) break;  // the current picture is the right one
            av_frame_unref(layer.cur);
            av_frame_move_ref(layer.cur, layer.pending);
            layer.hasPending = false;
            layer.have = true;
        }
        if (!layer.have) return false;

        uint8_t* dst[4] = {layer.pixels.data(), nullptr, nullptr, nullptr};
        const int dstStride[4] = {W * 4, 0, 0, 0};
        sws_scale(layer.toRgba, layer.cur->data, layer.cur->linesize, 0, layer.srcH, dst, dstStride);
        return true;
    };

    const int64_t totalFrames = framesAt(totalMs, c.fps);
    std::vector<uint8_t> composite(size_t(W) * size_t(H) * 4, 0);
    for (int64_t i = 0; i < totalFrames; ++i) {
        if (cancel && cancel()) {
            cancelled = true;
            break;
        }
        const int64_t tMs = (i * 1000) / c.fps;
        std::fill(composite.begin(), composite.end(), 0);
        for (LayerReader& layer : readers) {
            if (!drawLayer(layer, tMs)) continue;
            std::memcpy(composite.data(), layer.pixels.data(), composite.size());
        }
        for (int y = 0; y < H; ++y)
            std::memcpy(c.rgba->data[0] + size_t(y) * c.rgba->linesize[0],
                        composite.data() + size_t(y) * W * 4, size_t(W) * 4);
        if (!encodeRgba(i, tMs)) return fail("the encoder rejected a frame");
    }

    // The audio path does not depend on the video layers. When the caller supplied
    // a mix, it is built once over the whole timeline; otherwise each segment
    // brings its own stream, which is what the first version of this path did.
    if (!cancelled && s.audio.empty()) {
        int64_t cursor = 0;
        for (const TimelineSegment& seg : s.segments) {
            if (seg.timelineStartMs > cursor &&
                !pushSilence(samplesAt(seg.timelineStartMs) - samplesAt(cursor)))
                return fail("cannot encode the silence of a gap");
            if (!writeSegmentAudio(seg)) return fail("cannot encode the audio of the timeline");
            cursor = std::max(cursor, seg.timelineStartMs + seg.durationMs);
        }
        if (totalMs > cursor && !pushSilence(samplesAt(totalMs) - samplesAt(cursor)))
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
