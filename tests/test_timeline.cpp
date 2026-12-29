// Timeline model: tracks, clip edits, snapping, overlap detection, queries and
// undo/redo of every mutation.
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

#include "timeline/export_plan.hpp"
#include "timeline/timeline.hpp"
#include "harness.hpp"

namespace {

bool sameState(const cf::Timeline::State& a, const cf::Timeline::State& b) {
    if (a.playhead != b.playhead) return false;
    if (a.marks != b.marks) return false;
    if (a.nextClipId != b.nextClipId || a.nextTrackId != b.nextTrackId) return false;
    if (a.tracks.size() != b.tracks.size()) return false;
    for (std::size_t i = 0; i < a.tracks.size(); ++i) {
        if (a.tracks[i].id != b.tracks[i].id) return false;
        if (a.tracks[i].kind != b.tracks[i].kind) return false;
        if (a.tracks[i].name != b.tracks[i].name) return false;
        if (a.tracks[i].locked != b.tracks[i].locked) return false;
        if (a.tracks[i].visible != b.tracks[i].visible) return false;
        if (a.tracks[i].gain != b.tracks[i].gain) return false;
    }
    if (a.clips.size() != b.clips.size()) return false;
    for (std::size_t i = 0; i < a.clips.size(); ++i) {
        const cf::Clip& x = a.clips[i];
        const cf::Clip& y = b.clips[i];
        if (x.id != y.id || x.track != y.track || x.start != y.start || x.in != y.in ||
            x.dur != y.dur || x.source != y.source || x.name != y.name)
            return false;
        if (x.gain != y.gain || x.fadeInMs != y.fadeInMs || x.fadeOutMs != y.fadeOutMs)
            return false;
    }
    return true;
}

const cf::Clip* byId(const cf::Timeline& t, int id) { return t.clip(id); }

} // namespace

int main() {
    // ---------------------------------------------------------------------
    // tracks
    // ---------------------------------------------------------------------
    cf::Timeline t;
    CHECK(t.tracks().size() == 1);
    const int v1 = t.tracks()[0].id;
    CHECK(t.tracks()[0].kind == cf::TrackKind::Video);
    CHECK(t.tracks()[0].name == "V1");

    const int a1 = t.addTrack(cf::TrackKind::Audio);
    const int s1 = t.addTrack(cf::TrackKind::Subtitle);
    CHECK(a1 > 0 && s1 > 0 && a1 != v1 && s1 != a1);
    CHECK(t.track(a1) != nullptr && t.track(a1)->kind == cf::TrackKind::Audio);
    CHECK(t.track(a1)->name == "A1");
    CHECK(t.track(s1)->name == "S1");
    CHECK(t.trackIndex(a1) == 1);
    CHECK(t.trackIndex(999) == -1);

    // ---------------------------------------------------------------------
    // adding clips, overlap rejection, append
    // ---------------------------------------------------------------------
    CHECK(t.addClip(999, "x.mp4", 0, 0, 1000) == 0);      // unknown track
    CHECK(t.addClip(v1, "x.mp4", 0, 0, 0) == 0);          // zero length
    CHECK(t.addClip(v1, "x.mp4", -10, 0, 1000) == 0);     // negative start
    CHECK(t.addClip(v1, "x.mp4", 0, -10, 1000) == 0);     // negative in point

    const int c1 = t.addClip(v1, "a.mp4", 0, 0, 1000);
    CHECK(c1 != 0);
    CHECK(t.addClip(v1, "b.mp4", 500, 0, 1000) == 0);     // would overlap
    const int c2 = t.addClip(v1, "b.mp4", 2000, 0, 500);
    CHECK(c2 != 0);
    const int c3 = t.appendClip(v1, "c.mp4", 1000);
    CHECK(c3 != 0);
    CHECK(byId(t, c3)->start == 2500);                    // appended after the last clip
    CHECK(t.duration() == 3500);
    CHECK(t.endOfTrack(v1) == 3500);
    CHECK(t.endOfTrack(a1) == 0);

    CHECK(byId(t, c1)->end() == 1000 && byId(t, c1)->out() == 1000);

    // isFree
    CHECK(!t.isFree(v1, 900, 200));
    CHECK(t.isFree(v1, 1000, 1000));
    CHECK(t.isFree(v1, 0, 1000, c1)); // ignoring the clip itself
    CHECK(!t.isFree(v1, 0, 0));

    // clipAt: half-open range
    CHECK(t.clipAt(v1, 0) == byId(t, c1));
    CHECK(t.clipAt(v1, 999) == byId(t, c1));
    CHECK(t.clipAt(v1, 1000) == nullptr);
    CHECK(t.clipAt(a1, 0) == nullptr);

    // ---------------------------------------------------------------------
    // gaps between clips
    // ---------------------------------------------------------------------
    {
        auto gaps = t.gaps(v1);
        CHECK(gaps.size() == 1);
        CHECK(gaps[0].first == 1000 && gaps[0].second == 2000);
    }

    // ---------------------------------------------------------------------
    // move / trim / split / ripple delete
    // ---------------------------------------------------------------------
    CHECK(!t.moveClip(c1, -1));       // negative
    CHECK(!t.moveClip(c1, 1500));     // would overlap c2 at 2000
    CHECK(t.moveClip(c1, 1000));      // exactly touching c2 at 2000 is fine
    CHECK(byId(t, c1)->start == 1000);
    CHECK(t.moveClip(c1, 0));

    CHECK(!t.trimStart(c1, 1200));    // in point would go negative (in = 0)
    CHECK(t.trimEnd(c1, 800));
    CHECK(byId(t, c1)->dur == 800);
    CHECK(!t.trimEnd(c1, 0));         // zero length
    CHECK(t.trimEnd(c1, 1000));

    // trimStart moves the source in point with the timeline position
    const int tr = t.addClip(a1, "voice.wav", 0, 5000, 2000);
    CHECK(tr != 0);
    CHECK(t.trimStart(tr, 500));
    CHECK(byId(t, tr)->start == 500);
    CHECK(byId(t, tr)->in == 5500);
    CHECK(byId(t, tr)->dur == 1500);
    CHECK(t.trimStart(tr, 0));
    CHECK(byId(t, tr)->in == 5000 && byId(t, tr)->dur == 2000);

    // explicit trim
    CHECK(t.trim(tr, 0, 5000, 1200));
    CHECK(byId(t, tr)->dur == 1200);

    // split
    const int sp = t.splitClip(c1, 400);
    CHECK(sp != 0);
    CHECK(byId(t, c1)->dur == 400 && byId(t, c1)->in == 0);
    CHECK(byId(t, sp)->start == 400 && byId(t, sp)->in == 400 && byId(t, sp)->dur == 600);
    CHECK(t.splitClip(c1, 400) == 0); // exactly on the boundary: no split
    CHECK(t.splitClip(c1, 0) == 0);

    // move across tracks
    CHECK(t.moveClipToTrack(sp, a1, 5000));
    CHECK(byId(t, sp)->track == a1);
    CHECK(t.moveClipToTrack(sp, 999, 0) == false);
    CHECK(t.moveClipToTrack(sp, v1, 5000));

    // ripple delete closes the gap on that track only
    {
        cf::Timeline r;
        const int track = r.tracks()[0].id;
        const int x = r.appendClip(track, "x", 1000);
        const int y = r.appendClip(track, "y", 1000);
        const int z = r.appendClip(track, "z", 1000);
        const int other = r.addTrack(cf::TrackKind::Audio);
        const int o = r.addClip(other, "o", 5000, 0, 1000);
        CHECK(x && y && z && o);
        CHECK(r.rippleDelete(y));
        CHECK(byId(r, z)->start == 1000);   // pulled left by y's length
        CHECK(byId(r, x)->start == 0);      // earlier clip untouched
        CHECK(byId(r, o)->start == 5000);   // other track untouched
        CHECK(r.duration() == 5000 + 1000);
        CHECK(!r.rippleDelete(4242));
    }

    // ---------------------------------------------------------------------
    // split at playhead, locked tracks
    // ---------------------------------------------------------------------
    {
        cf::Timeline p;
        const int v = p.tracks()[0].id;
        const int au = p.addTrack(cf::TrackKind::Audio);
        const int cv = p.addClip(v, "v", 0, 0, 2000);
        const int ca = p.addClip(au, "a", 0, 0, 2000);
        CHECK(cv && ca);
        CHECK(p.setPlayhead(700));
        CHECK(p.playhead() == 700);
        CHECK(p.splitAtPlayhead() == 2);
        CHECK(p.clips().size() == 4);
        for (const auto& c : p.clips()) CHECK(c.start == 0 || c.start == 700);

        cf::Timeline q;
        const int qv = q.tracks()[0].id;
        q.addClip(qv, "v", 0, 0, 2000);
        CHECK(q.setTrackLocked(qv, true));
        CHECK(q.splitAt(700) == 0);         // locked tracks are not cut
        CHECK(q.setTrackLocked(qv, false));
        CHECK(q.splitAt(700) == 1);
        CHECK(q.splitAt(700) == 0);         // nothing crosses the playhead any more
    }

    // ---------------------------------------------------------------------
    // snapping
    // ---------------------------------------------------------------------
    {
        cf::Timeline s;
        const int v = s.tracks()[0].id;
        s.addClip(v, "a", 0, 0, 1000);
        s.addClip(v, "b", 2000, 0, 500);
        s.setPlayhead(1500);
        s.addMark(3000);
        const std::vector<int64_t> pts = s.snapPoints();
        CHECK(pts.size() == 6); // 0, 1000, 1500, 2000, 2500, 3000
        CHECK(pts.front() == 0 && pts.back() == 3000);

        cf::SnapOptions o; // threshold 80
        CHECK(s.snap(1010, o) == 1000);   // clip edge
        CHECK(s.snap(1560, o) == 1500);   // playhead
        CHECK(s.snap(2960, o) == 3000);   // mark
        CHECK(s.snap(2400, o) == 2400);   // too far from 2500
        CHECK(s.snap(100, o) == 100);     // 100 ms away from 0, outside the threshold

        cf::SnapOptions wide = o;
        wide.threshold = 600;
        CHECK(s.snap(500, wide) == 0); // tie between 0 and 1000 resolves to the lower

        cf::SnapOptions edgesOnly;
        edgesOnly.toPlayhead = false;
        edgesOnly.toMarks = false;
        edgesOnly.toZero = false;
        CHECK(s.snap(1010, edgesOnly) == 1000);
        edgesOnly.toClipEdges = false;
        CHECK(s.snap(1010, edgesOnly) == 1010); // nothing left to snap to

        cf::SnapOptions noPlayhead;
        noPlayhead.toPlayhead = false;
        CHECK(s.snap(1560, noPlayhead) == 1560);

        cf::SnapOptions off;
        off.enabled = false;
        CHECK(s.snap(1010, off) == 1010);
    }

    // ---------------------------------------------------------------------
    // overlap detection on a hand-built state (as a loaded file could be)
    // ---------------------------------------------------------------------
    {
        cf::Timeline o;
        const int v = o.tracks()[0].id;
        cf::Timeline::State st = o.state();
        cf::Clip a;
        a.id = 10;
        a.track = v;
        a.start = 0;
        a.dur = 1000;
        a.source = "a";
        cf::Clip b = a;
        b.id = 11;
        b.start = 500;
        b.dur = 1000;
        cf::Clip c = a;
        c.id = 12;
        c.start = 3000;
        c.dur = 100;
        st.clips = {a, b, c};
        o.restore(st);
        const auto overlaps = o.findOverlaps();
        CHECK(overlaps.size() == 1);
        CHECK(overlaps[0].a == 10 && overlaps[0].b == 11);
        CHECK(o.duration() == 3100);
    }

    // ---------------------------------------------------------------------
    // visibleAt: what a frame at time t shows
    // ---------------------------------------------------------------------
    {
        cf::Timeline v;
        const int vt = v.tracks()[0].id;
        const int at = v.addTrack(cf::TrackKind::Audio);
        const int hidden = v.addTrack(cf::TrackKind::Video);
        CHECK(hidden > 0);
        const int top = v.addClip(vt, "top.mp4", 0, 0, 1000);
        const int snd = v.addClip(at, "snd.wav", 500, 0, 1000);
        const int h = v.addClip(hidden, "h.mp4", 0, 0, 5000);
        CHECK(top && snd && h);

        auto vis = v.visibleAt(600);
        CHECK(vis.size() == 3); // all three tracks are visible until one is hidden
        CHECK(vis[0]->id == top);
        CHECK(vis[1]->id == snd);
        CHECK(vis[2]->id == h);

        CHECK(v.setTrackVisible(hidden, false));
        CHECK(v.visibleAt(100).size() == 1);   // hidden track is not visible
        CHECK(v.visibleAt(100)[0]->id == top);

        CHECK(v.visibleAt(1000).size() == 1);  // top ends at 1000: exclusive
        CHECK(v.visibleAt(1000)[0]->id == snd);
        CHECK(v.visibleAt(2000).empty());
        CHECK(v.visibleAt(0).size() == 1);
    }

    // ---------------------------------------------------------------------
    // undo / redo of every timeline mutation
    // ---------------------------------------------------------------------
    {
        cf::Timeline u;
        const int v = u.tracks()[0].id;
        const int clipA = u.addClip(v, "a", 0, 0, 1000);
        const int clipB = u.addClip(v, "b", 2000, 0, 1000);
        const int extra = u.addTrack(cf::TrackKind::Audio);
        u.clearHistory();

        auto roundTrip = [&](const char* label, const std::function<bool()>& op) {
            const cf::Timeline::State before = u.state();
            const bool ok = op();
            const cf::Timeline::State after = u.state();
            CHECK_MSG(ok, label);
            CHECK_MSG(u.undo(), std::string(label) + ": undo returns true");
            CHECK_MSG(sameState(u.state(), before), std::string(label) + ": undo restores");
            CHECK_MSG(u.redo(), std::string(label) + ": redo returns true");
            CHECK_MSG(sameState(u.state(), after), std::string(label) + ": redo restores");
        };

        roundTrip("add clip", [&] { return u.addClip(v, "c", 5000, 0, 500) != 0; });
        roundTrip("add track", [&] { return u.addTrack(cf::TrackKind::Subtitle) != 0; });
        roundTrip("move clip", [&] { return u.moveClip(clipA, 500); });
        roundTrip("trim end", [&] { return u.trimEnd(clipA, 1200); });
        roundTrip("trim start", [&] { return u.trimStart(clipA, 600); });
        roundTrip("trim", [&] { return u.trim(clipA, 600, 100, 500); });
        roundTrip("split clip", [&] { return u.splitClip(clipA, 800) != 0; });
        roundTrip("split at", [&] { return u.splitAt(1000) > 0; });
        roundTrip("playhead", [&] { return u.setPlayhead(1234); });
        roundTrip("mark", [&] { return u.addMark(2222); });
        roundTrip("unmark", [&] { return u.removeMark(2222); });
        roundTrip("relink", [&] { return u.setClipSource(clipA, "elsewhere.mp4"); });
        roundTrip("rename clip", [&] { return u.setClipName(clipA, "intro"); });
        roundTrip("move to track", [&] { return u.moveClipToTrack(clipA, v, 4000); });
        roundTrip("lock track", [&] { return u.setTrackLocked(v, true); });
        roundTrip("mute track", [&] { return u.setTrackMuted(extra, true); });
        roundTrip("rename track", [&] { return u.renameTrack(extra, "Voice"); });
        roundTrip("remove track", [&] { return u.removeTrack(extra); });

        // destructive edits, on their own timeline
        {
            cf::Timeline d;
            const int dv = d.tracks()[0].id;
            const int x = d.addClip(dv, "x", 0, 0, 1000);
            const int y = d.addClip(dv, "y", 2000, 0, 1000);
            d.clearHistory();

            auto destructive = [&](const char* label, const std::function<bool()>& op) {
                const cf::Timeline::State before = d.state();
                const bool ok = op();
                const cf::Timeline::State after = d.state();
                CHECK_MSG(ok, label);
                CHECK_MSG(d.undo(), std::string(label) + ": undo returns true");
                CHECK_MSG(sameState(d.state(), before), std::string(label) + ": undo restores");
                CHECK_MSG(d.redo(), std::string(label) + ": redo returns true");
                CHECK_MSG(sameState(d.state(), after), std::string(label) + ": redo restores");
            };
            destructive("ripple delete", [&] { return d.rippleDelete(y); });
            destructive("remove clip", [&] { return d.removeClip(x); });
        }

        // a failed edit must not create a history entry
        const std::size_t depth = u.history().undoDepth();
        CHECK(!u.moveClip(clipA, -5));
        CHECK(u.history().undoDepth() == depth);

        // the last track cannot be removed
        cf::Timeline single;
        CHECK(!single.removeTrack(single.tracks()[0].id));
    }

    // history is bounded
    {
        cf::Timeline b;
        b.history().setLimit(3);
        const int v = b.tracks()[0].id;
        for (int i = 0; i < 10; ++i) b.addClip(v, "x", int64_t(i) * 1000, 0, 500);
        CHECK(b.history().undoDepth() == 3);
        CHECK(b.history().undoLabel() == "add clip");
    }


    // ---- audio: gain, fades and the envelope the mixer reads -----------------
    {
        cf::Timeline t;
        const int v = t.tracks()[0].id;
        const int clipId = t.addClip(v, "a.wav", 1000, 0, 2000);
        CHECK(clipId != 0);
        const cf::Clip* c = byId(t, clipId);
        CHECK(c && c->gain == 1.0);
        CHECK(c && c->fadeInMs == 0 && c->fadeOutMs == 0);

        // Unity, outside the clip and at the edges.
        CHECK(cf::clipGainAt(*c, 999) == 0.0);
        CHECK(cf::clipGainAt(*c, 1000) == 1.0);
        CHECK(cf::clipGainAt(*c, 2000) == 1.0);
        CHECK(cf::clipGainAt(*c, 2999) == 1.0);
        CHECK(cf::clipGainAt(*c, 3000) == 0.0);  // end is exclusive

        // Gain is clamped to [0, 4] and undo puts the old value back.
        CHECK(t.setClipGain(clipId, 0.5));
        CHECK(byId(t, clipId)->gain == 0.5);
        CHECK(!t.setClipGain(clipId, 0.5));  // nothing changed, nothing recorded
        CHECK(t.setClipGain(clipId, -2.0));
        CHECK(byId(t, clipId)->gain == 0.0);
        CHECK(t.setClipGain(clipId, 10.0));
        CHECK(byId(t, clipId)->gain == 4.0);
        CHECK(t.history().undo());
        CHECK(byId(t, clipId)->gain == 0.0);
        t.setClipGain(clipId, 1.0);

        // Fades ramp linearly and are clamped so the two never cross.
        CHECK(t.setClipFades(clipId, 500, 1000));
        c = byId(t, clipId);
        CHECK(c->fadeInMs == 500 && c->fadeOutMs == 1000);
        CHECK(cf::clipGainAt(*c, 1000) == 0.0);            // start of the fade in
        CHECK(cf::clipGainAt(*c, 1250) == 0.5);            // half way in
        CHECK(cf::clipGainAt(*c, 1500) == 1.0);            // past the fade in
        CHECK(cf::clipGainAt(*c, 2500) == 0.5);            // half way out
        CHECK(cf::clipGainAt(*c, 2999) > 0.0);
        CHECK(t.setClipFades(clipId, 1500, 1500));         // 3000 ms of fades in 2000
        c = byId(t, clipId);
        CHECK(c->fadeInMs + c->fadeOutMs == c->dur);
        CHECK(t.setClipFades(clipId, -5, -5));
        CHECK(byId(t, clipId)->fadeInMs == 0 && byId(t, clipId)->fadeOutMs == 0);

        // Track gain is a second multiplier, clamped the same way.
        CHECK(t.setTrackGain(v, 0.25));
        CHECK(t.tracks()[0].gain == 0.25);
        CHECK(t.setTrackGain(v, -1.0));
        CHECK(t.tracks()[0].gain == 0.0);
        CHECK(t.history().undo());
        CHECK(t.tracks()[0].gain == 0.25);
        CHECK(!t.setTrackGain(999, 1.0));
    }


    // ---- the export plan: range, layers, tracks and fades -------------------
    {
        cf::Timeline t;
        const int v1 = t.tracks()[0].id;
        const int v2 = t.addTrack(cf::TrackKind::Video, "V2");
        const int a1 = t.addTrack(cf::TrackKind::Audio, "A1");
        const int a2 = t.addTrack(cf::TrackKind::Audio, "A2");
        const int hidden = t.addTrack(cf::TrackKind::Video, "V3");
        t.setTrackVisible(hidden, false);
        t.setTrackMuted(a2, true);

        const int c1 = t.addClip(v1, "one.mp4", 0, 0, 2000);
        const int c2 = t.addClip(v1, "two.mp4", 2000, 500, 2000);
        const int c3 = t.addClip(v2, "over.mp4", 1000, 0, 1500);
        t.addClip(a1, "music.wav", 0, 0, 4000);
        t.addClip(a2, "muted.wav", 0, 0, 4000);
        t.addClip(hidden, "hidden.mp4", 0, 0, 4000);
        CHECK(c1 && c2 && c3);
        t.setClipGain(c3, 0.5);
        t.setClipFades(c3, 100, 200);
        t.setTrackGain(a1, 0.25);

        // The whole timeline: two video layers, one audible track, the hidden and
        // the muted tracks left out.
        cf::ExportOptions all;
        cf::ExportPlan plan = cf::planTimelineExport(t, all);
        CHECK(plan.ok());
        CHECK(plan.durationMs == 4000);
        CHECK(plan.startMs == 0);
        CHECK(plan.fps == 25);
        int videoClips = 0, audioClips = 0, topLayer = 0;
        for (const cf::PlannedClip& c : plan.clips) {
            if (c.video) {
                ++videoClips;
                topLayer = std::max(topLayer, c.layer);
            } else {
                ++audioClips;
            }
            CHECK(c.source != "hidden.mp4");
            CHECK(c.source != "muted.wav");
        }
        CHECK(videoClips == 3);
        CHECK(audioClips == 1);
        CHECK(topLayer == 1);

        // The overlay keeps its own gain, fades and place in the stack.
        for (const cf::PlannedClip& c : plan.clips) {
            if (c.source != "over.mp4") continue;
            CHECK(c.layer == 1);
            CHECK(c.timelineStartMs == 1000);
            CHECK(c.durationMs == 1500);
            CHECK(c.gain == 0.5);
            CHECK(c.fadeInMs == 100 && c.fadeOutMs == 200);
        }
        for (const cf::PlannedClip& c : plan.clips) {
            if (c.source != "music.wav") continue;
            CHECK(c.trackGain == 0.25);
            CHECK(!c.video);
        }

        // A range cuts clips at both ends and rebases them; the source in point
        // moves with the cut and the clip's own offset is kept for its fades.
        cf::ExportOptions range;
        range.useRange = true;
        range.startMs = 1000;
        range.endMs = 3000;
        cf::ExportPlan cut = cf::planTimelineExport(t, range);
        CHECK(cut.ok());
        CHECK(cut.startMs == 1000);
        CHECK(cut.durationMs == 2000);
        for (const cf::PlannedClip& c : cut.clips) {
            if (c.source == "one.mp4") {
                CHECK(c.timelineStartMs == 0);
                CHECK(c.durationMs == 1000);   // 1000..2000 of the timeline
                CHECK(c.sourceInMs == 1000);   // the clip started at 0 in its file
                CHECK(c.offsetMs == 1000);
            }
            if (c.source == "two.mp4") {
                CHECK(c.timelineStartMs == 1000);
                CHECK(c.durationMs == 1000);   // 2000..3000 of the timeline
                CHECK(c.sourceInMs == 500);    // its in point, unchanged by the cut
                CHECK(c.offsetMs == 0);
            }
            if (c.source == "over.mp4") {
                CHECK(c.timelineStartMs == 0);
                CHECK(c.durationMs == 1500);   // the clip runs to 2500, inside the range
                CHECK(c.offsetMs == 0);
                CHECK(c.fadeInMs == 100 && c.fadeOutMs == 200);
            }
            if (c.source == "music.wav") {
                CHECK(c.timelineStartMs == 0);
                CHECK(c.durationMs == 2000);
                CHECK(c.sourceInMs == 1000);
            }
        }

        // Ranges that cannot produce a file say so instead of exporting nothing.
        cf::ExportOptions empty = range;
        empty.startMs = 3000;
        empty.endMs = 3000;
        CHECK(!cf::planTimelineExport(t, empty).ok());
        cf::ExportOptions beyond = range;
        beyond.startMs = 9000;
        beyond.endMs = 12000;
        CHECK(!cf::planTimelineExport(t, beyond).ok());

        cf::Timeline blank;
        CHECK(!cf::planTimelineExport(blank, cf::ExportOptions{}).ok());

        // A frame rate and size in the options reach the plan; 0 means "let the
        // exporter ask the file".
        cf::ExportOptions sized;
        sized.width = 1280;
        sized.height = 720;
        sized.fps = 30;
        sized.videoBitrateKbps = 6000;
        const cf::ExportPlan hd = cf::planTimelineExport(t, sized);
        CHECK(hd.width == 1280 && hd.height == 720);
        CHECK(hd.fps == 30);
        CHECK(hd.videoBitrateKbps == 6000);
        const cf::ExportPlan autoSized = cf::planTimelineExport(t, cf::ExportOptions{});
        CHECK(autoSized.width == 0 && autoSized.height == 0);
    }

    return tst::summary("timeline");
}
