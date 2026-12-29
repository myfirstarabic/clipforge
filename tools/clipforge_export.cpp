// clipforge_export - the engine's export path without any UI.
//
//   clipforge_export probe <file>
//   clipforge_export export --input f --in ms --out ms --output f [options]
//   clipforge_export timeline --project p.cfs --output f [options]
//
// It builds a real cf::Project (one clip on one track, subtitles in the project's
// own document), so the numbers it exports are the numbers the editor would.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <algorithm>
#include <vector>

#include "media/media.hpp"
#include "project/cfs.hpp"
#include "render/export.hpp"
#include "render/timeline_export.hpp"

namespace {

void usage() {
    std::fprintf(stderr,
                 "usage:\n"
                 "  clipforge_export probe <file>\n"
                 "  clipforge_export export --input FILE --output FILE [options]\n"
                 "  clipforge_export timeline --project FILE.cfs --output FILE [options]\n"
                 "\n"
                 "options:\n"
                 "  --in MS             source in point (default 0)\n"
                 "  --out MS            source out point (default: end of file)\n"
                 "  --srt FILE          subtitles to burn in\n"
                 "  --size WxH          output frame size (default: source)\n"
                 "  --fps N             output frame rate (default: source)\n"
                 "  --bitrate KBPS      video bitrate (default 4000)\n"
                 "  --font NAME         font family for burned subtitles (default DejaVu Sans)\n"
                 "  --font-file FILE    font file for libass (platforms without fontconfig)\n"
                 "  --font-dir DIR      directory of fonts for libass (Android: the bundled fonts)\n"
                 "  --no-subs           export without burning subtitles\n"
                 "  --write-ass FILE    write the ASS document that gets burned (for inspection)\n"
                 "  --cancel-after-ms N cancel once N ms of wall time have passed (tests cancellation)\n"
                 "  --cancel-after-frames N cancel after N encoded frames (tests cancellation)\n"
                 "\n"
                 "timeline options: --project FILE.cfs --output FILE, plus --size, --fps,\n"
                 "  --bitrate, --font, --font-file, --font-dir, --no-subs, --write-ass and the\n"
                 "  two cancel options. The first visible video track is exported, with a gap\n"
                 "  wherever the timeline has no clip.\n");
}

bool takeValue(int argc, char** argv, int& i, const char* name, std::string& out) {
    if (i + 1 >= argc) {
        std::fprintf(stderr, "%s needs a value\n", name);
        return false;
    }
    out = argv[++i];
    return true;
}

int doProbe(const std::string& path) {
    cf::MediaInfo info;
    std::string error;
    if (!cf::probeMedia(path, info, &error)) {
        std::fprintf(stderr, "probe failed: %s\n", error.c_str());
        return 1;
    }
    std::printf("file: %s\n", path.c_str());
    std::printf("duration_ms: %lld\n", static_cast<long long>(info.durationMs));
    std::printf("video: %dx%d at %.3f fps (%s)\n", info.width, info.height, info.fps,
                info.videoCodec.c_str());
    if (info.hasAudio)
        std::printf("audio: %d Hz, %d channel(s) (%s)\n", info.sampleRate, info.channels,
                    info.audioCodec.c_str());
    else
        std::printf("audio: none\n");
    return 0;
}

} // namespace


// Export a whole project: the first visible video track, clip by clip, with the
// gaps between clips rendered as black and the subtitles burned at their timeline
// time. This is the same code path the editor's export button uses.
int doTimeline(int argc, char** argv) {
    std::string projectPath, output, font = "DejaVu Sans", fontFile, fontDir, size, writeAss;
    long long cancelAfterMs = -1, cancelAfterFrames = -1;
    int fps = 0, bitrate = 4000;
    bool burn = true;

    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        std::string v;
        if (a == "--project") {
            if (!takeValue(argc, argv, i, "--project", projectPath)) return 1;
        } else if (a == "--output") {
            if (!takeValue(argc, argv, i, "--output", output)) return 1;
        } else if (a == "--size") {
            if (!takeValue(argc, argv, i, "--size", size)) return 1;
        } else if (a == "--fps") {
            if (!takeValue(argc, argv, i, "--fps", v)) return 1;
            fps = std::atoi(v.c_str());
        } else if (a == "--bitrate") {
            if (!takeValue(argc, argv, i, "--bitrate", v)) return 1;
            bitrate = std::atoi(v.c_str());
        } else if (a == "--font") {
            if (!takeValue(argc, argv, i, "--font", font)) return 1;
        } else if (a == "--font-file") {
            if (!takeValue(argc, argv, i, "--font-file", fontFile)) return 1;
        } else if (a == "--font-dir") {
            if (!takeValue(argc, argv, i, "--font-dir", fontDir)) return 1;
        } else if (a == "--write-ass") {
            if (!takeValue(argc, argv, i, "--write-ass", writeAss)) return 1;
        } else if (a == "--cancel-after-ms") {
            if (!takeValue(argc, argv, i, "--cancel-after-ms", v)) return 1;
            cancelAfterMs = std::atoll(v.c_str());
        } else if (a == "--cancel-after-frames") {
            if (!takeValue(argc, argv, i, "--cancel-after-frames", v)) return 1;
            cancelAfterFrames = std::atoll(v.c_str());
        } else if (a == "--no-subs") {
            burn = false;
        } else {
            std::fprintf(stderr, "unknown option: %s\n", a.c_str());
            usage();
            return 1;
        }
    }

    if (projectPath.empty() || output.empty()) {
        usage();
        return 1;
    }

    cf::Project project;
    std::string error;
    if (!project.load(projectPath, &error)) {
        std::fprintf(stderr, "cannot open %s: %s\n", projectPath.c_str(), error.c_str());
        return 1;
    }

    // Every visible video track is exported, in the order the project stores
    // them: the later one is drawn on top. That is the whole stacking rule.
    std::vector<const cf::Track*> videoTracks;
    for (const cf::Track& t : project.timeline.tracks())
        if (t.kind == cf::TrackKind::Video && t.visible) videoTracks.push_back(&t);
    if (videoTracks.empty()) {
        std::fprintf(stderr, "the project has no visible video track\n");
        return 1;
    }

    cf::TimelineExportSettings settings;
    settings.output = output;
    settings.fps = fps;
    settings.videoBitrateKbps = bitrate;
    settings.fontFile = fontFile;
    settings.fontDir = fontDir;

    int64_t total = 0;
    for (std::size_t layer = 0; layer < videoTracks.size(); ++layer) {
        for (const cf::Clip& clip : project.timeline.clips()) {
            if (clip.track != videoTracks[layer]->id) continue;
            cf::TimelineSegment seg;
            seg.source = project.resolve(clip.source);
            seg.timelineStartMs = clip.start;
            seg.durationMs = clip.dur;
            seg.sourceInMs = clip.in;
            seg.layer = int(layer);
            settings.segments.push_back(seg);
            total = std::max(total, clip.start + clip.dur);
        }
    }
    if (settings.segments.empty()) {
        std::fprintf(stderr, "no visible video track has a clip to export\n");
        return 1;
    }
    std::sort(settings.segments.begin(), settings.segments.end(),
              [](const cf::TimelineSegment& a, const cf::TimelineSegment& b) {
                  if (a.layer != b.layer) return a.layer < b.layer;
                  return a.timelineStartMs < b.timelineStartMs;
              });
    settings.totalMs = total;

    // Every visible track contributes audio: a video clip's own sound and an
    // audio track's clip are the same thing to the mixer.
    for (const cf::Clip& clip : project.timeline.clips()) {
        const cf::Track* owner = nullptr;
        for (const cf::Track& t : project.timeline.tracks())
            if (t.id == clip.track) owner = &t;
        if (!owner || !owner->visible || owner->muted) continue;
        cf::TimelineAudioClip voice;
        voice.source = project.resolve(clip.source);
        voice.timelineStartMs = clip.start;
        voice.durationMs = clip.dur;
        voice.sourceInMs = clip.in;
        voice.gain = clip.gain;
        voice.trackGain = owner->gain;
        voice.fadeInMs = clip.fadeInMs;
        voice.fadeOutMs = clip.fadeOutMs;
        settings.audio.push_back(voice);
    }
    std::printf("audio: %d clip(s) mixed, %s\n", int(settings.audio.size()),
                settings.audio.empty() ? "nothing to mix" : "one stereo stream");

    // The plan is printed before the work starts: if the output is wrong, the
    // first question is always what the exporter thought the timeline was.
    std::printf("tracks: %d visible video track(s), %d clip(s), %lld ms\n",
                int(videoTracks.size()), int(settings.segments.size()),
                static_cast<long long>(total));
    for (std::size_t layer = 0; layer < videoTracks.size(); ++layer)
        std::printf("layer %d: %s\n", int(layer), videoTracks[layer]->name.c_str());
    int64_t cursor = 0;
    for (const cf::TimelineSegment& seg : settings.segments) {
        if (seg.timelineStartMs > cursor)
            std::printf("gap: %lld..%lld ms\n", static_cast<long long>(cursor),
                        static_cast<long long>(seg.timelineStartMs));
        std::printf("segment: layer %d %s at %lld ms for %lld ms from %lld ms\n", seg.layer,
                    seg.source.c_str(),
                    static_cast<long long>(seg.timelineStartMs),
                    static_cast<long long>(seg.durationMs),
                    static_cast<long long>(seg.sourceInMs));
        cursor = seg.timelineStartMs + seg.durationMs;
    }
    if (total > cursor) std::printf("gap: %lld..%lld ms\n", static_cast<long long>(cursor),
                                    static_cast<long long>(total));

    std::string assText;
    if (burn && !project.subtitles.cues().empty())
        assText = project.subtitles.textAsWithFont(cf::SubtitleList::Format::Ass, font);
    settings.assText = assText;

    if (!writeAss.empty() && !assText.empty()) {
        if (!cf::writeFileAtomic(writeAss, assText, &error)) {
            std::fprintf(stderr, "cannot write %s: %s\n", writeAss.c_str(), error.c_str());
            return 1;
        }
    }

    if (!size.empty()) {
        const std::size_t x = size.find('x');
        if (x == std::string::npos) {
            std::fprintf(stderr, "--size must look like 640x360\n");
            return 1;
        }
        settings.width = std::atoi(size.substr(0, x).c_str());
        settings.height = std::atoi(size.substr(x + 1).c_str());
    }

    const auto started = std::chrono::steady_clock::now();
    int lastPercent = -1;
    long long framesSeen = 0;
    cf::ExportProgress progress = [&](double fraction) {
        ++framesSeen;
        const int percent = int(fraction * 100.0);
        if (percent != lastPercent && percent % 10 == 0) {
            lastPercent = percent;
            std::printf("progress: %d%%\n", percent);
            std::fflush(stdout);
        }
    };
    cf::ExportCancel cancel;
    if (cancelAfterMs >= 0 || cancelAfterFrames >= 0) {
        cancel = [&]() {
            if (cancelAfterFrames >= 0 && framesSeen >= cancelAfterFrames) return true;
            if (cancelAfterMs >= 0) {
                const auto now = std::chrono::steady_clock::now();
                return std::chrono::duration_cast<std::chrono::milliseconds>(now - started).count() >
                       cancelAfterMs;
            }
            return false;
        };
    }

    const cf::TimelineExportResult result = cf::exportTimeline(settings, progress, cancel);
    if (result.status == cf::TimelineExportStatus::Cancelled) {
        std::printf("cancelled after %lld frames\n", static_cast<long long>(result.framesWritten));
        return 2;
    }
    if (result.status != cf::TimelineExportStatus::Ok) {
        std::fprintf(stderr, "timeline export failed: %s\n", result.error.c_str());
        return 1;
    }
    std::printf("ok: %s\n", output.c_str());
    std::printf("video: %dx%d at %d fps, encoder %s\n", result.width, result.height, result.fps,
                result.videoEncoder.c_str());
    std::printf("frames: %lld, audio samples: %lld, audio encoder: %s\n",
                static_cast<long long>(result.framesWritten),
                static_cast<long long>(result.audioSamples), result.audioEncoder.c_str());
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        usage();
        return 1;
    }
    const std::string command = argv[1];
    if (command == "probe") {
        if (argc < 3) {
            usage();
            return 1;
        }
        return doProbe(argv[2]);
    }
    if (command == "timeline") return doTimeline(argc, argv);
    if (command != "export") {
        usage();
        return 1;
    }

    std::string input, output, srt, font = "DejaVu Sans", fontFile, fontDir, size, writeAss;
    long long inMs = 0, outMs = -1, cancelAfterMs = -1, cancelAfterFrames = -1;
    int fps = 0, bitrate = 4000;
    bool burn = true;

    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        std::string v;
        if (a == "--input") {
            if (!takeValue(argc, argv, i, "--input", input)) return 1;
        } else if (a == "--output") {
            if (!takeValue(argc, argv, i, "--output", output)) return 1;
        } else if (a == "--srt") {
            if (!takeValue(argc, argv, i, "--srt", srt)) return 1;
        } else if (a == "--size") {
            if (!takeValue(argc, argv, i, "--size", size)) return 1;
        } else if (a == "--font") {
            if (!takeValue(argc, argv, i, "--font", font)) return 1;
        } else if (a == "--font-file") {
            if (!takeValue(argc, argv, i, "--font-file", fontFile)) return 1;
        } else if (a == "--font-dir") {
            if (!takeValue(argc, argv, i, "--font-dir", fontDir)) return 1;
        } else if (a == "--in") {
            if (!takeValue(argc, argv, i, "--in", v)) return 1;
            inMs = std::atoll(v.c_str());
        } else if (a == "--out") {
            if (!takeValue(argc, argv, i, "--out", v)) return 1;
            outMs = std::atoll(v.c_str());
        } else if (a == "--fps") {
            if (!takeValue(argc, argv, i, "--fps", v)) return 1;
            fps = std::atoi(v.c_str());
        } else if (a == "--bitrate") {
            if (!takeValue(argc, argv, i, "--bitrate", v)) return 1;
            bitrate = std::atoi(v.c_str());
        } else if (a == "--cancel-after-ms") {
            if (!takeValue(argc, argv, i, "--cancel-after-ms", v)) return 1;
            cancelAfterMs = std::atoll(v.c_str());
        } else if (a == "--cancel-after-frames") {
            if (!takeValue(argc, argv, i, "--cancel-after-frames", v)) return 1;
            cancelAfterFrames = std::atoll(v.c_str());
        } else if (a == "--write-ass") {
            if (!takeValue(argc, argv, i, "--write-ass", writeAss)) return 1;
        } else if (a == "--no-subs") {
            burn = false;
        } else {
            std::fprintf(stderr, "unknown option: %s\n", a.c_str());
            usage();
            return 1;
        }
    }

    if (input.empty() || output.empty()) {
        usage();
        return 1;
    }

    cf::MediaInfo info;
    std::string error;
    if (!cf::probeMedia(input, info, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    if (outMs < 0 || outMs > info.durationMs) outMs = info.durationMs;
    if (outMs <= inMs) {
        std::fprintf(stderr, "empty range: in=%lld out=%lld\n", inMs, outMs);
        return 1;
    }

    int width = 0, height = 0;
    if (!size.empty()) {
        const std::size_t x = size.find('x');
        if (x == std::string::npos) {
            std::fprintf(stderr, "--size must look like 640x360\n");
            return 1;
        }
        width = std::atoi(size.substr(0, x).c_str());
        height = std::atoi(size.substr(x + 1).c_str());
    }

    // The project is the source of truth for what gets exported: one track, one
    // clip trimmed to the requested range, and the subtitles in their document.
    cf::Project project;
    project.name = "Export";
    int track = project.timeline.tracks().empty() ? 0 : project.timeline.tracks().front().id;
    if (track == 0) track = project.timeline.addTrack(cf::TrackKind::Video, "V1");
    const int clipId = project.timeline.addClip(track, input, 0, inMs, outMs - inMs, "export");
    if (clipId == 0) {
        std::fprintf(stderr, "the engine refused to place the clip\n");
        return 1;
    }
    const cf::Clip* clip = project.timeline.clip(clipId);
    if (!clip) {
        std::fprintf(stderr, "the clip vanished from the timeline\n");
        return 1;
    }

    std::string assText;
    if (burn && !srt.empty()) {
        std::string data;
        if (!cf::readFile(srt, data)) {
            std::fprintf(stderr, "cannot read %s\n", srt.c_str());
            return 1;
        }
        if (!project.subtitles.loadText(data, &error)) {
            std::fprintf(stderr, "cannot parse %s: %s\n", srt.c_str(), error.c_str());
            return 1;
        }
        // Cues arrive in source time; the export starts at the clip's in point.
        project.subtitles.shift(-clip->in);
        assText = project.subtitles.textAsWithFont(cf::SubtitleList::Format::Ass, font);
    }

    if (!writeAss.empty() && !assText.empty()) {
        if (!cf::writeFileAtomic(writeAss, assText, &error)) {
            std::fprintf(stderr, "cannot write %s: %s\n", writeAss.c_str(), error.c_str());
            return 1;
        }
    }

    cf::ExportSettings settings;
    settings.input = input;
    settings.output = output;
    settings.inMs = clip->in;
    settings.outMs = clip->in + clip->dur;
    settings.width = width;
    settings.height = height;
    settings.fps = fps;
    settings.videoBitrateKbps = bitrate;
    settings.assText = assText;
    settings.fontFile = fontFile;
    settings.fontDir = fontDir;

    const auto started = std::chrono::steady_clock::now();
    int lastPercent = -1;
    long long framesSeen = 0;
    cf::ExportProgress progress = [&](double fraction) {
        ++framesSeen;
        const int percent = int(fraction * 100.0);
        if (percent != lastPercent && percent % 5 == 0) {
            lastPercent = percent;
            std::printf("progress: %d%%\n", percent);
            std::fflush(stdout);
        }
    };
    cf::ExportCancel cancel;
    if (cancelAfterMs >= 0 || cancelAfterFrames >= 0) {
        cancel = [&]() {
            if (cancelAfterFrames >= 0 && framesSeen >= cancelAfterFrames) return true;
            if (cancelAfterMs >= 0) {
                const auto now = std::chrono::steady_clock::now();
                return std::chrono::duration_cast<std::chrono::milliseconds>(now - started).count() >
                       cancelAfterMs;
            }
            return false;
        };
    }

    const cf::ExportResult result = cf::exportClip(settings, progress, cancel);
    if (result.status == cf::ExportStatus::Cancelled) {
        std::printf("cancelled after %lld frames\n", static_cast<long long>(result.framesWritten));
        return 2;
    }
    if (result.status != cf::ExportStatus::Ok) {
        std::fprintf(stderr, "export failed: %s\n", result.error.c_str());
        return 1;
    }
    std::printf("ok: %s\n", output.c_str());
    std::printf("video: %dx%d at %d fps, encoder %s\n", result.width, result.height, result.fps,
                result.videoEncoder.c_str());
    std::printf("frames: %lld, audio samples: %lld, audio encoder: %s\n",
                static_cast<long long>(result.framesWritten),
                static_cast<long long>(result.audioSamples),
                result.audioEncoder.empty() ? "none" : result.audioEncoder.c_str());
    return 0;
}
