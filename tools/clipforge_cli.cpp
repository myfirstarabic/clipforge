// clipforge_cli - a small console front end for the engine.
//
// It exists so the engine can be exercised without Qt: inspect a subtitle file,
// shift it, inspect or verify a project, and export subtitles between formats.
//
//   clipforge_cli srt-info  <file>
//   clipforge_cli srt-shift <file> <ms> <out-file>
//   clipforge_cli convert   <in-file> <out-file>       (.srt <-> .ass)
//   clipforge_cli project-info   <file.cfs>
//   clipforge_cli project-verify <file.cfs>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "project/cfs.hpp"
#include "subtitles/subtitles.hpp"

namespace {

int usage() {
    std::printf(
        "clipforge_cli 0.2\n"
        "  srt-info <file>                  cue count, span, overlaps, gaps, RTL cues\n"
        "  srt-shift <file> <ms> <out>      shift every cue and write the result\n"
        "  convert <in> <out>               .srt <-> .ass by extension\n"
        "  project-info <file.cfs>          tracks, clips, duration, missing media\n"
        "  project-verify <file.cfs>        parse the project and report problems\n");
    return 2;
}

std::string extensionOf(const std::string& path) {
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return std::string();
    std::string ext = path.substr(dot + 1);
    for (char& c : ext)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return ext;
}

int srtInfo(const std::string& file) {
    std::string data;
    if (!cf::readFile(file, data)) {
        std::fprintf(stderr, "cannot read %s\n", file.c_str());
        return 1;
    }
    cf::SubtitleList list;
    std::string err;
    if (!list.loadText(data, &err)) {
        std::fprintf(stderr, "%s: %s\n", file.c_str(), err.c_str());
        return 1;
    }
    const auto& cues = list.cues();
    std::printf("file      %s\n", file.c_str());
    std::printf("format    %s\n", list.format() == cf::SubtitleList::Format::Ass ? "ASS/SSA" : "SRT");
    std::printf("cues      %zu\n", cues.size());
    std::printf("span      %lld ms .. %lld ms\n", static_cast<long long>(cf::spanStart(cues)),
                static_cast<long long>(cf::spanEnd(cues)));
    int rtl = 0;
    int multiline = 0;
    for (const auto& c : cues) {
        if (cf::hasRtl(c.text)) ++rtl;
        if (c.text.find('\n') != std::string::npos) ++multiline;
    }
    std::printf("rtl cues  %d\n", rtl);
    std::printf("multi-line cues %d\n", multiline);
    std::printf("overlaps  %zu\n", list.overlaps().size());
    const auto gaps = list.gaps();
    std::printf("gaps      %zu\n", gaps.size());
    for (std::size_t i = 0; i < gaps.size() && i < 5; ++i)
        std::printf("  %lld .. %lld\n", static_cast<long long>(gaps[i].first),
                    static_cast<long long>(gaps[i].second));
    return 0;
}

int srtShift(const std::string& file, int64_t ms, const std::string& out) {
    std::string data;
    if (!cf::readFile(file, data)) {
        std::fprintf(stderr, "cannot read %s\n", file.c_str());
        return 1;
    }
    cf::SubtitleList list;
    std::string err;
    if (!list.loadText(data, &err)) {
        std::fprintf(stderr, "%s: %s\n", file.c_str(), err.c_str());
        return 1;
    }
    list.shift(ms);
    if (!cf::writeFileAtomic(out, list.text(), &err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    std::printf("wrote %s (%zu cues, shifted by %lld ms)\n", out.c_str(), list.size(),
                static_cast<long long>(ms));
    return 0;
}

int convert(const std::string& in, const std::string& out) {
    std::string data;
    if (!cf::readFile(in, data)) {
        std::fprintf(stderr, "cannot read %s\n", in.c_str());
        return 1;
    }
    cf::SubtitleList list;
    std::string err;
    if (!list.loadText(data, &err)) {
        std::fprintf(stderr, "%s: %s\n", in.c_str(), err.c_str());
        return 1;
    }
    const std::string ext = extensionOf(out);
    const cf::SubtitleList::Format target =
        ext == "ass" || ext == "ssa" ? cf::SubtitleList::Format::Ass : cf::SubtitleList::Format::Srt;
    if (!cf::writeFileAtomic(out, list.textAs(target), &err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    std::printf("wrote %s (%zu cues)\n", out.c_str(), list.size());
    return 0;
}

int projectInfo(const std::string& file) {
    cf::Project p;
    std::string err;
    if (!p.load(file, &err)) {
        std::fprintf(stderr, "%s: %s\n", file.c_str(), err.c_str());
        return 1;
    }
    std::printf("project   %s\n", p.name.c_str());
    std::printf("tracks    %zu\n", p.timeline.tracks().size());
    for (const auto& t : p.timeline.tracks())
        std::printf("  #%d %-8s %-8s %s%s%s\n", t.id, cf::trackKindName(t.kind), t.name.c_str(),
                    t.locked ? "locked " : "", t.muted ? "muted " : "",
                    t.visible ? "" : "hidden");
    std::printf("clips     %zu\n", p.timeline.clips().size());
    std::printf("duration  %lld ms\n", static_cast<long long>(p.timeline.duration()));
    std::printf("subtitles %zu (%s)\n", p.subtitles.size(),
                p.subtitles.format() == cf::SubtitleList::Format::Ass ? "ASS" : "SRT");
    const auto missing = p.missingMedia();
    std::printf("missing   %zu\n", missing.size());
    for (const auto& m : missing)
        std::printf("  %s (used by %d clip(s), looked for %s)\n", m.source.c_str(), m.clipCount,
                    m.resolved.c_str());
    return 0;
}

int projectVerify(const std::string& file) {
    cf::Project p;
    std::string err;
    if (!p.load(file, &err)) {
        std::fprintf(stderr, "FAIL %s: %s\n", file.c_str(), err.c_str());
        return 1;
    }
    const auto overlaps = p.timeline.findOverlaps();
    std::printf("ok        %s\n", file.c_str());
    std::printf("clips     %zu\n", p.timeline.clips().size());
    std::printf("overlaps  %zu\n", overlaps.size());
    for (const auto& o : overlaps)
        std::printf("  clip %d overlaps clip %d\n", o.a, o.b);
    return overlaps.empty() ? 0 : 3;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    const std::string cmd = argv[1];
    if (cmd == "srt-info" && argc == 3) return srtInfo(argv[2]);
    if (cmd == "srt-shift" && argc == 5)
        return srtShift(argv[2], std::strtoll(argv[3], nullptr, 10), argv[4]);
    if (cmd == "convert" && argc == 4) return convert(argv[2], argv[3]);
    if (cmd == "project-info" && argc == 3) return projectInfo(argv[2]);
    if (cmd == "project-verify" && argc == 3) return projectVerify(argv[2]);
    return usage();
}
