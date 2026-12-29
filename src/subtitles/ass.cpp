#include "ass.hpp"

#include <cstdio>
#include <cstdlib>

namespace cf {
namespace {

const char* kUtf8Bom = "\xEF\xBB\xBF";

std::string trim(const std::string& s) {
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

std::string lower(const std::string& s) {
    std::string out = s;
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return out;
}

bool startsWithNoCase(const std::string& s, const std::string& prefix) {
    if (s.size() < prefix.size()) return false;
    return lower(s.substr(0, prefix.size())) == lower(prefix);
}

std::string join(const std::vector<std::string>& fields) {
    std::string out;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (i) out += ',';
        out += fields[i];
    }
    return out;
}

std::vector<std::string> splitFields(const std::string& body, std::size_t count) {
    std::vector<std::string> out;
    if (count == 0) return out;
    std::size_t start = 0;
    for (std::size_t i = 0; i < body.size() && out.size() + 1 < count; ++i) {
        if (body[i] == ',') {
            out.push_back(body.substr(start, i - start));
            start = i + 1;
        }
    }
    out.push_back(body.substr(start));
    return out;
}

int fieldIndex(const std::vector<std::string>& format, const std::string& key) {
    for (std::size_t i = 0; i < format.size(); ++i)
        if (lower(trim(format[i])) == lower(key)) return int(i);
    return -1;
}

std::vector<std::string> splitNames(const std::string& body) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : body) {
        if (c == ',') {
            out.push_back(trim(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.push_back(trim(cur));
    return out;
}

} // namespace

std::string assTime(int64_t ms) {
    if (ms < 0) ms = 0;
    const int64_t cs = ms / 10;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld.%02lld", static_cast<long long>(ms / 3600000),
                  static_cast<long long>(ms / 60000 % 60), static_cast<long long>(ms / 1000 % 60),
                  static_cast<long long>(cs % 100));
    return std::string(buf);
}

bool parseAssTime(const std::string& text, int64_t& out) {
    const std::string t = trim(text);
    std::size_t i = 0;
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
    int h = 0, m = 0, s = 0, frac = 0, fracDigits = 0;
    if (!digits(h, 3)) return false;
    if (i >= t.size() || t[i] != ':') return false;
    ++i;
    if (!digits(m, 2)) return false;
    if (i >= t.size() || t[i] != ':') return false;
    ++i;
    if (!digits(s, 2)) return false;
    if (i < t.size() && (t[i] == '.' || t[i] == ',')) {
        ++i;
        const std::size_t start = i;
        while (i < t.size() && t[i] >= '0' && t[i] <= '9' && i - start < 3) {
            frac = frac * 10 + (t[i] - '0');
            ++i;
            ++fracDigits;
        }
        if (fracDigits == 0) return false;
        if (fracDigits == 1) frac *= 100;
        else if (fracDigits == 2) frac *= 10;
    }
    while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) ++i;
    if (i != t.size()) return false;
    out = ((int64_t(h) * 60 + m) * 60 + s) * 1000 + frac;
    return true;
}

std::string assUnescape(const std::string& field) {
    std::string out;
    out.reserve(field.size());
    for (std::size_t i = 0; i < field.size(); ++i) {
        if (field[i] == '\\' && i + 1 < field.size()) {
            const char n = field[i + 1];
            if (n == 'N' || n == 'n') {
                out += '\n';
                ++i;
                continue;
            }
            if (n == 'h') {
                out += ' ';
                ++i;
                continue;
            }
        }
        out += field[i];
    }
    return out;
}

std::string assEscape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char c : text) {
        if (c == '\n')
            out += "\\N";
        else if (c != '\r')
            out += c;
    }
    return out;
}

bool AssFile::parse(const std::string& data, AssFile& out, std::string* error) {
    out = AssFile();
    if (data.empty()) {
        if (error) *error = "empty file";
        return false;
    }
    std::string body = data;
    if (body.compare(0, 3, kUtf8Bom) == 0) {
        out.bom_ = true;
        body = body.substr(3);
    }
    out.eol_ = body.find("\r\n") != std::string::npos ? "\r\n" : "\n";

    std::vector<std::string> lines;
    std::string cur;
    for (std::size_t i = 0; i < body.size(); ++i) {
        const char c = body[i];
        if (c == '\r') {
            if (i + 1 < body.size() && body[i + 1] == '\n') ++i;
            lines.push_back(cur);
            cur.clear();
        } else if (c == '\n') {
            lines.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    out.trailingNewline_ = body.back() == '\n' || body.back() == '\r';
    if (!cur.empty()) lines.push_back(cur);

    bool inEvents = false;
    bool inStyles = false;
    bool sawEvents = false;

    for (const std::string& rawLine : lines) {
        const std::string trimmed = trim(rawLine);
        if (!trimmed.empty() && trimmed.front() == '[' && trimmed.back() == ']') {
            const std::string section = lower(trimmed);
            inEvents = section == "[events]";
            inStyles = section == "[v4+ styles]" || section == "[v4 styles]";
            if (section == "[v4 styles]") out.ssa_ = true;
            if (inEvents) sawEvents = true;
            Node n;
            n.kind = Node::Kind::Raw;
            n.text = rawLine;
            out.nodes_.push_back(n);
            continue;
        }
        const bool isEvent = startsWithNoCase(trimmed, "dialogue:") ||
                             startsWithNoCase(trimmed, "comment:");
        const bool isStyle = startsWithNoCase(trimmed, "style:");
        const bool isFormat = startsWithNoCase(trimmed, "format:");

        if (inEvents && isFormat) {
            const std::size_t colon = rawLine.find(':');
            out.eventFormat_ = splitNames(rawLine.substr(colon + 1));
        }
        if (inStyles && isFormat) {
            const std::size_t colon = rawLine.find(':');
            out.styleFormat_ = splitNames(rawLine.substr(colon + 1));
        }

        if (inEvents && isEvent && !out.eventFormat_.empty()) {
            const std::size_t colon = rawLine.find(':');
            std::size_t p = colon + 1;
            while (p < rawLine.size() && (rawLine[p] == ' ' || rawLine[p] == '\t')) ++p;
            Node n;
            n.kind = Node::Kind::Event;
            n.prefix = rawLine.substr(0, p);
            n.comment = startsWithNoCase(trimmed, "comment:");
            n.fields = splitFields(rawLine.substr(p), out.eventFormat_.size());
            out.nodes_.push_back(n);
            continue;
        }
        if (inStyles && isStyle && !out.styleFormat_.empty()) {
            const std::size_t colon = rawLine.find(':');
            std::size_t p = colon + 1;
            while (p < rawLine.size() && (rawLine[p] == ' ' || rawLine[p] == '\t')) ++p;
            Node n;
            n.kind = Node::Kind::Style;
            n.prefix = rawLine.substr(0, p);
            n.fields = splitFields(rawLine.substr(p), out.styleFormat_.size());
            const int ni = fieldIndex(out.styleFormat_, "Name");
            AssStyle st;
            if (ni >= 0 && std::size_t(ni) < n.fields.size()) st.name = trim(n.fields[std::size_t(ni)]);
            st.fields = n.fields;
            out.styles_.push_back(st);
            out.nodes_.push_back(n);
            continue;
        }

        Node n;
        n.kind = Node::Kind::Raw;
        n.text = rawLine;
        out.nodes_.push_back(n);
    }

    if (!sawEvents || out.eventFormat_.empty()) {
        if (error) *error = "no [Events] Format line";
        return false;
    }
    return true;
}

AssFile AssFile::fromText(const std::string& data) {
    AssFile f;
    parse(data, f, nullptr);
    return f;
}

std::string AssFile::render(const Node& n) const {
    switch (n.kind) {
        case Node::Kind::Raw: return n.text;
        case Node::Kind::Event:
        case Node::Kind::Style: return n.prefix + join(n.fields);
    }
    return n.text;
}

std::string AssFile::serialise() const {
    std::string out;
    if (bom_) out += kUtf8Bom;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        out += render(nodes_[i]);
        const bool last = i + 1 == nodes_.size();
        if (!last || trailingNewline_) out += eol_;
    }
    return out;
}

int AssFile::eventCount() const {
    int n = 0;
    for (const auto& node : nodes_)
        if (node.kind == Node::Kind::Event) ++n;
    return n;
}

int AssFile::dialogueCount() const {
    int n = 0;
    for (const auto& node : nodes_)
        if (node.kind == Node::Kind::Event && !node.comment) ++n;
    return n;
}

std::vector<Cue> AssFile::cues() const {
    std::vector<Cue> out;
    const int si = fieldIndex(eventFormat_, "Start");
    const int ei = fieldIndex(eventFormat_, "End");
    const int ti = fieldIndex(eventFormat_, "Text");
    const int yi = fieldIndex(eventFormat_, "Style");
    for (const auto& node : nodes_) {
        if (node.kind != Node::Kind::Event || node.comment) continue;
        Cue c;
        if (si >= 0 && std::size_t(si) < node.fields.size()) {
            parseAssTime(node.fields[std::size_t(si)], c.start);
            c.rawStart = trim(node.fields[std::size_t(si)]);
        }
        if (ei >= 0 && std::size_t(ei) < node.fields.size()) {
            parseAssTime(node.fields[std::size_t(ei)], c.end);
            c.rawEnd = trim(node.fields[std::size_t(ei)]);
        }
        if (ti >= 0 && std::size_t(ti) < node.fields.size())
            c.text = assUnescape(node.fields[std::size_t(ti)]);
        if (yi >= 0 && std::size_t(yi) < node.fields.size())
            c.style = trim(node.fields[std::size_t(yi)]);
        out.push_back(c);
    }
    return out;
}

std::size_t AssFile::insertPosForNewEvents() const {
    for (std::size_t i = nodes_.size(); i-- > 0;)
        if (nodes_[i].kind == Node::Kind::Event) return i + 1;
    for (std::size_t i = nodes_.size(); i-- > 0;)
        if (nodes_[i].kind == Node::Kind::Raw &&
            startsWithNoCase(trim(nodes_[i].text), "format:"))
            return i + 1;
    return nodes_.size();
}

std::vector<std::string> AssFile::templateEventFields() const {
    for (std::size_t i = nodes_.size(); i-- > 0;)
        if (nodes_[i].kind == Node::Kind::Event && !nodes_[i].comment) return nodes_[i].fields;
    std::vector<std::string> f(eventFormat_.size());
    for (std::size_t i = 0; i < f.size(); ++i) {
        const std::string name = lower(trim(eventFormat_[i]));
        if (name == "layer" || name == "marginl" || name == "marginr" || name == "marginv")
            f[i] = "0";
    }
    return f;
}

void AssFile::setCues(const std::vector<Cue>& cues) {
    const int si = fieldIndex(eventFormat_, "Start");
    const int ei = fieldIndex(eventFormat_, "End");
    const int ti = fieldIndex(eventFormat_, "Text");
    const int yi = fieldIndex(eventFormat_, "Style");

    // `created` is true for events this call appends: those need a concrete
    // style name, while an existing event keeps whatever it had.
    auto patch = [&](Node& n, const Cue& c, bool created) {
        if (si >= 0 && std::size_t(si) < n.fields.size()) {
            int64_t cur = 0;
            parseAssTime(n.fields[std::size_t(si)], cur);
            if (cur != c.start || trim(n.fields[std::size_t(si)]).empty())
                n.fields[std::size_t(si)] = assTime(c.start);
        }
        if (ei >= 0 && std::size_t(ei) < n.fields.size()) {
            int64_t cur = 0;
            parseAssTime(n.fields[std::size_t(ei)], cur);
            if (cur != c.end || trim(n.fields[std::size_t(ei)]).empty())
                n.fields[std::size_t(ei)] = assTime(c.end);
        }
        if (ti >= 0 && std::size_t(ti) < n.fields.size()) {
            if (assUnescape(n.fields[std::size_t(ti)]) != c.text)
                n.fields[std::size_t(ti)] = assEscape(c.text);
        }
        if (yi >= 0 && std::size_t(yi) < n.fields.size()) {
            const std::string current = trim(n.fields[std::size_t(yi)]);
            if (!c.style.empty()) {
                if (current != c.style) n.fields[std::size_t(yi)] = c.style;
            } else if (created && current.empty()) {
                n.fields[std::size_t(yi)] = "Default";
            }
        }
    };

    std::vector<std::size_t> dialogs;
    for (std::size_t i = 0; i < nodes_.size(); ++i)
        if (nodes_[i].kind == Node::Kind::Event && !nodes_[i].comment) dialogs.push_back(i);

    const std::size_t common = std::min(cues.size(), dialogs.size());
    for (std::size_t i = 0; i < common; ++i) patch(nodes_[dialogs[i]], cues[i], false);

    if (cues.size() > dialogs.size()) {
        const std::vector<std::string> base = templateEventFields();
        std::size_t pos = dialogs.empty() ? insertPosForNewEvents() : dialogs.back() + 1;
        for (std::size_t i = dialogs.size(); i < cues.size(); ++i) {
            Node n;
            n.kind = Node::Kind::Event;
            n.prefix = "Dialogue: ";
            n.comment = false;
            n.fields = base;
            if (n.fields.size() != eventFormat_.size()) n.fields.resize(eventFormat_.size());
            patch(n, cues[i], true);
            nodes_.insert(nodes_.begin() + std::ptrdiff_t(pos), n);
            ++pos;
        }
    } else if (cues.size() < dialogs.size()) {
        for (std::size_t i = dialogs.size(); i-- > cues.size();)
            nodes_.erase(nodes_.begin() + std::ptrdiff_t(dialogs[i]));
    }
}

int AssFile::findStyle(const std::string& name) const {
    for (std::size_t i = 0; i < styles_.size(); ++i)
        if (styles_[i].name == name) return int(i);
    return -1;
}

bool AssFile::setStyleField(const std::string& styleName, const std::string& field,
                            const std::string& value) {
    const int idx = findStyle(styleName);
    if (idx < 0) return false;
    const int fi = fieldIndex(styleFormat_, field);
    if (fi < 0) return false;
    for (auto& node : nodes_) {
        if (node.kind != Node::Kind::Style) continue;
        const int ni = fieldIndex(styleFormat_, "Name");
        if (ni < 0 || std::size_t(ni) >= node.fields.size()) continue;
        if (trim(node.fields[std::size_t(ni)]) != styleName) continue;
        if (std::size_t(fi) >= node.fields.size()) node.fields.resize(styleFormat_.size());
        node.fields[std::size_t(fi)] = value;
        styles_[std::size_t(idx)].fields = node.fields;
        return true;
    }
    return false;
}

int AssFile::addStyle(const std::string& name, const std::vector<std::string>& fields) {
    if (styleFormat_.empty()) return -1;
    std::size_t pos = nodes_.size();
    bool found = false;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        if (nodes_[i].kind == Node::Kind::Style) {
            pos = i + 1;
            found = true;
        }
    }
    if (!found) {
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            if (nodes_[i].kind == Node::Kind::Raw &&
                startsWithNoCase(trim(nodes_[i].text), "format:")) {
                pos = i + 1;
                break;
            }
        }
    }
    Node n;
    n.kind = Node::Kind::Style;
    n.prefix = "Style: ";
    n.fields = fields;
    n.fields.resize(styleFormat_.size());
    const int ni = fieldIndex(styleFormat_, "Name");
    if (ni >= 0) n.fields[std::size_t(ni)] = name;
    nodes_.insert(nodes_.begin() + std::ptrdiff_t(pos), n);
    AssStyle st;
    st.name = name;
    st.fields = n.fields;
    styles_.push_back(st);
    return int(styles_.size()) - 1;
}

std::string AssFile::scriptInfo(const std::string& key) const {
    bool inInfo = false;
    for (const auto& node : nodes_) {
        if (node.kind != Node::Kind::Raw) continue;
        const std::string t = trim(node.text);
        if (!t.empty() && t.front() == '[' && t.back() == ']') {
            inInfo = lower(t) == "[script info]";
            continue;
        }
        if (!inInfo) continue;
        const std::size_t colon = t.find(':');
        if (colon == std::string::npos) continue;
        if (lower(trim(t.substr(0, colon))) == lower(key)) return trim(t.substr(colon + 1));
    }
    return std::string();
}

bool AssFile::setScriptInfo(const std::string& key, const std::string& value) {
    bool inInfo = false;
    for (auto& node : nodes_) {
        if (node.kind != Node::Kind::Raw) continue;
        const std::string t = trim(node.text);
        if (!t.empty() && t.front() == '[' && t.back() == ']') {
            inInfo = lower(t) == "[script info]";
            continue;
        }
        if (!inInfo) continue;
        const std::size_t colon = t.find(':');
        if (colon == std::string::npos) continue;
        if (lower(trim(t.substr(0, colon))) == lower(key)) {
            node.text = t.substr(0, colon + 1) + " " + value;
            return true;
        }
    }
    return false;
}

} // namespace cf
