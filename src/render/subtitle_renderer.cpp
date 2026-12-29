#include "subtitle_renderer.hpp"

extern "C" {
#include <ass/ass.h>
}

namespace cf {

SubtitleRenderer::SubtitleRenderer() = default;

SubtitleRenderer::~SubtitleRenderer() {
    if (track_) ass_free_track(track_);
    if (renderer_) ass_renderer_done(renderer_);
    if (library_) ass_library_done(library_);
}

bool SubtitleRenderer::init(int width, int height, const std::string& assText,
                            const std::string& fontFile, const std::string& fontDir,
                            std::string* error) {
    if (assText.empty()) {
        if (error) *error = "no subtitle text to render";
        return false;
    }
    library_ = ass_library_init();
    if (!library_) {
        if (error) *error = "libass: cannot create a library instance";
        return false;
    }
    renderer_ = ass_renderer_init(library_);
    if (!renderer_) {
        if (error) *error = "libass: cannot create a renderer";
        return false;
    }
    ass_set_frame_size(renderer_, width, height);
    ass_set_storage_size(renderer_, width, height);
    ass_set_pixel_aspect(renderer_, 1.0);
    ass_set_margins(renderer_, 0, 0, 0, 0);
    ass_set_use_margins(renderer_, 0);
    if (!fontDir.empty()) ass_set_fonts_dir(library_, fontDir.c_str());
    if (fontFile.empty() && fontDir.empty())
        ass_set_fonts(renderer_, nullptr, "sans-serif", ASS_FONTPROVIDER_AUTODETECT, nullptr, 1);
    else
        ass_set_fonts(renderer_, fontFile.empty() ? nullptr : fontFile.c_str(), "sans-serif",
                      ASS_FONTPROVIDER_NONE, nullptr, 1);

    track_ = ass_read_memory(library_, const_cast<char*>(assText.data()), assText.size(), nullptr);
    if (!track_) {
        if (error) *error = "libass: cannot parse the subtitle document";
        return false;
    }
    return true;
}

void SubtitleRenderer::render(uint8_t* rgba, int width, int height, int64_t tMs) {
    if (!track_ || !renderer_ || !rgba) return;
    int changed = 0;
    ASS_Image* images = ass_render_frame(renderer_, track_, tMs, &changed);
    for (ASS_Image* img = images; img; img = img->next) {
        if (img->w <= 0 || img->h <= 0) continue;
        const int baseAlpha = 255 - int(img->color & 0xff);
        const int r = int((img->color >> 24) & 0xff);
        const int g = int((img->color >> 16) & 0xff);
        const int b = int((img->color >> 8) & 0xff);
        for (int y = 0; y < img->h; ++y) {
            const int dy = img->dst_y + y;
            if (dy < 0 || dy >= height) continue;
            const uint8_t* src = img->bitmap + y * img->stride;
            uint8_t* dst = rgba + dy * width * 4;
            for (int x = 0; x < img->w; ++x) {
                const int dx = img->dst_x + x;
                if (dx < 0 || dx >= width) continue;
                const int a = src[x] * baseAlpha / 255;
                if (a == 0) continue;
                uint8_t* p = dst + dx * 4;
                p[0] = uint8_t((r * a + p[0] * (255 - a)) / 255);
                p[1] = uint8_t((g * a + p[1] * (255 - a)) / 255);
                p[2] = uint8_t((b * a + p[2] * (255 - a)) / 255);
                p[3] = 255;
            }
        }
    }
}

} // namespace cf
