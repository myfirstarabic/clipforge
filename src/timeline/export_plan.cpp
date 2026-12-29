#include "export_plan.hpp"

#include <algorithm>

namespace cf {
namespace {

int64_t timelineEnd(const Timeline& timeline) {
    int64_t end = 0;
    for (const Clip& clip : timeline.clips()) end = std::max(end, clip.end());
    return end;
}

} // namespace

ExportPlan planTimelineExport(const Timeline& timeline, const ExportOptions& options) {
    ExportPlan plan;
    plan.fps = options.fps > 0 ? options.fps : 25;
    plan.width = options.width > 0 ? options.width : 0;
    plan.height = options.height > 0 ? options.height : 0;
    plan.videoBitrateKbps = options.videoBitrateKbps;
    plan.audioBitrateKbps = options.audioBitrateKbps;

    const int64_t end = timelineEnd(timeline);
    if (end <= 0) {
        plan.error = "the timeline is empty";
        return plan;
    }

    int64_t start = 0;
    int64_t stop = end;
    if (options.useRange) {
        start = std::max<int64_t>(0, options.startMs);
        stop = std::min(options.endMs, end);
        if (stop <= start) {
            plan.error = "the export range is empty";
            return plan;
        }
    }
    plan.startMs = start;
    plan.durationMs = stop - start;

    // The layer number of each video track, in the project's own order.
    std::vector<int> videoLayer(timeline.tracks().size() + 1, -1);
    int nextLayer = 0;
    std::vector<int> trackGainIndex(timeline.tracks().size() + 1, -1);
    for (const Track& track : timeline.tracks()) {
        if (track.kind == TrackKind::Video && track.visible) {
            if (track.id >= 0 && std::size_t(track.id) < videoLayer.size())
                videoLayer[std::size_t(track.id)] = nextLayer;
            ++nextLayer;
        }
    }

    // Video first, in layer order, then audio, so a reader of the plan sees the
    // stack in the order it is drawn.
    for (int pass = 0; pass < 2; ++pass) {
        for (const Track& track : timeline.tracks()) {
            const bool isVideo = track.kind == TrackKind::Video;
            if (pass == 0 && !isVideo) continue;
            if (pass == 1 && isVideo) continue;
            if (!track.visible) continue;
            if (pass == 1 && track.muted) continue;
            for (const Clip& clip : timeline.clips()) {
                if (clip.track != track.id) continue;
                const int64_t from = std::max(clip.start, start);
                const int64_t to = std::min(clip.end(), stop);
                if (to <= from) continue;
                PlannedClip planned;
                planned.trackId = track.id;
                planned.video = isVideo;
                planned.layer = isVideo && std::size_t(track.id) < videoLayer.size()
                                    ? videoLayer[std::size_t(track.id)]
                                    : 0;
                planned.source = clip.source;
                planned.timelineStartMs = from - start;
                planned.durationMs = to - from;
                planned.sourceInMs = clip.in + (from - clip.start);
                planned.offsetMs = from - clip.start;
                planned.clipDurationMs = clip.dur;
                planned.gain = clip.gain;
                planned.trackGain = track.gain;
                planned.fadeInMs = clip.fadeInMs;
                planned.fadeOutMs = clip.fadeOutMs;
                plan.clips.push_back(planned);
            }
        }
    }

    if (plan.clips.empty()) {
        plan.error = "nothing in the range has anything to export";
        return plan;
    }
    std::stable_sort(plan.clips.begin(), plan.clips.end(),
                     [](const PlannedClip& a, const PlannedClip& b) {
                         if (a.video != b.video) return a.video;
                         if (a.video && a.layer != b.layer) return a.layer < b.layer;
                         return a.timelineStartMs < b.timelineStartMs;
                     });
    (void)trackGainIndex;
    return plan;
}

} // namespace cf
