#pragma once
// ClipForge Studio - subtitle list with history (engine 0.2)
//
// Holds the cues for one project, knows whether they came from SubRip or from
// ASS/SSA, and records every mutation in a command stack so the UI can undo it.
// The ASS source file is kept pristine: serialising always applies the current
// cues to a copy of the parsed file, so undoing a merge brings back the exact
// original lines.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "../core/undo.hpp"
#include "ass.hpp"
#include "cue.hpp"
#include "srt.hpp"

namespace cf {

class SubtitleList {
public:
    enum class Format { Srt, Ass };

    SubtitleList();

    Format format() const { return format_; }
    void setFormat(Format f);

    SrtFormat srtFormat() const { return srt_; }
    void setSrtFormat(const SrtFormat& f) { srt_ = f; }

    const std::vector<Cue>& cues() const { return cues_; }
    std::size_t size() const { return cues_.size(); }

    // Reads either format; the format is detected from the content.
    bool loadText(const std::string& data, std::string* error = nullptr);
    // Serialises in the current format.
    std::string text() const;
    // Serialises in a chosen format (SRT -> ASS uses a default style block).
    std::string textAs(Format f) const;
    // Same, but every style is written with `fontFamily`. The exporter uses it so
    // the burned-in subtitles do not depend on the device owning the font the
    // project was authored with.
    std::string textAsWithFont(Format f, const std::string& fontFamily) const;

    // --- mutations (each one is one undoable command) ---------------------
    bool shift(int64_t delta);
    bool stretch(int64_t newDuration);
    int splitAt(int64_t at);
    int mergeAdjacent(int64_t maxGapMs);
    int clampRange(int64_t from, int64_t to);
    bool renumber();
    bool setCue(std::size_t index, const Cue& cue);
    bool insertCue(std::size_t index, const Cue& cue);
    bool removeCue(std::size_t index);
    bool replaceAll(const std::vector<Cue>& cues);

    // --- queries -----------------------------------------------------------
    std::vector<std::pair<std::size_t, std::size_t>> overlaps() const { return cf::findOverlaps(cues_); }
    std::vector<std::pair<int64_t, int64_t>> gaps(int64_t from = -1, int64_t to = -1) const {
        return cf::findGaps(cues_, from, to);
    }
    std::string textAtTime(int64_t t) const { return cf::textAt(cues_, t); }
    int64_t duration() const { return spanEnd(cues_); }

    // --- history -----------------------------------------------------------
    CommandStack& history() { return *hist_; }
    const CommandStack& history() const { return *hist_; }
    void setHistory(CommandStack* stack);
    bool undo();
    bool redo();
    void clearHistory();
    void reset();

private:
    bool apply(const std::string& label, const std::function<bool()>& body);

    std::vector<Cue> cues_;
    Format format_ = Format::Srt;
    SrtFormat srt_;
    AssFile assBase_;
    bool assBaseValid_ = false;
    CommandStack privateHistory_;
    CommandStack* hist_ = &privateHistory_;
};

} // namespace cf
