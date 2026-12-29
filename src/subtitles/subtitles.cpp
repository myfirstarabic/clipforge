#include "subtitles.hpp"

#include <algorithm>

namespace cf {
namespace {

const char* kDefaultAss =
    "[Script Info]\n"
    "Title: ClipForge Studio\n"
    "ScriptType: v4.00+\n"
    "PlayResX: 1920\n"
    "PlayResY: 1080\n"
    "WrapStyle: 0\n"
    "ScaledBorderAndShadow: yes\n"
    "\n"
    "[V4+ Styles]\n"
    "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, "
    "Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, "
    "Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
    "Style: "
    "Default,Arial,48,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,0,0,0,0,100,100,0,0,1,2,1,2,"
    "10,10,10,1\n"
    "\n"
    "[Events]\n"
    "Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n";

bool looksLikeAss(const std::string& data) {
    std::string lowered = data.substr(0, std::min<std::size_t>(data.size(), 4096));
    for (char& c : lowered)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return lowered.find("[events]") != std::string::npos ||
           lowered.find("[v4+ styles]") != std::string::npos ||
           lowered.find("[v4 styles]") != std::string::npos ||
           lowered.find("[script info]") != std::string::npos;
}

} // namespace

SubtitleList::SubtitleList() = default;

void SubtitleList::setFormat(Format f) {
    format_ = f;
    if (f == Format::Ass && !assBaseValid_) {
        AssFile base;
        if (AssFile::parse(kDefaultAss, base, nullptr)) {
            assBase_ = base;
            assBaseValid_ = true;
        }
    }
}

void SubtitleList::setHistory(CommandStack* stack) { hist_ = stack ? stack : &privateHistory_; }

bool SubtitleList::apply(const std::string& label, const std::function<bool()>& body) {
    const std::vector<Cue> before = cues_;
    if (!body()) return false;
    const std::vector<Cue> after = cues_;
    hist_->push(label, [this, before]() { cues_ = before; }, [this, after]() { cues_ = after; });
    return true;
}

bool SubtitleList::loadText(const std::string& data, std::string* error) {
    if (looksLikeAss(data)) {
        AssFile file;
        if (!AssFile::parse(data, file, error)) return false;
        const std::vector<Cue> parsed = file.cues();
        if (parsed.empty()) {
            if (error) *error = "no dialogue events";
            return false;
        }
        cues_ = parsed;
        format_ = Format::Ass;
        assBase_ = file;
        assBaseValid_ = true;
        hist_->clear();
        return true;
    }
    SrtDoc doc;
    if (!parseSrt(data, doc, error)) return false;
    cues_ = doc.cues;
    srt_ = doc.fmt;
    format_ = Format::Srt;
    assBaseValid_ = false;
    hist_->clear();
    return true;
}

std::string SubtitleList::textAs(Format f) const {
    if (f == Format::Srt) return writeSrt(cues_, srt_);
    AssFile base;
    if (assBaseValid_) {
        base = assBase_;
    } else if (!AssFile::parse(kDefaultAss, base, nullptr)) {
        return std::string();
    }
    base.setCues(cues_);
    return base.serialise();
}

std::string SubtitleList::textAsWithFont(Format f, const std::string& fontFamily) const {
    const std::string text = textAs(f);
    if (fontFamily.empty() || f != Format::Ass) return text;
    AssFile file;
    if (!AssFile::parse(text, file, nullptr)) return text;
    std::vector<std::string> names;
    names.reserve(file.styles().size());
    for (const auto& style : file.styles()) names.push_back(style.name);
    for (const auto& name : names) file.setStyleField(name, "Fontname", fontFamily);
    return file.serialise();
}

std::string SubtitleList::text() const { return textAs(format_); }

bool SubtitleList::shift(int64_t delta) {
    return apply("shift subtitles", [&]() {
        if (cues_.empty() || delta == 0) return false;
        const std::vector<Cue> before = cues_;
        cf::shift(cues_, delta);
        return cues_ != before;
    });
}

bool SubtitleList::stretch(int64_t newDuration) {
    return apply("stretch subtitles", [&]() {
        if (cues_.empty() || newDuration <= 0) return false;
        const std::vector<Cue> before = cues_;
        cf::stretch(cues_, newDuration);
        return cues_ != before;
    });
}

int SubtitleList::splitAt(int64_t at) {
    int count = 0;
    apply("split cue", [&]() {
        count = cf::splitAt(cues_, at);
        return count > 0;
    });
    return count;
}

int SubtitleList::mergeAdjacent(int64_t maxGapMs) {
    int count = 0;
    apply("merge cues", [&]() {
        count = cf::mergeAdjacent(cues_, maxGapMs);
        return count > 0;
    });
    return count;
}

int SubtitleList::clampRange(int64_t from, int64_t to) {
    int count = 0;
    apply("clamp subtitles", [&]() {
        count = cf::clampRange(cues_, from, to);
        return count > 0;
    });
    return count;
}

bool SubtitleList::renumber() {
    return apply("renumber cues", [&]() { return cf::renumber(cues_); });
}

bool SubtitleList::setCue(std::size_t index, const Cue& cue) {
    return apply("edit cue", [&]() {
        if (index >= cues_.size() || cue.end <= cue.start) return false;
        cues_[index] = cue;
        return true;
    });
}

bool SubtitleList::insertCue(std::size_t index, const Cue& cue) {
    return apply("insert cue", [&]() {
        if (cue.end <= cue.start) return false;
        const std::size_t at = std::min(index, cues_.size());
        cues_.insert(cues_.begin() + std::ptrdiff_t(at), cue);
        return true;
    });
}

bool SubtitleList::removeCue(std::size_t index) {
    return apply("delete cue", [&]() {
        if (index >= cues_.size()) return false;
        cues_.erase(cues_.begin() + std::ptrdiff_t(index));
        return true;
    });
}

bool SubtitleList::replaceAll(const std::vector<Cue>& cues) {
    return apply("replace subtitles", [&]() {
        if (cues == cues_) return false;
        cues_ = cues;
        return true;
    });
}

bool SubtitleList::undo() { return hist_->undo(); }
bool SubtitleList::redo() { return hist_->redo(); }
void SubtitleList::clearHistory() { hist_->clear(); }

void SubtitleList::reset() {
    cues_.clear();
    format_ = Format::Srt;
    srt_ = SrtFormat();
    assBase_ = AssFile();
    assBaseValid_ = false;
    hist_->clear();
}

} // namespace cf
