#pragma once
// ClipForge Studio - what an export will contain, decided by the engine.
//
// The exporter can decode, scale, burn and encode, but it must not decide what the
// user asked for: the range, which tracks are visible, which clip is on top and
// where each clip's fades sit are all model questions. This file answers them, so
// the answers can be tested without a decoder and so the interface and the command
// line cannot disagree about what "export the timeline" means.
#include <cstdint>
#include <string>
#include <vector>

#include "timeline.hpp"

namespace cf {

struct ExportOptions {
    // 0 means "the first visible source's size", which the exporter reads from the
    // file itself: the engine has no media library and must not grow one.
    int width = 0;
    int height = 0;
    // 0 means 25. The timeline has no frame rate of its own yet, so the export
    // frame rate is an output decision, not a project one.
    int fps = 0;
    int videoBitrateKbps = 4000;
    int audioBitrateKbps = 128;
    // false = the whole timeline; true = [startMs, endMs).
    bool useRange = false;
    int64_t startMs = 0;
    int64_t endMs = 0;
};

// One piece of one clip, placed on the output. A clip that the range cuts in the
// middle becomes one piece whose `offsetMs` says how far into the clip it starts,
// which is what keeps its fades where the user put them.
struct PlannedClip {
    int trackId = 0;
    int layer = 0;            // 0 = the bottom visible video track
    bool video = false;       // the track is a video track
    std::string source;
    int64_t timelineStartMs = 0;  // in output time, 0 = the start of the export
    int64_t durationMs = 0;
    int64_t sourceInMs = 0;       // where to read the file
    int64_t offsetMs = 0;         // how far into the clip this piece begins
    int64_t clipDurationMs = 0;   // the whole clip's length, for its fades
    double gain = 1.0;
    double trackGain = 1.0;
    int64_t fadeInMs = 0;
    int64_t fadeOutMs = 0;
};

struct ExportPlan {
    std::string error;          // empty when the plan is usable
    int64_t startMs = 0;        // the timeline time the export starts at
    int64_t durationMs = 0;
    int width = 0;
    int height = 0;
    int fps = 25;
    int videoBitrateKbps = 4000;
    int audioBitrateKbps = 128;
    std::vector<PlannedClip> clips;   // video tracks first, then audio, each in order
    bool ok() const { return error.empty() && durationMs > 0; }
};

// Visible video tracks are layered in the order the project stores them: the later
// track is on top. Muted tracks contribute no audio; hidden tracks contribute
// nothing at all.
ExportPlan planTimelineExport(const Timeline& timeline, const ExportOptions& options);

} // namespace cf
