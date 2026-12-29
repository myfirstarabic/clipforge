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
    out.push_back("libopenh264");
#ifdef CLIPFORGE_ALLOW_GPL_ENCODERS
    out.push_back("libx264");
#endif
    return out;
}

} // namespace cf
