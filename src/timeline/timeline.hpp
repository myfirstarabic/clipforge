#pragma once
// ClipForge Studio - timeline model (engine 0.2)
//
// Pure C++17: no Qt, no FFmpeg. Times are integer milliseconds everywhere.
// A clip occupies [start, start+dur) on a track; `in` is the source in point,
// so the source range a clip plays is [in, in+dur).
//
// Invariant: within one track, no two clips overlap. Every mutator enforces it
// and returns false instead of creating an overlap. Files loaded from disk may
// still contain overlaps (hand-edited or from another tool); findOverlaps()
// reports them.
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "../core/undo.hpp"

namespace cf {

enum class TrackKind { Video, Audio, Subtitle };

const char* trackKindName(TrackKind k);
bool trackKindFromName(const std::string& name, TrackKind& out);

struct Track {
    int id = 0;
    TrackKind kind = TrackKind::Video;
    std::string name;
    bool locked = false;   // locked tracks are skipped by splitAt and by the UI
    bool muted = false;    // audio mute
    bool visible = true;   // hidden tracks are skipped by visibleAt()
    // Linear gain applied to every clip on this track when the timeline is
    // mixed for export. 1.0 is unchanged, 0.0 is silent.
    double gain = 1.0;
};

struct Clip {
    int id = 0;
    int track = 0;
    int64_t start = 0;  // position on the project timeline, ms
    int64_t in = 0;     // source in point, ms
    int64_t dur = 0;    // length, ms (must be > 0)
    std::string source; // media path, relative to the project file or absolute
    std::string name;   // display label, may be empty

    // Audio: linear gain (1.0 unchanged, 0.0 silent) and fades measured inwards
    // from the clip's own edges. The exporter applies them; the model only holds
    // the numbers and the rule.
    double gain = 1.0;
    int64_t fadeInMs = 0;
    int64_t fadeOutMs = 0;

    int64_t end() const { return start + dur; }
    int64_t out() const { return in + dur; }
};

// The gain a clip contributes at timeline time tMs, fades included: 0 outside the
// clip, the clip's own gain in the middle, and a linear ramp through each fade.
// The mixer multiplies this by the track's gain; nothing else scales audio.
double clipGainAt(const Clip& clip, int64_t tMs);

struct SnapOptions {
    bool enabled = true;
    int64_t threshold = 80;   // ms
    bool toPlayhead = true;
    bool toClipEdges = true;
    bool toMarks = true;
    bool toZero = true;
};

struct Overlap {
    int a = 0; // clip id
    int b = 0;
};

class Timeline {
public:
    struct State {
        std::vector<Track> tracks;
        std::vector<Clip> clips;
        std::vector<int64_t> marks;
        int64_t playhead = 0;
        int nextTrackId = 1;
        int nextClipId = 1;
    };

    Timeline();

    // ---- tracks -----------------------------------------------------------
    int addTrack(TrackKind kind, const std::string& name = std::string());
    bool removeTrack(int trackId); // removes the track's clips too
    bool renameTrack(int trackId, const std::string& name);
    bool setTrackLocked(int trackId, bool locked);
    bool setTrackMuted(int trackId, bool muted);
    bool setTrackVisible(int trackId, bool visible);
    const std::vector<Track>& tracks() const { return tracks_; }
    const Track* track(int trackId) const;
    int trackIndex(int trackId) const; // -1 when missing

    // ---- clips ------------------------------------------------------------
    const std::vector<Clip>& clips() const { return clips_; }
    const Clip* clip(int clipId) const;

    // Adds a clip. Fails (returns 0) when the track is missing, dur <= 0,
    // in < 0, start < 0, or the range is not free on that track.
    int addClip(int trackId, const std::string& source, int64_t start, int64_t in, int64_t dur,
                const std::string& name = std::string());
    // Appends at the current end of the track.
    int appendClip(int trackId, const std::string& source, int64_t dur,
                   const std::string& name = std::string());

    bool removeClip(int clipId);                 // leaves a gap
    bool rippleDelete(int clipId);               // removes and closes the gap on that track
    bool moveClip(int clipId, int64_t newStart); // same track
    bool moveClipToTrack(int clipId, int newTrackId, int64_t newStart);
    // Trim to an explicit geometry; the source in point moves with the start so
    // the visible media stays put.
    bool trim(int clipId, int64_t newStart, int64_t newIn, int64_t newDur);
    bool trimStart(int clipId, int64_t newStart); // newStart may be before or after the old one
    bool trimEnd(int clipId, int64_t newEnd);

    int splitClip(int clipId, int64_t at); // returns the new right-hand clip id, 0 on failure
    int splitAt(int64_t at);               // splits every clip crossing `at` on unlocked tracks
    int splitAtPlayhead();

    // Re-point a clip at another media file (used by relink).
    bool setClipSource(int clipId, const std::string& source);
    // Re-point every clip that uses `from` at `to`, as one undoable edit.
    int relinkSource(const std::string& from, const std::string& to);
    bool setClipName(int clipId, const std::string& name);
    // Gain is clamped to [0, 4]: four times the source is already +12 dB, and a
    // negative gain is a phase flip, not a volume.
    bool setClipGain(int clipId, double gain);
    // Fades are clamped to the clip's length and to each other, so the two ramps
    // can meet but never cross.
    bool setClipFades(int clipId, int64_t fadeInMs, int64_t fadeOutMs);
    bool setTrackGain(int trackId, double gain);

    // ---- playhead, marks, snapping ---------------------------------------
    bool setPlayhead(int64_t t);
    int64_t playhead() const { return playhead_; }
    bool addMark(int64_t t);
    bool removeMark(int64_t t);
    const std::vector<int64_t>& marks() const { return marks_; }
    std::vector<int64_t> snapPoints() const; // sorted, unique: 0, playhead, marks, clip edges
    int64_t snap(int64_t t, const SnapOptions& opts = SnapOptions()) const;

    // ---- queries ----------------------------------------------------------
    int64_t duration() const;                        // max clip end, 0 when empty
    int64_t endOfTrack(int trackId) const;
    const Clip* clipAt(int trackId, int64_t t) const;
    std::vector<const Clip*> visibleAt(int64_t t) const; // visible tracks only, track order
    std::vector<const Clip*> clipsOnTrack(int trackId) const; // sorted by start
    bool isFree(int trackId, int64_t start, int64_t dur, int ignoreClipId = 0) const;
    std::vector<Overlap> findOverlaps() const;
    std::vector<std::pair<int64_t, int64_t>> gaps(int trackId) const; // between clips

    // ---- history ----------------------------------------------------------
    CommandStack& history() { return *hist_; }
    const CommandStack& history() const { return *hist_; }
    void setHistory(CommandStack* stack); // null restores the private stack
    bool undo();
    bool redo();
    void clearHistory();

    // ---- state ------------------------------------------------------------
    State state() const;
    void restore(const State& s); // no history entry
    void reset();                 // empty timeline with one video track, no history

private:
    bool apply(const std::string& label, const std::function<bool()>& body);
    bool splitNoHistory(int clipId, int64_t at, int* newId);
    int freeTrackId();
    int freeClipId();

    std::vector<Track> tracks_;
    std::vector<Clip> clips_;
    std::vector<int64_t> marks_;
    int64_t playhead_ = 0;
    int nextTrackId_ = 1;
    int nextClipId_ = 1;
    CommandStack privateHistory_;
    CommandStack* hist_ = &privateHistory_;
};

} // namespace cf
