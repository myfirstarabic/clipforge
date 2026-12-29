#pragma once
// ClipForge Studio - subtitle cue model and cue-list operations (engine 0.2)
//
// A cue is a half-open time range [start, end) in milliseconds plus its text.
// Text may contain '\n' for hard line breaks; it is stored as raw UTF-8, so
// Arabic, Hebrew and any other script pass through untouched. Nothing here
// reorders or reverses text: RTL is a rendering concern, and hasRtl() exists so
// the UI can pick a right-aligned style.
//
// rawStart / rawEnd hold the time strings as they were read from the file. The
// writers use them only when they still parse to the cue's current value, which
// is what makes a parse -> serialise round trip byte identical for valid files
// (including files that use dots instead of commas, or one-digit hours).
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cf {

struct Cue {
    int index = 0;      // 1-based number as read from the source (0 when it had none)
    int64_t start = 0;  // ms
    int64_t end = 0;    // ms, exclusive
    std::string text;   // UTF-8, may contain '\n'
    std::string style;  // ASS style name; empty for SRT
    std::string rawStart;
    std::string rawEnd;

    int64_t dur() const { return end - start; }
};

inline bool operator==(const Cue& a, const Cue& b) {
    return a.index == b.index && a.start == b.start && a.end == b.end && a.text == b.text &&
           a.style == b.style;
}

inline bool operator!=(const Cue& a, const Cue& b) { return !(a == b); }

// --- UTF-8 helpers ---------------------------------------------------------
std::size_t utf8Count(const std::string& s);      // number of code points
bool hasRtl(const std::string& utf8);             // any strong RTL code point
std::string trimAscii(const std::string& s);

// --- cue-list queries ------------------------------------------------------
int64_t spanEnd(const std::vector<Cue>& cues);    // max end, 0 when empty
int64_t spanStart(const std::vector<Cue>& cues);  // min start, 0 when empty
std::vector<std::pair<std::size_t, std::size_t>> findOverlaps(const std::vector<Cue>& cues);
std::vector<std::pair<int64_t, int64_t>> findGaps(const std::vector<Cue>& cues,
                                                  int64_t from = -1, int64_t to = -1);
std::string textAt(const std::vector<Cue>& cues, int64_t t);
bool isSorted(const std::vector<Cue>& cues);

// --- cue-list operations (all in place, all deterministic) ------------------
// Adds delta to every cue. The shift is clamped so no cue starts before 0;
// durations are preserved.
void shift(std::vector<Cue>& cues, int64_t delta);

// Scales the whole list so the last cue ends exactly at newDuration. Cue
// lengths scale with it; every cue keeps at least 1 ms.
void stretch(std::vector<Cue>& cues, int64_t newDuration);

// Splits every cue that strictly contains `at`. Text is divided at the nearest
// line break, else the nearest space, in proportion to the split point; a cue
// with no break and no space keeps its text on the left and leaves the right
// part empty. Returns how many cues were split.
int splitAt(std::vector<Cue>& cues, int64_t at);

// Merges cues separated by at most maxGapMs (0 merges touching cues only).
// Text is joined with '\n'. Returns how many merges happened.
int mergeAdjacent(std::vector<Cue>& cues, int64_t maxGapMs);

// Keeps only the part of every cue inside [from, to]; cues fully outside are
// dropped. Returns how many cues were changed or dropped.
int clampRange(std::vector<Cue>& cues, int64_t from, int64_t to);

// Stable sort by start, then renumber indices 1..n. Returns true if the order
// or the numbering changed.
bool renumber(std::vector<Cue>& cues);

// Splits one text in two at `ratio` (0..1) of its visible characters, keeping
// override tags such as {\an8} out of the cut. `tail` receives the right part.
std::string splitTextAt(const std::string& text, double ratio, std::string& tail);

} // namespace cf
