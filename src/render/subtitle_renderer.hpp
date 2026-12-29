#pragma once
// ClipForge Studio - subtitle rendering onto a frame (stage 2)
//
// Wraps libass: one ASS track is loaded once, and every frame asks for the
// subtitle image at its timestamp. The caller owns the RGBA buffer; this class
// only blends pixels into it.
#include <cstdint>
#include <string>

struct ass_library;
struct ass_renderer;
struct ass_track;

namespace cf {

class SubtitleRenderer {
public:
    SubtitleRenderer();
    ~SubtitleRenderer();
    SubtitleRenderer(const SubtitleRenderer&) = delete;
    SubtitleRenderer& operator=(const SubtitleRenderer&) = delete;

    // `assText` is a complete ASS document. `fontFile` is optional: when it is
    // empty libass uses the system font database (fontconfig), which is what a
    // desktop build has; on a platform without fontconfig pass a bundled font.
    bool init(int width, int height, const std::string& assText, const std::string& fontFile,
              std::string* error = nullptr);

    // Blends the subtitles at `tMs` into `rgba` (width*height*4 bytes, RGBA order).
    void render(uint8_t* rgba, int width, int height, int64_t tMs);

    bool valid() const { return track_ != nullptr; }

private:
    ass_library* library_ = nullptr;
    ass_renderer* renderer_ = nullptr;
    ass_track* track_ = nullptr;
};

} // namespace cf
