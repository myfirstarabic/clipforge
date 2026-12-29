// Smoke test: the behaviours ClipForge 0.1 already had, kept working on the 0.2
// engine. Everything deeper lives in the other test binaries.
#include <string>

#include "timeline/timeline.hpp"
#include "harness.hpp"
#include "subtitles/cue.hpp"
#include "subtitles/srt.hpp"

int main() {
    // --- timeline: append, split, ripple delete, undo, redo ---------------
    cf::Timeline t;
    const int v1 = t.tracks().front().id;
    CHECK(t.tracks().size() == 1);
    CHECK(t.tracks().front().kind == cf::TrackKind::Video);

    const int a = t.appendClip(v1, "a.mp4", 1000);
    const int b = t.appendClip(v1, "b.mp4", 500);
    CHECK(a != 0 && b != 0);
    CHECK(t.duration() == 1500);

    CHECK(t.splitClip(a, 0) == 0);    // at the very start: no split
    CHECK(t.splitClip(a, 1000) == 0); // at the very end: no split
    const int right = t.splitClip(a, 400);
    CHECK(right != 0);
    CHECK(t.clips().size() == 3);
    const cf::Clip* r = t.clip(right);
    CHECK(r != nullptr && r->in == 400 && r->dur == 600 && r->start == 400);

    CHECK(t.rippleDelete(a));
    CHECK(t.duration() == 1100);
    CHECK(t.undo());
    CHECK(t.duration() == 1500);
    CHECK(t.redo());
    CHECK(t.duration() == 1100);

    // --- subtitles: BOM, CRLF, Arabic, shift, round trip -------------------
    const std::string srt =
        "\xEF\xBB\xBF"
        "1\r\n00:00:01,000 --> 00:00:02,500\r\n\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7\r\n\r\n";
    cf::SrtDoc doc;
    std::string err;
    CHECK(cf::parseSrt(srt, doc, &err));
    CHECK(doc.cues.size() == 1);
    CHECK(doc.cues[0].text == "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7"); // "مرحبا"
    CHECK(doc.cues[0].end == 2500);
    CHECK(cf::hasRtl(doc.cues[0].text));

    cf::shift(doc.cues, -2000);
    CHECK(doc.cues[0].start == 0);
    CHECK(doc.cues[0].end == 1500); // the shift is clamped, the cue keeps its length

    CHECK(cf::parseSrt(cf::writeSrt(doc.cues)).cues[0].end == 1500);
    CHECK(!cf::parseSrt("garbage").cues.size());

    // --- undo history is per document and starts empty --------------------
    cf::Timeline fresh;
    CHECK(!fresh.undo());
    CHECK(!fresh.redo());

    return tst::summary("core");
}
