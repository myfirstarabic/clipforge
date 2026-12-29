#include "json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cf {
namespace json {
namespace {

const Value& nullValue() {
    static const Value v;
    return v;
}

void escapeTo(const std::string& s, std::string& out) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", int(c));
                    out += buf;
                } else {
                    out += char(c);
                }
        }
    }
    out += '"';
}

void numberTo(int64_t v, bool isInt, double d, std::string& out) {
    char buf[40];
    if (isInt) {
        std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(v));
    } else {
        std::snprintf(buf, sizeof buf, "%.17g", d);
        // prefer the shortest form that round-trips
        for (int prec = 1; prec <= 17; ++prec) {
            char tmp[40];
            std::snprintf(tmp, sizeof tmp, "%.*g", prec, d);
            if (std::strtod(tmp, nullptr) == d) {
                std::snprintf(buf, sizeof buf, "%s", tmp);
                break;
            }
        }
    }
    out += buf;
}

void dumpTo(const Value& v, int indent, int level, std::string& out) {
    const std::string pad(indent > 0 ? std::size_t(indent * (level + 1)) : 0, ' ');
    const std::string padEnd(indent > 0 ? std::size_t(indent * level) : 0, ' ');
    const char* nl = indent > 0 ? "\n" : "";
    switch (v.type()) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += v.asBool() ? "true" : "false"; break;
        case Type::Number: numberTo(v.asInt(), v.isInteger(), v.asDouble(), out); break;
        case Type::String: escapeTo(v.asString(), out); break;
        case Type::Array: {
            if (v.items().empty()) {
                out += "[]";
                break;
            }
            out += '[';
            out += nl;
            for (std::size_t i = 0; i < v.items().size(); ++i) {
                out += pad;
                dumpTo(v.items()[i], indent, level + 1, out);
                if (i + 1 < v.items().size()) out += ',';
                out += nl;
            }
            out += padEnd;
            out += ']';
            break;
        }
        case Type::Object: {
            if (v.members().empty()) {
                out += "{}";
                break;
            }
            out += '{';
            out += nl;
            for (std::size_t i = 0; i < v.members().size(); ++i) {
                out += pad;
                escapeTo(v.members()[i].first, out);
                out += ':';
                if (indent > 0) out += ' ';
                dumpTo(v.members()[i].second, indent, level + 1, out);
                if (i + 1 < v.members().size()) out += ',';
                out += nl;
            }
            out += padEnd;
            out += '}';
            break;
        }
    }
}

class Parser {
public:
    Parser(const std::string& text, std::string* error) : s_(text), error_(error) {}

    bool run(Value& out) {
        skipBom();
        skipWs();
        if (!parseValue(out, 0)) return false;
        skipWs();
        if (i_ != s_.size()) return fail("trailing characters");
        return true;
    }

private:
    const std::string& s_;
    std::size_t i_ = 0;
    std::string* error_;
    int depth_ = 0;

    bool fail(const char* msg) {
        if (error_ && error_->empty()) {
            *error_ = std::string(msg) + " at offset " + std::to_string(i_);
        }
        return false;
    }
    void skipBom() {
        if (s_.size() >= 3 && s_.compare(0, 3, "\xEF\xBB\xBF") == 0) i_ = 3;
    }
    void skipWs() {
        while (i_ < s_.size()) {
            const char c = s_[i_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++i_;
            } else {
                break;
            }
        }
    }
    bool literal(const char* text) {
        const std::size_t n = std::strlen(text);
        if (s_.compare(i_, n, text) != 0) return false;
        i_ += n;
        return true;
    }
    static void appendUtf8(uint32_t cp, std::string& out) {
        if (cp < 0x80) {
            out += char(cp);
        } else if (cp < 0x800) {
            out += char(0xC0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        }
    }
    bool hex4(uint32_t& out) {
        if (i_ + 4 > s_.size()) return fail("short \\u escape");
        out = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s_[i_++];
            out <<= 4;
            if (c >= '0' && c <= '9') out |= uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') out |= uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= uint32_t(c - 'A' + 10);
            else return fail("bad hex digit");
        }
        return true;
    }
    bool parseString(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '"') return fail("expected string");
        ++i_;
        out.clear();
        while (i_ < s_.size()) {
            const char c = s_[i_++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i_ >= s_.size()) return fail("bad escape");
            const char e = s_[i_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && i_ + 1 < s_.size() && s_[i_] == '\\' &&
                        s_[i_ + 1] == 'u') {
                        i_ += 2;
                        uint32_t lo = 0;
                        if (!hex4(lo)) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    appendUtf8(cp, out);
                    break;
                }
                default: return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }
    bool parseNumber(Value& out) {
        const std::size_t start = i_;
        if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+')) ++i_;
        bool isInt = true;
        while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
        if (i_ < s_.size() && s_[i_] == '.') {
            isInt = false;
            ++i_;
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            isInt = false;
            ++i_;
            if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+')) ++i_;
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
        }
        if (i_ == start) return fail("expected number");
        const std::string text = s_.substr(start, i_ - start);
        if (isInt) {
            char* end = nullptr;
            const long long v = std::strtoll(text.c_str(), &end, 10);
            if (end && *end == '\0') {
                out = Value(int64_t(v));
                return true;
            }
        }
        out = Value(std::strtod(text.c_str(), nullptr));
        return true;
    }
    bool parseValue(Value& out, int depth) {
        if (depth > 200) return fail("nesting too deep");
        skipWs();
        if (i_ >= s_.size()) return fail("unexpected end");
        const char c = s_[i_];
        if (c == '{') {
            ++i_;
            out = Value::object();
            skipWs();
            if (i_ < s_.size() && s_[i_] == '}') {
                ++i_;
                return true;
            }
            for (;;) {
                skipWs();
                std::string key;
                if (!parseString(key)) return false;
                skipWs();
                if (i_ >= s_.size() || s_[i_] != ':') return fail("expected ':'");
                ++i_;
                Value v;
                if (!parseValue(v, depth + 1)) return false;
                out.set(key, std::move(v));
                skipWs();
                if (i_ < s_.size() && s_[i_] == ',') {
                    ++i_;
                    continue;
                }
                if (i_ < s_.size() && s_[i_] == '}') {
                    ++i_;
                    return true;
                }
                return fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++i_;
            out = Value::array();
            skipWs();
            if (i_ < s_.size() && s_[i_] == ']') {
                ++i_;
                return true;
            }
            for (;;) {
                Value v;
                if (!parseValue(v, depth + 1)) return false;
                out.push(std::move(v));
                skipWs();
                if (i_ < s_.size() && s_[i_] == ',') {
                    ++i_;
                    continue;
                }
                if (i_ < s_.size() && s_[i_] == ']') {
                    ++i_;
                    return true;
                }
                return fail("expected ',' or ']'");
            }
        }
        if (c == '"') {
            std::string text;
            if (!parseString(text)) return false;
            out = Value(std::move(text));
            return true;
        }
        if (literal("true")) {
            out = Value(true);
            return true;
        }
        if (literal("false")) {
            out = Value(false);
            return true;
        }
        if (literal("null")) {
            out = Value();
            return true;
        }
        return parseNumber(out);
    }
};

} // namespace

Value Value::array() {
    Value v;
    v.type_ = Type::Array;
    return v;
}

Value Value::object() {
    Value v;
    v.type_ = Type::Object;
    return v;
}

int64_t Value::asInt(int64_t def) const {
    if (type_ == Type::Number) return isInt_ ? i_ : int64_t(d_);
    if (type_ == Type::Bool) return bool_ ? 1 : 0;
    return def;
}

double Value::asDouble(double def) const {
    if (type_ == Type::Number) return isInt_ ? double(i_) : d_;
    return def;
}

std::size_t Value::size() const {
    if (type_ == Type::Array) return arr_.size();
    if (type_ == Type::Object) return obj_.size();
    return 0;
}

void Value::push(Value v) {
    if (type_ != Type::Array) {
        type_ = Type::Array;
        arr_.clear();
    }
    arr_.push_back(std::move(v));
}

const Value& Value::at(std::size_t i) const {
    if (type_ != Type::Array || i >= arr_.size()) return nullValue();
    return arr_[i];
}

bool Value::has(const std::string& key) const {
    if (type_ != Type::Object) return false;
    for (const auto& kv : obj_)
        if (kv.first == key) return true;
    return false;
}

const Value& Value::operator[](const std::string& key) const {
    if (type_ != Type::Object) return nullValue();
    for (const auto& kv : obj_)
        if (kv.first == key) return kv.second;
    return nullValue();
}

void Value::set(const std::string& key, Value v) {
    if (type_ != Type::Object) {
        type_ = Type::Object;
        obj_.clear();
    }
    for (auto& kv : obj_) {
        if (kv.first == key) {
            kv.second = std::move(v);
            return;
        }
    }
    obj_.emplace_back(key, std::move(v));
}

std::string Value::dump(int indent) const {
    std::string out;
    dumpTo(*this, indent, 0, out);
    return out;
}

bool Value::parse(const std::string& text, Value& out, std::string* error) {
    Parser p(text, error);
    return p.run(out);
}

} // namespace json
} // namespace cf
