// Project file: save/load, relative media paths, missing media and relink,
// autosave and recovery, and the version 1 upgrade path.
#include <cstdio>
#include <cstring>
#include <utility>
#include <filesystem>
#include <string>
#include <vector>

#include "harness.hpp"
#include "project/cfs.hpp"

namespace {

// The test works in the system temporary directory and normalises the
// separator to '/', the form the engine documents for stored paths.
std::string makeTempDir() {
    std::string dir = std::filesystem::temp_directory_path().string();
    for (char& c : dir)
        if (c == '\\') c = '/';
    return dir + "/cf-project-test";
}

const std::string kDir = makeTempDir();
const std::string kArabic = "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7";

void resetDir() {
    std::filesystem::create_directories(kDir + "/media/other");
    const std::string files[] = {"/a.cfs",     "/a.cfs.bak", "/a.cfs.autosave",
                                 "/ass.cfs",   "/ass.cfs.bak", "/subs.ass",
                                 "/v1.cfs",    "/bad.cfs",   "/media/clip.mp4",
                                 "/media/other/clip.mp4", "/media/other/dup.mp4"};
    for (const auto& f : files) std::remove((kDir + f).c_str());
}

cf::Project sample() {
    cf::Project p;
    p.name = "Demo";
    const int v = p.timeline.tracks()[0].id;
    const int a = p.timeline.addTrack(cf::TrackKind::Audio);
    p.timeline.addClip(v, kDir + "/media/clip.mp4", 0, 0, 2000, "intro");
    p.timeline.addClip(v, kDir + "/media/clip.mp4", 2000, 2000, 1500);
    p.timeline.addClip(a, kDir + "/media/clip.mp4", 0, 0, 3500);
    p.timeline.setPlayhead(1200);
    p.timeline.addMark(500);
    p.subtitles.replaceAll({{1, 0, 1000, kArabic, "", "", ""}, {2, 1200, 1800, "second", "", "", ""}});
    return p;
}

const std::string kAss =
    "[Script Info]\n"
    "Title: Sidecar\n"
    "ScriptType: v4.00+\n"
    "\n"
    "[V4+ Styles]\n"
    "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
    "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, "
    "Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
    "Style: Arabic,Amiri,52,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,1,"
    "2,20,20,20,1\n"
    "\n"
    "[Events]\n"
    "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
    "Dialogue: 0,0:00:01.00,0:00:02.00,Arabic,,0,0,0,," + kArabic + "\n";

} // namespace

int main() {
    resetDir();
    CHECK(cf::writeFileAtomic(kDir + "/media/clip.mp4", "not really a video", nullptr));

    // ---------------------------------------------------------------------
    // save and load round trip
    // ---------------------------------------------------------------------
    {
        cf::Project p = sample();
        std::string err;
        CHECK_MSG(p.save(kDir + "/a.cfs", &err), err);
        CHECK(cf::fileExists(kDir + "/a.cfs"));

        cf::Project q;
        CHECK_MSG(q.load(kDir + "/a.cfs", &err), err);
        CHECK(q.name == "Demo");
        CHECK(q.timeline.tracks().size() == 2);
        CHECK(q.timeline.tracks()[0].kind == cf::TrackKind::Video);
        CHECK(q.timeline.tracks()[1].kind == cf::TrackKind::Audio);
        CHECK(q.timeline.clips().size() == 3);
        CHECK(q.timeline.playhead() == 1200);
        CHECK(q.timeline.marks().size() == 1 && q.timeline.marks()[0] == 500);
        CHECK(q.subtitles.size() == 2);
        CHECK(q.subtitles.cues()[0].text == kArabic);
        CHECK(q.timeline.duration() == 3500);
        CHECK(q.missingMedia().empty()); // the media file exists next to the project

        // saving what we loaded produces the same bytes
        const std::string once = q.serialise(kDir);
        cf::Project r;
        CHECK(r.loadText(once, kDir, &err));
        CHECK(r.serialise(kDir) == once);

        // ids stay unique after loading: new edits cannot collide
        const int v = q.timeline.tracks()[0].id;
        const int fresh = q.timeline.addClip(v, "new.mp4", 5000, 0, 100);
        CHECK(fresh != 0);
        int withSameId = 0;
        for (const auto& c : q.timeline.clips())
            if (c.id == fresh) ++withSameId;
        CHECK(withSameId == 1);
    }

    // ---------------------------------------------------------------------
    // relative media paths
    // ---------------------------------------------------------------------
    {
        cf::Project p = sample();
        const std::string text = p.serialise(kDir);
        CHECK(text.find("\"media/clip.mp4\"") != std::string::npos);
        CHECK(text.find(kDir + "/media/clip.mp4") == std::string::npos);
        CHECK(text.find("\"format\": \"clipforge-project\"") != std::string::npos);
        CHECK(text.find("\"version\": 3") != std::string::npos);

        cf::Project q;
        CHECK(q.loadText(text, kDir));
        q.path = kDir + "/a.cfs"; // the base for relative media paths
        CHECK(q.timeline.clips()[0].source == "media/clip.mp4");
        CHECK(q.resolve("media/clip.mp4") == kDir + "/media/clip.mp4");
        CHECK(q.resolve("/abs/path.mp4") == "/abs/path.mp4");
        CHECK(q.missingMedia().empty());
    }

    // ---------------------------------------------------------------------
    // missing media and relinking
    // ---------------------------------------------------------------------
    {
        cf::Project p;
        p.path = kDir + "/proj.cfs";
        const int v = p.timeline.tracks()[0].id;
        p.timeline.addClip(v, "media/missing.mp4", 0, 0, 1000);
        p.timeline.addClip(v, "media/missing.mp4", 1000, 1000, 1000);
        auto missing = p.missingMedia();
        CHECK(missing.size() == 1);
        CHECK(missing[0].source == "media/missing.mp4");
        CHECK(missing[0].clipCount == 2);

        CHECK(p.relink("media/missing.mp4", "media/clip.mp4") == 2);
        CHECK(p.timeline.clips()[0].source == "media/clip.mp4");
        CHECK(p.missingMedia().empty());
        CHECK(p.undo()); // relinking goes through the timeline history
        CHECK(p.timeline.clips()[0].source == "media/missing.mp4");
    }
    {
        // matching by file name, only when exactly one candidate fits
        cf::Project p;
        p.path = kDir + "/proj.cfs";
        const int v = p.timeline.tracks()[0].id;
        p.timeline.addClip(v, "media/gone.mp4", 0, 0, 1000); // not next to the project
        p.timeline.addClip(v, "media/dup.mp4", 2000, 0, 1000);
        CHECK(p.missingMedia().size() == 2);
        cf::writeFileAtomic(kDir + "/media/other/gone.mp4", "x", nullptr);

        // two candidates share the name dup.mp4, so that one is left alone
        const std::vector<std::string> pool = {kDir + "/media/other/gone.mp4",
                                               kDir + "/media/other/dup.mp4",
                                               kDir + "/elsewhere/dup.mp4"};
        CHECK(p.candidatesFor("media/gone.mp4", pool).size() == 1);
        CHECK(p.candidatesFor("media/dup.mp4", pool).size() == 2);
        CHECK(p.relinkByBasename(pool) == 1); // gone.mp4 is relinked, dup.mp4 is ambiguous
        CHECK(p.timeline.clips()[0].source == kDir + "/media/other/gone.mp4");
        CHECK(p.timeline.clips()[1].source == "media/dup.mp4");
        CHECK(p.missingMedia().size() == 1);
        CHECK(p.missingMedia()[0].source == "media/dup.mp4");
    }

    // ---------------------------------------------------------------------
    // version 1 files from ClipForge 0.1 still open
    // ---------------------------------------------------------------------
    {
        const std::string v1 =
            "{\"version\":1,\"clips\":[{\"id\":1,\"track\":0,\"start\":0,\"in\":0,\"dur\":1000,"
            "\"source\":\"a.mp4\"},{\"id\":2,\"track\":0,\"start\":1000,\"in\":0,\"dur\":500,"
            "\"source\":\"b.mp4\"}],\"subtitles\":[{\"start\":0,\"end\":900,\"text\":\"" +
            kArabic + "\"}]}";
        cf::writeFileAtomic(kDir + "/v1.cfs", v1, nullptr);
        cf::Project p;
        std::string err;
        CHECK_MSG(p.load(kDir + "/v1.cfs", &err), err);
        CHECK(p.timeline.clips().size() == 2);
        CHECK(p.timeline.tracks().size() == 1); // clips on track 0 land on the default track
        CHECK(p.subtitles.size() == 1);
        CHECK(p.subtitles.cues()[0].text == kArabic);
    }

    // ---------------------------------------------------------------------
    // refusing bad input
    // ---------------------------------------------------------------------
    {
        cf::Project p;
        std::string err;
        CHECK(!p.loadText("{ not json", kDir, &err));
        CHECK(!err.empty());
        CHECK(!p.loadText("{\"version\":4}", kDir, &err));
        CHECK(err.find("newer") != std::string::npos);
        CHECK(!p.loadText("{\"clips\":[]}", kDir, &err));
        CHECK(!p.load(kDir + "/does-not-exist.cfs", &err));
    }

    // ---------------------------------------------------------------------
    // .bak on overwrite, recovery of the last good project
    // ---------------------------------------------------------------------
    {
        cf::Project p;
        const int v = p.timeline.tracks()[0].id;
        p.timeline.addClip(v, "one.mp4", 0, 0, 1000);
        CHECK(p.save(kDir + "/a.cfs"));
        p.timeline.addClip(v, "two.mp4", 2000, 0, 1000);
        CHECK(p.save(kDir + "/a.cfs"));
        CHECK(cf::fileExists(kDir + "/a.cfs.bak"));

        cf::Project bak;
        CHECK(bak.load(kDir + "/a.cfs.bak"));
        CHECK(bak.timeline.clips().size() == 1); // the previous version

        cf::Project loaded;
        CHECK(loaded.load(kDir + "/a.cfs"));
        CHECK(loaded.timeline.clips().size() == 2);

        // corrupt the project: recovery falls back to .bak
        cf::writeFileAtomic(kDir + "/a.cfs", "{\"version\":2,\"clips\":[", nullptr);
        cf::Project recovered;
        std::string source;
        std::string err;
        CHECK_MSG(cf::Project::recover(kDir + "/a.cfs", recovered, &source, &err), err);
        CHECK(source == kDir + "/a.cfs.bak");
        CHECK(recovered.timeline.clips().size() == 1);
        CHECK(recovered.path == kDir + "/a.cfs"); // keeps saving to the real file
    }

    // ---------------------------------------------------------------------
    // autosave snapshot
    // ---------------------------------------------------------------------
    {
        cf::Project p;
        const int v = p.timeline.tracks()[0].id;
        p.timeline.addClip(v, "auto.mp4", 0, 0, 1500);
        CHECK(p.save(kDir + "/a.cfs"));
        p.timeline.addClip(v, "later.mp4", 2000, 0, 500);
        std::string err;
        CHECK_MSG(p.writeAutosave(&err), err);
        CHECK(cf::fileExists(cf::Project::autosavePathFor(kDir + "/a.cfs")));

        // no project and no .bak left: the autosave snapshot comes back
        std::remove((kDir + "/a.cfs").c_str());
        std::remove((kDir + "/a.cfs.bak").c_str());
        cf::Project recovered;
        std::string source;
        CHECK_MSG(cf::Project::recover(kDir + "/a.cfs", recovered, &source, &err), err);
        CHECK(source == cf::Project::autosavePathFor(kDir + "/a.cfs"));
        CHECK(recovered.timeline.clips().size() == 2); // the snapshot holds the newer edits

        cf::Project nothing;
        CHECK(!cf::Project::recover(kDir + "/nothing.cfs", nothing, &source, &err));
        CHECK(!err.empty());
    }

    // ---------------------------------------------------------------------
    // an ASS sidecar restores the style block on load
    // ---------------------------------------------------------------------
    {
        cf::writeFileAtomic(kDir + "/subs.ass", kAss, nullptr);
        cf::Project p;
        std::string err;
        CHECK(p.subtitles.loadText(kAss, &err));
        p.subtitleSource = "subs.ass";
        const int v = p.timeline.tracks()[0].id;
        p.timeline.addClip(v, "media/clip.mp4", 0, 0, 3000);
        CHECK_MSG(p.save(kDir + "/ass.cfs", &err), err);

        cf::Project q;
        CHECK_MSG(q.load(kDir + "/ass.cfs", &err), err);
        CHECK(q.subtitles.format() == cf::SubtitleList::Format::Ass);
        CHECK(q.subtitles.size() == 1);
        const std::string out = q.subtitles.text();
        CHECK(out.find("Style: Arabic,Amiri,52,") != std::string::npos);
        CHECK(out.find(kArabic) != std::string::npos);

        // the sidecar is optional: without it the cues still load
        std::remove((kDir + "/subs.ass").c_str());
        cf::Project r;
        CHECK_MSG(r.load(kDir + "/ass.cfs", &err), err);
        CHECK(r.subtitles.size() == 1);
        CHECK(r.subtitles.format() == cf::SubtitleList::Format::Ass);
    }

    // Windows-style paths: '\\' is a separator for the path helpers too, and a
    // source under the project folder is still stored relative to it.
    {
        CHECK(cf::baseName("C:\\videos\\clip.mp4") == "clip.mp4");
        CHECK(cf::dirName("C:\\videos\\clip.mp4") == "C:\\videos");
        CHECK(cf::isAbsolutePath("C:\\videos\\clip.mp4"));
        CHECK(cf::joinPath("C:\\projects", "media/clip.mp4") == "C:\\projects/media/clip.mp4");

        cf::Project w;
        const int v = w.timeline.tracks()[0].id;
        w.timeline.addClip(v, "C:\\work\\demo\\media\\clip.mp4", 0, 0, 1000);
        const std::string text = w.serialise("C:\\work\\demo");
        CHECK(text.find("C:") == std::string::npos);
        CHECK(text.find("media") != std::string::npos);
    }

    // ---------------------------------------------------------------------
    // audio settings: round trip, and a version 2 file loads at unity
    // ---------------------------------------------------------------------
    {
        cf::Project p = sample();
        const int clipId = p.timeline.clips().front().id;
        CHECK(p.timeline.setClipGain(clipId, 0.75));
        CHECK(p.timeline.setClipFades(clipId, 100, 250));
        CHECK(p.timeline.setTrackGain(p.timeline.tracks().front().id, 0.5));

        const std::string text = p.serialise(kDir);
        cf::Project q;
        std::string err;
        CHECK_MSG(q.loadText(text, kDir, &err), err);
        CHECK(q.timeline.clips().size() == p.timeline.clips().size());
        CHECK(q.timeline.clips().front().gain == 0.75);
        CHECK(q.timeline.clips().front().fadeInMs == 100);
        CHECK(q.timeline.clips().front().fadeOutMs == 250);
        CHECK(q.timeline.tracks().front().gain == 0.5);
        CHECK(q.serialise(kDir) == text);  // byte identical after a round trip

        // The same document with the audio keys renamed away and the version set
        // back to 2: that is what an older ClipForge wrote, and it must load at
        // unity rather than fail or invent a value. The keys are renamed rather
        // than deleted so the JSON stays valid.
        std::string v2 = text;
        for (const std::pair<const char*, const char*> key : {std::make_pair("\"gain\"", "\"_gain\""),
                                                             std::make_pair("\"fadeIn\"", "\"_fadeIn\""),
                                                             std::make_pair("\"fadeOut\"", "\"_fadeOut\"")}) {
            std::size_t at = v2.find(key.first);
            while (at != std::string::npos) {
                v2.replace(at, std::strlen(key.first), key.second);
                at = v2.find(key.first, at + std::strlen(key.second));
            }
        }
        {
            const std::string v3 = "\"version\": 3";
            const std::size_t at = v2.find(v3);
            CHECK(at != std::string::npos);
            if (at != std::string::npos) v2.replace(at, v3.size(), "\"version\": 2");
        }
        cf::Project old;
        CHECK_MSG(old.loadText(v2, kDir, &err), err);
        CHECK(!old.timeline.clips().empty());
        if (!old.timeline.clips().empty()) {
            CHECK(old.timeline.clips().front().gain == 1.0);
            CHECK(old.timeline.clips().front().fadeInMs == 0);
            CHECK(old.timeline.clips().front().fadeOutMs == 0);
        }
        CHECK(!old.timeline.tracks().empty());
        if (!old.timeline.tracks().empty()) CHECK(old.timeline.tracks().front().gain == 1.0);
    }

    return tst::summary("project");
}
