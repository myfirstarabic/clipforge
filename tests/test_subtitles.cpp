// Subtitles: SubRip and ASS round trips, Arabic and RTL text, every cue
// operation, and the undo history of the subtitle list.
#include <string>
#include <vector>

#include "harness.hpp"
#include "subtitles/ass.hpp"
#include "subtitles/cue.hpp"
#include "subtitles/srt.hpp"
#include "subtitles/subtitles.hpp"

namespace {

// "مرحبا" and friends, spelled out in bytes so the test does not depend on the
// source file's encoding.
const std::string kArabic = "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7";             // marhaba
const std::string kArabic2 = "\xD8\xA8\xD8\xA7\xD9\x84\xD8\xB9\xD8\xA7\xD9\x84\xD9\x85"; // bil-3alam
const std::string kArabicLine2 = "\xD9\x81\xD9\x8A \xD9\x83\xD9\x84\xD9\x8A\xD8\xA8"; // fi klib

cf::Cue cue(int64_t a, int64_t b, const std::string& text = std::string()) {
    cf::Cue c;
    c.start = a;
    c.end = b;
    c.text = text;
    return c;
}

} // namespace

int main() {
    std::string err;

    // =====================================================================
    // SubRip
    // =====================================================================
    {
        const std::string srt = "1\n00:00:01,000 --> 00:00:02,500\n" + kArabic +
                                "\n\n2\n00:00:03,000 --> 00:00:04,000\nline one\nline two\n\n";
        cf::SrtDoc doc;
        CHECK(cf::parseSrt(srt, doc, &err));
        CHECK(doc.cues.size() == 2);
        CHECK(doc.cues[0].start == 1000 && doc.cues[0].end == 2500);
        CHECK(doc.cues[0].text == kArabic);
        CHECK(doc.cues[1].text == "line one\nline two");
        CHECK(doc.cues[0].index == 1 && doc.cues[1].index == 2);
        CHECK(cf::hasRtl(doc.cues[0].text));
        CHECK(!cf::hasRtl("plain latin"));
        CHECK(cf::writeSrt(doc.cues, doc.fmt) == srt); // byte identical
    }
    {
        // CRLF and a BOM must survive the round trip
        const std::string srt = "\xEF\xBB\xBF"
                                "1\r\n00:00:01,000 --> 00:00:02,500\r\n" +
                                kArabic + "\r\n\r\n";
        cf::SrtDoc doc;
        CHECK(cf::parseSrt(srt, doc, &err));
        CHECK(doc.fmt.bom);
        CHECK(doc.fmt.eol == "\r\n");
        CHECK(cf::writeSrt(doc.cues, doc.fmt) == srt);
    }
    {
        // dot separators, one-digit hours and a short fraction are accepted and
        // preserved
        const std::string srt = "1\n0:00:01.5 --> 0:00:02.25\nx\n\n";
        cf::SrtDoc doc;
        CHECK(cf::parseSrt(srt, doc, &err));
        CHECK(doc.cues[0].start == 1500);
        CHECK(doc.cues[0].end == 2250);
        CHECK(cf::writeSrt(doc.cues, doc.fmt) == srt);
    }
    {
        // position data after the arrow, and a missing blank line between cues
        const std::string srt =
            "1\n00:00:01,000 --> 00:00:02,000 X1:100 X2:200 Y1:300 Y2:400\nfirst\n"
            "2\n00:00:03,000 --> 00:00:04,000\nsecond\n";
        cf::SrtDoc doc;
        CHECK(cf::parseSrt(srt, doc, &err));
        CHECK(doc.cues.size() == 2);
        CHECK(doc.cues[0].text == "first");
        CHECK(doc.cues[1].text == "second");
    }
    {
        cf::SrtDoc doc;
        CHECK(!cf::parseSrt("not a subtitle at all\n", doc, &err));
        CHECK(!err.empty());
        CHECK(!cf::parseSrt("", doc, &err));
        // a cue whose end is not after its start is dropped
        CHECK(!cf::parseSrt("1\n00:00:02,000 --> 00:00:01,000\nx\n\n", doc, &err));
    }
    {
        CHECK(cf::srtTime(0) == "00:00:00,000");
        CHECK(cf::srtTime(3723004) == "01:02:03,004");
        int64_t ms = 0;
        CHECK(cf::parseSrtTime("01:02:03,004", ms) && ms == 3723004);
        CHECK(cf::parseSrtTime("1:02:03.4", ms) && ms == 3723400);
        CHECK(!cf::parseSrtTime("1:2", ms));
        CHECK(cf::isSrtTimestampLine("00:00:01,000 --> 00:00:02,000"));
        CHECK(!cf::isSrtTimestampLine("00:00:01,000 -> 00:00:02,000"));
    }

    // =====================================================================
    // cue operations
    // =====================================================================
    {
        std::vector<cf::Cue> cues = {cue(1000, 2500), cue(3000, 4000)};
        cf::shift(cues, -2000); // clamped to -1000: nothing may start before zero
        CHECK(cues[0].start == 0 && cues[0].end == 1500);
        CHECK(cues[1].start == 2000 && cues[1].end == 3000);
        cf::shift(cues, 500);
        CHECK(cues[0].start == 500 && cues[0].end == 2000);
        cf::shift(cues, 0);
        CHECK(cues[0].start == 500);
    }
    {
        std::vector<cf::Cue> cues = {cue(0, 1000), cue(1000, 2000)};
        cf::stretch(cues, 4000);
        CHECK(cues[0].start == 0 && cues[0].end == 2000);
        CHECK(cues[1].start == 2000 && cues[1].end == 4000);
        CHECK(cf::spanEnd(cues) == 4000);
        cf::stretch(cues, 0); // ignored
        CHECK(cf::spanEnd(cues) == 4000);
    }
    {
        // split at a time inside a cue, and at the exact boundaries
        std::vector<cf::Cue> cues = {cue(1000, 3000, "hello world")};
        CHECK(cf::splitAt(cues, 1000) == 0);
        CHECK(cf::splitAt(cues, 3000) == 0);
        CHECK(cf::splitAt(cues, 2000) == 1);
        CHECK(cues.size() == 2);
        CHECK(cues[0].start == 1000 && cues[0].end == 2000);
        CHECK(cues[1].start == 2000 && cues[1].end == 3000);
        CHECK(cues[0].text == "hello");
        CHECK(cues[1].text == "world");
        CHECK(cf::splitAt(cues, 2000) == 0); // now on a boundary
    }
    {
        // multi-line text splits on the line break
        std::vector<cf::Cue> cues = {cue(0, 2000, "line one\nline two")};
        CHECK(cf::splitAt(cues, 1000) == 1);
        CHECK(cues[0].text == "line one");
        CHECK(cues[1].text == "line two");
    }
    {
        // Arabic splits at a word boundary and keeps every byte
        std::vector<cf::Cue> cues = {cue(0, 1000, kArabic + " " + kArabic2)};
        CHECK(cf::splitAt(cues, 500) == 1);
        CHECK(cues[0].text == kArabic);
        CHECK(cues[1].text == kArabic2);
        CHECK(cf::utf8Count(kArabic) == 5);
    }
    {
        // override tags stay with the text they belong to
        std::string tail;
        const std::string first = cf::splitTextAt("{\\an8}hello world", 0.5, tail);
        CHECK(first == "{\\an8}hello");
        CHECK(tail == "world");
        // one word and no space: nothing is invented
        const std::string whole = cf::splitTextAt(kArabic, 0.5, tail);
        CHECK(whole == kArabic);
        CHECK(tail.empty());
    }
    {
        // merging
        std::vector<cf::Cue> cues = {cue(0, 1000, "a"), cue(1000, 2000, "b"), cue(2600, 3000, "c")};
        CHECK(cf::mergeAdjacent(cues, 0) == 1);
        CHECK(cues.size() == 2);
        CHECK(cues[0].end == 2000);
        CHECK(cues[0].text == "a\nb");
        CHECK(cf::mergeAdjacent(cues, 400) == 0); // 600 ms gap is too wide
        CHECK(cf::mergeAdjacent(cues, 600) == 1);
        CHECK(cues.size() == 1 && cues[0].end == 3000);
        CHECK(cues[0].text == "a\nb\nc");
    }
    {
        // clamping to a range
        std::vector<cf::Cue> cues = {cue(0, 500, "gone"), cue(800, 1500, "cut"),
                                     cue(2000, 2500, "kept"), cue(2800, 3500, "cut2")};
        const int changed = cf::clampRange(cues, 1000, 3000);
        CHECK(changed == 3);
        CHECK(cues.size() == 3);
        CHECK(cues[0].start == 1000 && cues[0].end == 1500);
        CHECK(cues[1].start == 2000 && cues[1].end == 2500);
        CHECK(cues[2].start == 2800 && cues[2].end == 3000);
        CHECK(cf::clampRange(cues, 3000, 1000) == 0); // empty range is a no-op
    }
    {
        // overlaps and gaps
        std::vector<cf::Cue> cues = {cue(0, 1000), cue(500, 1500), cue(1500, 2000)};
        auto overlaps = cf::findOverlaps(cues);
        CHECK(overlaps.size() == 1);
        CHECK(overlaps[0].first == 0 && overlaps[0].second == 1);
        std::vector<cf::Cue> touching = {cue(0, 1000), cue(1000, 2000)};
        CHECK(cf::findOverlaps(touching).empty());
        std::vector<cf::Cue> nested = {cue(0, 3000), cue(500, 1000)};
        CHECK(cf::findOverlaps(nested).size() == 1);

        auto gaps = cf::findGaps(touching);
        CHECK(gaps.empty());
        std::vector<cf::Cue> spaced = {cue(0, 1000), cue(2000, 2500)};
        auto g = cf::findGaps(spaced, 0, 3000);
        CHECK(g.size() == 2);
        CHECK(g[0].first == 1000 && g[0].second == 2000);
        CHECK(g[1].first == 2500 && g[1].second == 3000);
    }
    {
        // renumber sorts and numbers, and reports whether it changed anything
        std::vector<cf::Cue> cues = {cue(3000, 4000, "c"), cue(1000, 2000, "a"), cue(2000, 3000, "b")};
        CHECK(!cf::isSorted(cues));
        CHECK(cf::renumber(cues));
        CHECK(cf::isSorted(cues));
        CHECK(cues[0].text == "a" && cues[0].index == 1);
        CHECK(cues[2].text == "c" && cues[2].index == 3);
        CHECK(!cf::renumber(cues));
    }
    {
        std::vector<cf::Cue> cues = {cue(0, 1000, "a"), cue(500, 1500, "b")};
        CHECK(cf::textAt(cues, 700) == "a\nb");
        CHECK(cf::textAt(cues, 1500).empty());
        CHECK(cf::spanStart(cues) == 0 && cf::spanEnd(cues) == 1500);
    }

    // =====================================================================
    // ASS / SSA
    // =====================================================================
    const std::string ass =
        "[Script Info]\n"
        "Title: Test\n"
        "ScriptType: v4.00+\n"
        "PlayResX: 1280\n"
        "PlayResY: 720\n"
        "\n"
        "[V4+ Styles]\n"
        "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, "
        "BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, "
        "BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
        "Style: Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,"
        "2,1,2,10,10,10,1\n"
        "Style: Arabic,Amiri,52,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,"
        "2,1,2,20,20,20,1\n"
        "\n"
        "[Events]\n"
        "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:01.00,0:00:02.50,Default,,0,0,0,,First line\n"
        "Dialogue: 0,0:00:03.00,0:00:04.00,Arabic,,0,0,0,," + kArabic + "\\N" + kArabicLine2 + "\n"
        "Comment: 0,0:00:05.00,0:00:06.00,Default,,0,0,0,,a note\n"
        "Dialogue: 0,0:00:07.00,0:00:08.00,Default,,0,0,0,,third, with comma\n";

    {
        cf::AssFile f;
        CHECK(cf::AssFile::parse(ass, f, &err));
        CHECK(f.valid());
        CHECK(f.dialogueCount() == 3);
        CHECK(f.eventCount() == 4);
        CHECK(f.serialise() == ass); // byte identical round trip

        const std::vector<cf::Cue> cues = f.cues();
        CHECK(cues.size() == 3);
        CHECK(cues[0].start == 1000 && cues[0].end == 2500);
        CHECK(cues[0].style == "Default");
        CHECK(cues[1].text == kArabic + "\n" + kArabicLine2);
        CHECK(cf::hasRtl(cues[1].text));
        CHECK(cues[2].text == "third, with comma"); // the comma inside the text survives

        CHECK(f.styles().size() == 2);
        CHECK(f.styles()[0].name == "Default");
        CHECK(f.styles()[1].name == "Arabic");
        CHECK(f.findStyle("Arabic") == 1);
        CHECK(f.findStyle("Missing") == -1);
        CHECK(f.scriptInfo("PlayResX") == "1280");
        CHECK(f.scriptInfo("Nope").empty());
    }
    {
        // editing styles and script info keeps the rest of the file intact
        cf::AssFile f = cf::AssFile::fromText(ass);
        CHECK(f.setStyleField("Arabic", "Fontsize", "60"));
        CHECK(!f.setStyleField("Nope", "Fontsize", "60"));
        const std::string out = f.serialise();
        CHECK(out.find("Style: Arabic,Amiri,60,") != std::string::npos);
        CHECK(out.find("Style: Default,Arial,48,") != std::string::npos);
        CHECK(f.styles()[1].fields[2] == "60");
        CHECK(f.setScriptInfo("PlayResY", "1080"));
        CHECK(f.serialise().find("PlayResY: 1080") != std::string::npos);
        CHECK(!f.setScriptInfo("Missing", "1"));
    }
    {
        // shifting cues rewrites only the time fields
        cf::AssFile f = cf::AssFile::fromText(ass);
        std::vector<cf::Cue> cues = f.cues();
        cf::shift(cues, 500);
        f.setCues(cues);
        const std::string out = f.serialise();
        CHECK(out.find("Dialogue: 0,0:00:01.50,0:00:03.00,Default,,0,0,0,,First line") !=
              std::string::npos);
        CHECK(out.find("Title: Test") != std::string::npos);
        CHECK(out.find("Style: Arabic,Amiri,52,") != std::string::npos);
        CHECK(out.find("Comment: 0,0:00:05.00,0:00:06.00,Default,,0,0,0,,a note") !=
              std::string::npos);
    }
    {
        // splitting adds an event, in time order, with the cue's own style
        cf::AssFile f = cf::AssFile::fromText(ass);
        std::vector<cf::Cue> cues = f.cues();
        CHECK(cf::splitAt(cues, 3500) == 1);
        f.setCues(cues);
        CHECK(f.dialogueCount() == 4);
        CHECK(f.eventCount() == 5); // the comment is still there
        const std::vector<cf::Cue> after = f.cues();
        CHECK(after.size() == 4);
        CHECK(after[2].start == 3500 && after[2].end == 4000);
        CHECK(after[2].style == "Arabic");
        CHECK(after[3].text == "third, with comma");
        CHECK(cf::isSorted(after));
    }
    {
        // CRLF and BOM survive an ASS round trip too
        std::string crlf = "\xEF\xBB\xBF";
        for (char c : ass) {
            if (c == '\n') crlf += "\r\n";
            else crlf += c;
        }
        cf::AssFile f;
        CHECK(cf::AssFile::parse(crlf, f, &err));
        CHECK(f.hasBom());
        CHECK(f.eol() == "\r\n");
        CHECK(f.serialise() == crlf);
    }
    {
        cf::AssFile f;
        CHECK(!cf::AssFile::parse("random text\n", f, &err));
        CHECK(!err.empty());
        CHECK(cf::assTime(1500) == "0:00:01.50");
        CHECK(cf::assTime(3723456) == "1:02:03.45");
        int64_t ms = 0;
        CHECK(cf::parseAssTime("1:02:03.45", ms) && ms == 3723450);
        CHECK(cf::parseAssTime("0:00:01.5", ms) && ms == 1500);
        CHECK(!cf::parseAssTime("nope", ms));
    }
    {
        // SSA section names and the Marked field are handled the same way
        const std::string ssa =
            "[Script Info]\nScriptType: v4.00\n\n[V4 Styles]\n"
            "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, TertiaryColour, "
            "BackColour, Bold, Italic, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, "
            "MarginV, AlphaLevel, Encoding\n"
            "Style: Default,Arial,20,1,2,3,4,0,0,1,2,1,2,10,10,10,0,0\n\n"
            "[Events]\nFormat: Marked, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, "
            "Text\n"
            "Dialogue: Marked=0,0:00:01.00,0:00:02.00,Default,,0,0,0,," + kArabic + "\n";
        cf::AssFile f;
        CHECK(cf::AssFile::parse(ssa, f, &err));
        CHECK(f.isSsa());
        CHECK(f.cues().size() == 1);
        CHECK(f.cues()[0].text == kArabic);
        CHECK(f.serialise() == ssa);
    }

    // =====================================================================
    // SubtitleList: format detection, history, conversion
    // =====================================================================
    {
        cf::SubtitleList list;
        CHECK(list.loadText(ass, &err));
        CHECK(list.format() == cf::SubtitleList::Format::Ass);
        CHECK(list.size() == 3);
        CHECK(list.text() == ass); // pristine round trip through the list

        CHECK(list.shift(500));
        CHECK(list.cues()[0].start == 1500);
        CHECK(list.undo());
        CHECK(list.cues()[0].start == 1000);
        CHECK(list.text() == ass); // undo brings back the exact original bytes
        CHECK(list.redo());
        CHECK(list.cues()[0].start == 1500);

        CHECK(list.undo()); // back to the original timing
        CHECK(list.cues()[0].start == 1000);

        CHECK(list.stretch(16000));
        CHECK(cf::spanEnd(list.cues()) == 16000);
        CHECK(list.undo());
        CHECK(list.cues()[0].start == 1000);

        CHECK(list.splitAt(3500) == 1); // the second cue runs 3000..4000
        CHECK(list.size() == 4);
        CHECK(list.undo());
        CHECK(list.size() == 3);

        CHECK(list.mergeAdjacent(0) == 0); // no touching cues in this file: no command
        CHECK(list.clampRange(0, 2000) > 0);
        CHECK(list.size() == 1);
        CHECK(list.undo());
        CHECK(list.size() == 3);

        cf::Cue added = cue(9000, 9500, "new");
        CHECK(list.insertCue(0, added));
        CHECK(list.size() == 4 && list.cues()[0].text == "new");
        CHECK(list.undo() && list.size() == 3);
        CHECK(list.removeCue(0));
        CHECK(list.size() == 2);
        CHECK(list.undo() && list.size() == 3);
        CHECK(list.setCue(0, cue(1000, 2000, "edited")));
        CHECK(list.cues()[0].text == "edited");
        CHECK(list.undo() && list.cues()[0].text == "First line");
        CHECK(!list.setCue(99, added));
        CHECK(!list.insertCue(0, cue(1000, 1000, "zero")));
        CHECK(list.renumber());
        CHECK(list.undo());
    }
    {
        // an SRT document converts to ASS through the default style block
        cf::SubtitleList list;
        CHECK(list.loadText("1\n00:00:01,000 --> 00:00:02,000\n" + kArabic + "\n\n", &err));
        CHECK(list.format() == cf::SubtitleList::Format::Srt);
        CHECK(list.text().find("00:00:01,000 --> 00:00:02,000") != std::string::npos);

        const std::string asAss = list.textAs(cf::SubtitleList::Format::Ass);
        CHECK(asAss.find("[V4+ Styles]") != std::string::npos);
        CHECK(asAss.find("Style: Default,Arial,48,") != std::string::npos);
        CHECK(asAss.find("Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,," + kArabic) !=
              std::string::npos);

        cf::SubtitleList converted;
        CHECK(converted.loadText(asAss, &err));
        CHECK(converted.format() == cf::SubtitleList::Format::Ass);
        CHECK(converted.size() == 1);
        CHECK(converted.cues()[0].text == kArabic);
    }
    {
        // a list shared with a timeline can use one history
        cf::CommandStack shared;
        cf::SubtitleList a;
        cf::SubtitleList b;
        a.setHistory(&shared);
        b.setHistory(&shared);
        a.replaceAll({cue(0, 1000, "a")});
        b.replaceAll({cue(0, 1000, "b")});
        CHECK(shared.undoDepth() == 2);
        CHECK(shared.undo());
        CHECK(b.size() == 0); // the newest command is undone first
        CHECK(shared.undo());
        CHECK(a.size() == 0);
    }

    return tst::summary("subtitles");
}
