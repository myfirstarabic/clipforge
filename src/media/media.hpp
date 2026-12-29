#pragma once
// ClipForge Studio - media probing (stage 2)
//
// Reads what a media file actually contains: duration, frame size, frame rate,
// codecs, audio rate and channel count. Nothing here guesses: every value comes
// from the file's own headers through libavformat.
#include <cstdint>
#include <string>

namespace cf {

struct MediaInfo {
    int64_t durationMs = 0;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    bool hasVideo = false;
    bool hasAudio = false;
    std::string videoCodec;
    std::string audioCodec;
    int sampleRate = 0;
    int channels = 0;
};

// Returns false and fills `error` when the file cannot be opened or holds no
// usable stream.
bool probeMedia(const std::string& path, MediaInfo& out, std::string* error = nullptr);

} // namespace cf
