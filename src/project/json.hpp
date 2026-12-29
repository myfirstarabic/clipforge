#pragma once
// ClipForge Studio - small JSON reader/writer (engine 0.2)
//
// The engine is standard C++17 only, so the project file needs its own JSON
// support. Objects keep insertion order, which keeps saved projects diffable.
// Numbers keep their integer-ness so millisecond values never go through a
// double.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cf {
namespace json {

enum class Type { Null, Bool, Number, String, Array, Object };

class Value {
public:
    Value() = default;
    Value(std::nullptr_t) {}
    explicit Value(bool b) : type_(Type::Bool), bool_(b) {}
    explicit Value(int v) : type_(Type::Number), isInt_(true), i_(v) {}
    explicit Value(int64_t v) : type_(Type::Number), isInt_(true), i_(v) {}
    explicit Value(double v) : type_(Type::Number), isInt_(false), i_(int64_t(v)), d_(v) {}
    explicit Value(const char* s) : type_(Type::String), str_(s ? s : "") {}
    explicit Value(std::string s) : type_(Type::String), str_(std::move(s)) {}

    static Value array();
    static Value object();

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isInteger() const { return type_ == Type::Number && isInt_; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool def = false) const { return type_ == Type::Bool ? bool_ : def; }
    int64_t asInt(int64_t def = 0) const;
    double asDouble(double def = 0) const;
    std::string asString(const std::string& def = std::string()) const {
        return type_ == Type::String ? str_ : def;
    }

    std::size_t size() const;
    void push(Value v);
    const std::vector<Value>& items() const { return arr_; }
    const Value& at(std::size_t i) const;

    bool has(const std::string& key) const;
    const Value& operator[](const std::string& key) const;
    void set(const std::string& key, Value v);
    const std::vector<std::pair<std::string, Value>>& members() const { return obj_; }

    std::string dump(int indent = 2) const;
    static bool parse(const std::string& text, Value& out, std::string* error = nullptr);

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    bool isInt_ = false;
    int64_t i_ = 0;
    double d_ = 0.0;
    std::string str_;
    std::vector<Value> arr_;
    std::vector<std::pair<std::string, Value>> obj_;
};

} // namespace json
} // namespace cf
