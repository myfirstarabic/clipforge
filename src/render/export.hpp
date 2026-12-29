#pragma once
// ClipForge Studio - export one range of a media file to MP4 (stage 2)
//
// Decodes the source, draws the subtitles onto every frame with libass, encodes
// H.264 video and AAC audio, and reports real progress. Cancelling stops the
// work and leaves no output file behind.
#include <cstdint>
#include <functional>
#include <string>

namespace cf {

struct ExportSettings {
    std::string input;
    std::string output;
    int64_t inMs = 0;   // source in point
    int64_t outMs = 0;  // source out point (exclusive)
    int width = 0;      // 0 = source width
    int height = 0;     // 0 = source height
    int fps = 0;        // 0 = source frame rate, rounded
    int videoBitrateKbps = 4000;
    int audioBitrateKbps = 128;
    std::string assText;   // complete ASS document; empty = no subtitles burned
    std::string fontFile;  // optional font file for libass (platforms without fontconfig)
    std::string fontDir;   // optional directory of fonts, for platforms without fontconfig
};

enum class ExportStatus { Ok, Cancelled, Failed };

struct ExportResult {
    ExportStatus status = ExportStatus::Failed;
    std::string error;
    int64_t framesWritten = 0;
    int64_t audioSamples = 0;
    int width = 0;
    int height = 0;
    int fps = 0;
    std::string videoEncoder;
    std::string audioEncoder;
};

using ExportProgress = std::function<void(double fraction)>;
using ExportCancel = std::function<bool()>;

// Synchronous. `progress` is called once per encoded frame with a fraction of
// the expected frame count; `cancel` is polled throughout and, when it returns
// true, the export stops, closes, and deletes the partial file.
ExportResult exportClip(const ExportSettings& settings, const ExportProgress& progress = nullptr,
                        const ExportCancel& cancel = nullptr);

} // namespace cf
