#pragma once
// Shared by the two exporters: the FFmpeg error text helper and the ordered list
// of H.264 encoders this build may use.
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
}

namespace cf {

inline std::string avError(int err) {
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
inline std::vector<std::string> h264Candidates() {
    std::vector<std::string> out;
#if defined(CLIPFORGE_HAVE_MEDIACODEC)
    out.push_back("h264_mediacodec");
#endif
#if defined(_WIN32)
    // Media Foundation: the hardware path on Windows, the same idea as MediaCodec
    // on a phone. Skipped by the loop below when this FFmpeg was not built with it.
    out.push_back("h264_mf");
#endif
    out.push_back("libopenh264");
#ifdef CLIPFORGE_ALLOW_GPL_ENCODERS
    out.push_back("libx264");
#endif
    return out;
}

// Opens the first H.264 encoder this build can use and configures it the way both
// exporters want it. The platform encoders do not all take the same pixel format -
// Media Foundation wants NV12 where openh264 wants planar YUV - so each candidate
// is tried with each format before it is given up on. `name` is set to the encoder
// that opened, and `skipped` explains every candidate that did not, so a fallback
// is never silent.
inline const AVCodec* openH264Encoder(AVCodecContext*& ctx, int width, int height, int fps,
                                      int bitrateKbps, bool globalHeader, std::string& name,
                                      std::string& skipped) {
    const AVPixelFormat formats[] = {AV_PIX_FMT_YUV420P, AV_PIX_FMT_NV12};
    for (const std::string& candidate : h264Candidates()) {
        const AVCodec* codec = avcodec_find_encoder_by_name(candidate.c_str());
        if (!codec) {
            skipped += candidate + " is not in this FFmpeg build; ";
            continue;
        }
        for (AVPixelFormat format : formats) {
            AVCodecContext* attempt = avcodec_alloc_context3(codec);
            if (!attempt) {
                skipped += candidate + " could not be allocated; ";
                break;
            }
            attempt->width = width;
            attempt->height = height;
            attempt->time_base = AVRational{1, fps};
            attempt->framerate = AVRational{fps, 1};
            attempt->pix_fmt = format;
            attempt->bit_rate = int64_t(bitrateKbps) * 1000;
            attempt->gop_size = fps * 2;
            attempt->max_b_frames = 0;
            if (globalHeader) attempt->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
            const int rc = avcodec_open2(attempt, codec, nullptr);
            if (rc < 0) {
                skipped += candidate + " with " + (format == AV_PIX_FMT_NV12 ? "NV12" : "YUV420P") +
                           " (" + avError(rc) + "); ";
                avcodec_free_context(&attempt);
                continue;
            }
            // Whatever the encoder resolved to is what the converter must produce.
            if (attempt->pix_fmt != AV_PIX_FMT_YUV420P && attempt->pix_fmt != AV_PIX_FMT_NV12) {
                skipped += candidate + " needs frames this renderer cannot produce; ";
                avcodec_free_context(&attempt);
                break;
            }
            ctx = attempt;
            name = candidate;
            return codec;
        }
    }
    return nullptr;
}

} // namespace cf
