// Undo/redo: one shared history for timeline and subtitles, deep undo and redo,
// redo invalidation, labels and the history limit.
#include <functional>
#include <string>
#include <vector>

#include "timeline/timeline.hpp"
#include "harness.hpp"
#include "project/cfs.hpp"
#include "subtitles/subtitles.hpp"

namespace {

const std::string kSrt =
    "1\n00:00:01,000 --> 00:00:02,000\nfirst\n\n2\n00:00:03,000 --> 00:00:04,000\nsecond\n\n";

} // namespace

int main() {
    // ---------------------------------------------------------------------
    // one history, two documents: edits unwind in the order they happened
    // ---------------------------------------------------------------------
    {
        cf::Project p;
        cf::CommandStack& h = p.history();
        const int v = p.timeline.tracks()[0].id;

        p.timeline.addClip(v, "a.mp4", 0, 0, 1000);
        CHECK(h.undoDepth() == 1);
        CHECK(h.undoLabel() == "add clip");

        p.subtitles.replaceAll({{1, 0, 900, "hello", "", "", ""}});
        CHECK(h.undoDepth() == 2);
        CHECK(h.undoLabel() == "replace subtitles");

        p.timeline.addTrack(cf::TrackKind::Audio);
        CHECK(h.undoDepth() == 3);
        CHECK(h.undoLabel() == "add track");

        CHECK(p.undo()); // the track goes first
        CHECK(p.timeline.tracks().size() == 1);
        CHECK(p.subtitles.size() == 1);

        CHECK(p.undo()); // then the subtitles
        CHECK(p.subtitles.size() == 0);
        CHECK(p.timeline.clips().size() == 1);

        CHECK(p.undo()); // then the clip
        CHECK(p.timeline.clips().empty());
        CHECK(!p.undo());

        CHECK(p.redo());
        CHECK(p.redo());
        CHECK(p.redo());
        CHECK(p.timeline.tracks().size() == 2);
        CHECK(p.subtitles.size() == 1);
        CHECK(!p.redo());
    }

    // ---------------------------------------------------------------------
    // a new edit clears the redo stack
    // ---------------------------------------------------------------------
    {
        cf::Timeline t;
        const int v = t.tracks()[0].id;
        t.addClip(v, "a", 0, 0, 1000);
        t.addClip(v, "b", 2000, 0, 1000);
        CHECK(t.history().canUndo());
        CHECK(!t.history().canRedo());
        CHECK(t.undo());
        CHECK(t.history().canRedo());
        CHECK(t.addClip(v, "c", 5000, 0, 500) != 0);
        CHECK(!t.history().canRedo());
        CHECK(t.history().redoDepth() == 0);
    }

    // ---------------------------------------------------------------------
    // deep undo: 30 edits, all the way back, all the way forward
    // ---------------------------------------------------------------------
    {
        cf::Timeline t;
        const int v = t.tracks()[0].id;
        const cf::Timeline::State original = t.state();
        for (int i = 0; i < 30; ++i) {
            CHECK(t.addClip(v, "c", int64_t(i) * 1000, 0, 400) != 0);
            CHECK(t.setPlayhead(int64_t(i) * 1000 + 100));
        }
        const cf::Timeline::State final = t.state();
        CHECK(t.history().undoDepth() == 60);
        for (int i = 0; i < 60; ++i) CHECK(t.undo());
        CHECK(!t.undo());
        CHECK(t.clips().empty());
        CHECK(t.playhead() == 0);
        CHECK(t.state().nextClipId == original.nextClipId);
        for (int i = 0; i < 60; ++i) CHECK(t.redo());
        CHECK(!t.redo());
        CHECK(t.clips().size() == 30);
        CHECK(t.playhead() == final.playhead);
    }

    // ---------------------------------------------------------------------
    // every subtitle operation is undoable, and undo restores the exact bytes
    // ---------------------------------------------------------------------
    {
        struct Op {
            const char* label;
            std::function<bool(cf::SubtitleList&)> run;
        };
        const std::vector<Op> ops = {
            {"shift", [](cf::SubtitleList& s) { return s.shift(250); }},
            {"stretch", [](cf::SubtitleList& s) { return s.stretch(8000); }},
            {"split", [](cf::SubtitleList& s) { return s.splitAt(1500) > 0; }},
            {"merge", [](cf::SubtitleList& s) { return s.mergeAdjacent(2000) > 0; }},
            {"clamp", [](cf::SubtitleList& s) { return s.clampRange(0, 3500) > 0; }},
            {"insert", [](cf::SubtitleList& s) {
                 return s.insertCue(0, cf::Cue{0, 500, 900, "x", "", "", ""});
             }},
            {"remove", [](cf::SubtitleList& s) { return s.removeCue(0); }},
            {"edit", [](cf::SubtitleList& s) {
                 return s.setCue(0, cf::Cue{0, 1000, 2000, "edited", "", "", ""});
             }},
        };
        for (const auto& op : ops) {
            cf::SubtitleList s;
            std::string err;
            CHECK(s.loadText(kSrt, &err));
            const std::string stateBefore = s.text();
            CHECK_MSG(op.run(s), op.label);
            const std::string stateAfter = s.text();
            CHECK_MSG(stateAfter != stateBefore, std::string(op.label) + ": changed the text");
            CHECK_MSG(s.undo(), std::string(op.label) + ": undo");
            CHECK_MSG(s.text() == stateBefore, std::string(op.label) + ": bytes restored");
            CHECK_MSG(s.redo(), std::string(op.label) + ": redo");
            CHECK_MSG(s.text() == stateAfter, std::string(op.label) + ": bytes replayed");
        }

        // renumber, on a list that is genuinely out of order
        cf::SubtitleList s;
        s.replaceAll({{0, 3000, 4000, "c", "", "", ""}, {0, 1000, 2000, "a", "", "", ""}});
        const std::string before = s.text();
        CHECK(s.renumber());
        CHECK(s.cues()[0].text == "a");
        CHECK(s.undo());
        CHECK(s.cues()[0].text == "c");
        CHECK(s.text() == before);
    }

    // ---------------------------------------------------------------------
    // history limit: the oldest entries fall off, the newest survive
    // ---------------------------------------------------------------------
    {
        cf::Timeline t;
        t.history().setLimit(5);
        const int v = t.tracks()[0].id;
        for (int i = 0; i < 12; ++i) t.addClip(v, "c", int64_t(i) * 1000, 0, 400);
        CHECK(t.history().undoDepth() == 5);
        int undone = 0;
        while (t.undo()) ++undone;
        CHECK(undone == 5);
        CHECK(t.clips().size() == 7); // 12 clips added, 5 undone
    }

    // ---------------------------------------------------------------------
    // undo after loading a project starts from a clean history
    // ---------------------------------------------------------------------
    {
        cf::Project p;
        const int v = p.timeline.tracks()[0].id;
        p.timeline.addClip(v, "a.mp4", 0, 0, 1000);
        p.subtitles.replaceAll({{1, 0, 500, "x", "", "", ""}});
        const std::string text = p.serialise("/tmp");
        cf::Project q;
        CHECK(q.loadText(text, "/tmp"));
        CHECK(!q.undo());
        CHECK(q.history().undoDepth() == 0);
    }

    return tst::summary("undo");
}
