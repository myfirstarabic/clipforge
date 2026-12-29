#include "cue.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cf {
namespace {

struct Cp {
    std::size_t off;  // byte offset
    std::size_t len;  // byte length
    uint32_t cp;
};

std::vector<Cp> decodeUtf8(const std::string& s) {
    std::vector<Cp> out;
    out.reserve(s.size());
    std::size_t i = 0;
    const std::size_t n = s.size();
    while (i < n) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        std::size_t len = 1;
        uint32_t cp = b;
        if (b >= 0xF0) {
            len = 4;
            cp = b & 0x07u;
        } else if (b >= 0xE0) {
            len = 3;
            cp = b & 0x0Fu;
        } else if (b >= 0xC0) {
            len = 2;
            cp = b & 0x1Fu;
        } else if (b >= 0x80) {
            // stray continuation byte: treat as one raw byte
            out.push_back(Cp{i, 1, b});
            ++i;
            continue;
        }
        if (i + len > n) len = 1;
        for (std::size_t k = 1; k < len; ++k) {
            const unsigned char c = static_cast<unsigned char>(s[i + k]);
            if ((c & 0xC0u) != 0x80u) {
                len = 1;
                cp = b;
                break;
            }
            cp = (cp << 6) | (c & 0x3Fu);
        }
        out.push_back(Cp{i, len, cp});
        i += len;
    }
    return out;
}

bool isStrongRtl(uint32_t cp) {
    return (cp >= 0x0590 && cp <= 0x05FF) ||    // Hebrew
           (cp >= 0x0600 && cp <= 0x06FF) ||    // Arabic
           (cp >= 0x0700 && cp <= 0x074F) ||    // Syriac
           (cp >= 0x0750 && cp <= 0x077F) ||    // Arabic Supplement
           (cp >= 0x0780 && cp <= 0x07BF) ||    // Thaana
           (cp >= 0x07C0 && cp <= 0x07FF) ||    // NKo
           (cp >= 0x0800 && cp <= 0x083F) ||    // Samaritan
           (cp >= 0x0840 && cp <= 0x085F) ||    // Mandaic
           (cp >= 0x08A0 && cp <= 0x08FF) ||    // Arabic Extended-A
           (cp >= 0xFB1D && cp <= 0xFB4F) ||    // Hebrew presentation forms
           (cp >= 0xFB50 && cp <= 0xFDFF) ||    // Arabic presentation forms A
           (cp >= 0xFE70 && cp <= 0xFEFF) ||    // Arabic presentation forms B
           (cp >= 0x10800 && cp <= 0x10FFF) ||  // historic scripts
           (cp >= 0x1E800 && cp <= 0x1EFFF);    // Adlam, Arabic math
}

} // namespace

std::size_t utf8Count(const std::string& s) { return decodeUtf8(s).size(); }

bool hasRtl(const std::string& utf8) {
    for (const auto& c : decodeUtf8(utf8))
        if (isStrongRtl(c.cp)) return true;
    return false;
}

std::string trimAscii(const std::string& s) {
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

int64_t spanEnd(const std::vector<Cue>& cues) {
    int64_t e = 0;
    for (const auto& c : cues) e = std::max(e, c.end);
    return e;
}

int64_t spanStart(const std::vector<Cue>& cues) {
    if (cues.empty()) return 0;
    int64_t s = std::numeric_limits<int64_t>::max();
    for (const auto& c : cues) s = std::min(s, c.start);
    return s;
}

bool isSorted(const std::vector<Cue>& cues) {
    for (std::size_t i = 1; i < cues.size(); ++i)
        if (cues[i].start < cues[i - 1].start) return false;
    return true;
}

std::vector<std::pair<std::size_t, std::size_t>> findOverlaps(const std::vector<Cue>& cues) {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    std::vector<std::size_t> order(cues.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (cues[a].start != cues[b].start) return cues[a].start < cues[b].start;
        return cues[a].end < cues[b].end;
    });
    for (std::size_t i = 0; i < order.size(); ++i) {
        for (std::size_t j = i + 1; j < order.size(); ++j) {
            const Cue& a = cues[order[i]];
            const Cue& b = cues[order[j]];
            if (b.start >= a.end) break;
            out.push_back({std::min(order[i], order[j]), std::max(order[i], order[j])});
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::pair<int64_t, int64_t>> findGaps(const std::vector<Cue>& cues, int64_t from,
                                                  int64_t to) {
    std::vector<std::pair<int64_t, int64_t>> out;
    std::vector<Cue> sorted = cues;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const Cue& a, const Cue& b) { return a.start < b.start; });
    if (from >= 0 && !sorted.empty() && sorted.front().start > from)
        out.push_back({from, sorted.front().start});
    for (std::size_t i = 0; i + 1 < sorted.size(); ++i) {
        if (sorted[i + 1].start > sorted[i].end)
            out.push_back({sorted[i].end, sorted[i + 1].start});
    }
    if (to >= 0 && !sorted.empty() && sorted.back().end < to)
        out.push_back({sorted.back().end, to});
    if (from >= 0 || to >= 0) {
        const int64_t lo = from >= 0 ? from : std::numeric_limits<int64_t>::min();
        const int64_t hi = to >= 0 ? to : std::numeric_limits<int64_t>::max();
        std::vector<std::pair<int64_t, int64_t>> clipped;
        for (const auto& g : out) {
            const int64_t a = std::max(g.first, lo);
            const int64_t b = std::min(g.second, hi);
            if (b > a) clipped.push_back({a, b});
        }
        out.swap(clipped);
    }
    return out;
}

std::string textAt(const std::vector<Cue>& cues, int64_t t) {
    std::string out;
    for (const auto& c : cues) {
        if (t < c.start || t >= c.end) continue;
        if (!out.empty()) out += '\n';
        out += c.text;
    }
    return out;
}

void shift(std::vector<Cue>& cues, int64_t delta) {
    if (cues.empty() || delta == 0) return;
    int64_t d = delta;
    int64_t minStart = std::numeric_limits<int64_t>::max();
    for (const auto& c : cues) minStart = std::min(minStart, c.start);
    if (minStart + d < 0) d = -minStart;
    if (d == 0) return;
    for (auto& c : cues) {
        c.start += d;
        c.end += d;
    }
}

void stretch(std::vector<Cue>& cues, int64_t newDuration) {
    if (cues.empty() || newDuration <= 0) return;
    const int64_t last = spanEnd(cues);
    if (last <= 0) return;
    const double f = static_cast<double>(newDuration) / static_cast<double>(last);
    for (auto& c : cues) {
        c.start = static_cast<int64_t>(std::llround(static_cast<double>(c.start) * f));
        c.end = static_cast<int64_t>(std::llround(static_cast<double>(c.end) * f));
        if (c.end <= c.start) c.end = c.start + 1;
    }
}

std::string splitTextAt(const std::string& text, double ratio, std::string& tail) {
    tail.clear();
    const std::vector<Cp> cps = decodeUtf8(text);
    if (cps.empty()) return text;
    if (ratio <= 0.0) {
        tail = text;
        return std::string();
    }
    if (ratio >= 1.0) return text;

    int depth = 0;
    std::size_t visible = 0;
    std::vector<std::size_t> visibleBefore(cps.size(), 0);
    for (std::size_t i = 0; i < cps.size(); ++i) {
        visibleBefore[i] = visible;
        if (cps[i].cp == '{') { ++depth; continue; }
        if (cps[i].cp == '}') { if (depth > 0) --depth; continue; }
        if (depth == 0 && cps[i].cp != '\n') ++visible;
    }
    if (visible == 0) return text;

    const double target = ratio * static_cast<double>(visible);
    auto pick = [&](uint32_t wanted, std::size_t& bestOff, std::size_t& bestLen,
                    double& bestScore) -> bool {
        bool found = false;
        bestScore = 0.0;
        int d2 = 0;
        for (std::size_t i = 0; i < cps.size(); ++i) {
            if (cps[i].cp == '{') { ++d2; continue; }
            if (cps[i].cp == '}') { if (d2 > 0) --d2; continue; }
            if (d2 != 0 || cps[i].cp != wanted || i == 0) continue;
            const double before = static_cast<double>(visibleBefore[i]);
            const double after = static_cast<double>(visible) - before;
            if (before <= 0.0 || after <= 0.0) continue;
            const double score = std::fabs(before - target);
            if (!found || score < bestScore) {
                found = true;
                bestScore = score;
                bestOff = cps[i].off;
                bestLen = cps[i].len;
            }
        }
        return found;
    };

    std::size_t off = 0;
    std::size_t len = 0;
    double score = 0.0;
    if (!pick('\n', off, len, score) && !pick(' ', off, len, score)) return text;

    const std::string first = trimAscii(text.substr(0, off));
    const std::string rest = trimAscii(text.substr(off + len));
    if (first.empty() || rest.empty()) return text;
    tail = rest;
    return first;
}

int splitAt(std::vector<Cue>& cues, int64_t at) {
    int n = 0;
    std::vector<Cue> out;
    out.reserve(cues.size() + 4);
    for (const auto& c : cues) {
        if (at <= c.start || at >= c.end) {
            out.push_back(c);
            continue;
        }
        Cue left = c;
        Cue right = c;
        const double ratio =
            static_cast<double>(at - c.start) / static_cast<double>(c.end - c.start);
        std::string tail;
        left.text = splitTextAt(c.text, ratio, tail);
        right.text = tail;
        left.end = at;
        right.start = at;
        right.index = 0;
        right.rawStart.clear();
        left.rawEnd.clear();
        out.push_back(left);
        out.push_back(right);
        ++n;
    }
    cues.swap(out);
    return n;
}

int mergeAdjacent(std::vector<Cue>& cues, int64_t maxGapMs) {
    if (cues.size() < 2) return 0;
    std::stable_sort(cues.begin(), cues.end(),
                     [](const Cue& a, const Cue& b) { return a.start < b.start; });
    std::vector<Cue> out;
    out.reserve(cues.size());
    int merges = 0;
    for (const auto& c : cues) {
        if (!out.empty()) {
            Cue& prev = out.back();
            const int64_t gap = c.start - prev.end;
            if (gap >= 0 && gap <= maxGapMs) {
                prev.end = std::max(prev.end, c.end);
                if (!c.text.empty()) {
                    if (!prev.text.empty()) prev.text += '\n';
                    prev.text += c.text;
                }
                prev.rawEnd.clear();
                ++merges;
                continue;
            }
        }
        out.push_back(c);
    }
    cues.swap(out);
    return merges;
}

int clampRange(std::vector<Cue>& cues, int64_t from, int64_t to) {
    if (to <= from) return 0;
    std::vector<Cue> out;
    out.reserve(cues.size());
    int changed = 0;
    for (const auto& c : cues) {
        if (c.end <= from || c.start >= to) {
            ++changed;
            continue;
        }
        Cue k = c;
        if (k.start < from) {
            k.start = from;
            k.rawStart.clear();
            ++changed;
        }
        if (k.end > to) {
            k.end = to;
            k.rawEnd.clear();
            ++changed;
        }
        out.push_back(k);
    }
    cues.swap(out);
    return changed;
}

bool renumber(std::vector<Cue>& cues) {
    const std::vector<Cue> before = cues;
    std::stable_sort(cues.begin(), cues.end(), [](const Cue& a, const Cue& b) {
        if (a.start != b.start) return a.start < b.start;
        return a.end < b.end;
    });
    for (std::size_t i = 0; i < cues.size(); ++i) cues[i].index = int(i) + 1;
    if (cues.size() != before.size()) return true;
    for (std::size_t i = 0; i < cues.size(); ++i) {
        if (cues[i].start != before[i].start || cues[i].end != before[i].end ||
            cues[i].index != before[i].index)
            return true;
    }
    return false;
}

} // namespace cf
