#pragma once
// ClipForge Studio - SubRip (.srt) reader and writer (engine 0.2)
//
// Accepted on input: UTF-8 with or without a BOM, LF or CRLF line endings,
// comma or dot as the decimal separator, 1-3 fractional digits, one- or
// two-digit hours, an optional cue number, position data after the arrow, and
// multi-line cue text. Output is canonical SubRip in the file's own BOM and
// line-ending style, which makes a parse -> write round trip byte identical for
// a valid file.
#include <cstdint>
#include <string>
#include <vector>

#include "cue.hpp"

namespace cf {

struct SrtFormat {
    bool bom = false;
    std::string eol = "\n";
    // Exact bytes that follow the last cue's text in the source file, so a
    // round trip keeps the file's own ending. When tailKnown is false the
    // writer uses eol + eol (the usual SubRip block separator).
    bool tailKnown = false;
    std::string tail;
};

struct SrtDoc {
    std::vector<Cue> cues;
    SrtFormat fmt;
};

// Returns false when the text contains no usable cue. `error` then says why.
bool parseSrt(const std::string& data, SrtDoc& out, std::string* error = nullptr);
SrtDoc parseSrt(const std::string& data);

std::string writeSrt(const std::vector<Cue>& cues, const SrtFormat& fmt = SrtFormat());

// "HH:MM:SS,mmm"
std::string srtTime(int64_t ms);
// Accepts "HH:MM:SS,mmm" and "HH:MM:SS.mmm", hours optional, 1-3 fraction digits.
bool parseSrtTime(const std::string& text, int64_t& out);
bool isSrtTimestampLine(const std::string& line);

} // namespace cf
