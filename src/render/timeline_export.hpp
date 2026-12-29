#pragma once
// ClipForge Studio - export a whole timeline to one MP4 (stage 3)
//
// The single-clip exporter in export.hpp takes one source range. This one takes
// a list of segments in timeline order: each segment is a piece of a media file
// at a position on the output, and a segment with no source is a gap that renders
// black frames and silence. Subtitles are drawn at their timeline time, so a cue
// that spans a cut is burned across it.
//
// Video: one track, in order. Audio: the audio stream of each segment's file, or
// silence for a gap. There is no compositing of several tracks and no mixing of
// several audio clips yet - those need decisions the project has not made.
#include <cstdint>
#include <string>
#include <vector>

#include "export.hpp"

namespace cf {

struct TimelineSegment {
    std::string source;         // media file; empty means a gap
    int64_t timelineStartMs = 0;
    int64_t durationMs = 0;
    int64_t sourceInMs = 0;     // ignored when source is empty
};

struct TimelineExportSettings {
    std::string output;
    std::vector<TimelineSegment> segments;  // timeline order, non-overlapping
    int64_t totalMs = 0;                    // 0 = end of the last segment
    int width = 0;                          // 0 = the first source's width
    int height = 0;
    int fps = 0;                            // 0 = 25
    int videoBitrateKbps = 4000;
    int audioBitrateKbps = 128;
    std::string assText;                    // complete ASS document, empty = none
    std::string fontFile;
    std::string fontDir;
};

enum class TimelineExportStatus { Ok, Cancelled, Failed };

struct TimelineExportResult {
    TimelineExportStatus status = TimelineExportStatus::Failed;
    std::string error;
    int64_t framesWritten = 0;
    int64_t audioSamples = 0;
    int width = 0;
    int height = 0;
    int fps = 0;
    std::string videoEncoder;
    std::string audioEncoder;
};

// Synchronous. Progress is reported once per written frame. Cancelling stops the
// work, closes the file and deletes it, so a cancelled export leaves nothing.
TimelineExportResult exportTimeline(const TimelineExportSettings& settings,
                                    const ExportProgress& progress = nullptr,
                                    const ExportCancel& cancel = nullptr);

} // namespace cf
