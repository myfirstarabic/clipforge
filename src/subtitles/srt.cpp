#include "srt.hpp"

#include <cstdio>
#include <cstdlib>

namespace cf {
namespace {

const char* kUtf8Bom = "\xEF\xBB\xBF";

bool isSpace(char c) { return c == ' ' || c == '\t'; }

std::string trim(const std::string& s) {
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && isSpace(s[b])) ++b;
    while (e > b && isSpace(s[e - 1])) --e;
    return s.substr(b, e - b);
}

bool allDigits(const std::string& s) {
    const std::string t = trim(s);
    if (t.empty()) return false;
    for (char c : t)
        if (c < '0' || c > '9') return false;
    return true;
}

std::vector<std::string> splitLines(const std::string& data, bool& trailingNewline) {
    std::vector<std::string> lines;
    std::string cur;
    for (std::size_t i = 0; i < data.size(); ++i) {
        const char c = data[i];
        if (c == '\r') {
            if (i + 1 < data.size() && data[i + 1] == '\n') ++i;
            lines.push_back(cur);
            cur.clear();
        } else if (c == '\n') {
            lines.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    trailingNewline = !cur.empty() || (!data.empty() && (data.back() == '\n' || data.back() == '\r'));
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

bool parseClock(const std::string& text, int64_t& out) {
    // [H]H:MM:SS[,.]fraction
    std::size_t i = 0;
    const std::string t = trim(text);
    auto digits = [&](int& value, int maxDigits) -> bool {
        int n = 0;
        int v = 0;
        while (i < t.size() && t[i] >= '0' && t[i] <= '9' && n < maxDigits) {
            v = v * 10 + (t[i] - '0');
            ++i;
            ++n;
        }
        if (n == 0) return false;
        value = v;
        return true;
    };
    int h = 0;
    int m = 0;
    int s = 0;
    int frac = 0;
    int fracDigits = 0;
    if (!digits(h, 3)) return false;
    if (i >= t.size() || t[i] != ':') return false;
    ++i;
    if (!digits(m, 2)) return false;
    if (i >= t.size() || t[i] != ':') return false;
    ++i;
    if (!digits(s, 2)) return false;
    if (i >= t.size()) return false;
    if (t[i] == ',' || t[i] == '.') {
        ++i;
        std::size_t start = i;
        while (i < t.size() && t[i] >= '0' && t[i] <= '9' && i - start < 3) {
            frac = frac * 10 + (t[i] - '0');
            ++i;
            ++fracDigits;
        }
        if (fracDigits == 0) return false;
        while (fracDigits < 3) {
            frac *= 10;
            ++fracDigits;
        }
    }
    while (i < t.size() && isSpace(t[i])) ++i;
    if (i != t.size()) return false;
    if (m > 59 || s > 59) return false;
    out = ((int64_t(h) * 60 + m) * 60 + s) * 1000 + frac;
    return true;
}

std::string timeField(const std::string& raw, int64_t ms) {
    if (!raw.empty()) {
        int64_t parsed = 0;
        if (parseSrtTime(raw, parsed) && parsed == ms) return raw;
    }
    return srtTime(ms);
}

std::string withEol(const std::string& text, const std::string& eol) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char c : text) {
        if (c == '\n') {
            out += eol;
        } else if (c != '\r') {
            out += c;
        }
    }
    return out;
}

} // namespace

std::string srtTime(int64_t ms) {
    if (ms < 0) ms = 0;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld,%03lld", static_cast<long long>(ms / 3600000),
                  static_cast<long long>(ms / 60000 % 60), static_cast<long long>(ms / 1000 % 60),
                  static_cast<long long>(ms % 1000));
    return std::string(buf);
}

bool parseSrtTime(const std::string& text, int64_t& out) { return parseClock(text, out); }

bool isSrtTimestampLine(const std::string& line) {
    const std::size_t arrow = line.find("-->");
    if (arrow == std::string::npos) return false;
    const std::string left = trim(line.substr(0, arrow));
    std::string right = trim(line.substr(arrow + 3));
    // strip trailing position data such as "X1:100 X2:200 Y1:300 Y2:400"
    const std::size_t space = right.find(' ');
    if (space != std::string::npos) right = trim(right.substr(0, space));
    int64_t a = 0;
    int64_t b = 0;
    return parseClock(left, a) && parseClock(right, b);
}

bool parseSrt(const std::string& data, SrtDoc& out, std::string* error) {
    out.cues.clear();
    out.fmt = SrtFormat();
    if (data.empty()) {
        if (error) *error = "empty file";
        return false;
    }
    std::string body = data;
    if (body.compare(0, 3, kUtf8Bom) == 0) {
        out.fmt.bom = true;
        body = body.substr(3);
    }
    out.fmt.eol = body.find("\r\n") != std::string::npos ? "\r\n" : "\n";

    bool trailingNewline = false;
    const std::vector<std::string> lines = splitLines(body, trailingNewline);
    {
        std::size_t blanks = 0;
        while (blanks < lines.size() && trim(lines[lines.size() - 1 - blanks]).empty()) ++blanks;
        out.fmt.tailKnown = true;
        out.fmt.tail = trailingNewline ? out.fmt.eol : std::string();
        for (std::size_t k = 0; k < blanks; ++k) out.fmt.tail += out.fmt.eol;
    }

    std::size_t i = 0;
    int badLines = 0;
    while (i < lines.size()) {
        if (trim(lines[i]).empty()) {
            ++i;
            continue;
        }
        int number = 0;
        std::size_t cursor = i;
        if (allDigits(lines[cursor]) && cursor + 1 < lines.size() &&
            isSrtTimestampLine(lines[cursor + 1])) {
            number = std::atoi(trim(lines[cursor]).c_str());
            ++cursor;
        }
        if (cursor >= lines.size() || !isSrtTimestampLine(lines[cursor])) {
            ++badLines;
            ++i;
            continue;
        }
        const std::string stamp = lines[cursor];
        const std::size_t arrow = stamp.find("-->");
        const std::string left = trim(stamp.substr(0, arrow));
        std::string right = trim(stamp.substr(arrow + 3));
        const std::size_t space = right.find(' ');
        if (space != std::string::npos) right = trim(right.substr(0, space));
        int64_t start = 0;
        int64_t end = 0;
        if (!parseClock(left, start) || !parseClock(right, end)) {
            ++badLines;
            i = cursor + 1;
            continue;
        }
        ++cursor;
        std::string text;
        bool first = true;
        while (cursor < lines.size() && !trim(lines[cursor]).empty()) {
            if (isSrtTimestampLine(lines[cursor])) break;
            if (allDigits(lines[cursor]) && cursor + 1 < lines.size() &&
                isSrtTimestampLine(lines[cursor + 1]))
                break;
            if (!first) text += '\n';
            text += lines[cursor];
            first = false;
            ++cursor;
        }
        if (end > start) {
            Cue c;
            c.index = number;
            c.start = start;
            c.end = end;
            c.text = text;
            c.rawStart = left;
            c.rawEnd = right;
            out.cues.push_back(c);
        } else {
            ++badLines;
        }
        i = cursor;
    }

    if (out.cues.empty()) {
        if (error) *error = "no valid cues found";
        return false;
    }
    if (badLines > 0 && error) *error = std::to_string(badLines) + " line(s) skipped";
    return true;
}

SrtDoc parseSrt(const std::string& data) {
    SrtDoc doc;
    parseSrt(data, doc, nullptr);
    return doc;
}

std::string writeSrt(const std::vector<Cue>& cues, const SrtFormat& fmt) {
    std::string out;
    if (fmt.bom) out += kUtf8Bom;
    const std::string eol = fmt.eol.empty() ? std::string("\n") : fmt.eol;
    const std::string tail = fmt.tailKnown ? fmt.tail : (eol + eol);
    for (std::size_t i = 0; i < cues.size(); ++i) {
        const Cue& c = cues[i];
        const bool last = i + 1 == cues.size();
        out += std::to_string(i + 1);
        out += eol;
        out += timeField(c.rawStart, c.start);
        out += " --> ";
        out += timeField(c.rawEnd, c.end);
        out += eol;
        if (!c.text.empty()) {
            out += withEol(c.text, eol);
            if (!last) {
                out += eol;
                out += eol;
            }
        } else if (!last) {
            out += eol;
        }
    }
    if (!cues.empty()) out += tail;
    return out;
}

} // namespace cf
