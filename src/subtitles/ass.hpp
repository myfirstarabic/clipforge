#pragma once
// ClipForge Studio - ASS / SSA reader and writer (engine 0.2)
//
// The file is kept as an ordered list of lines. Lines that are Dialogue: or
// Comment: events and Style: definitions are parsed into fields; every other
// line (script info, unknown sections, comments, the Format: lines) is kept
// verbatim. Serialising an unmodified file therefore reproduces it byte for
// byte, including its BOM, line endings and any section the engine does not
// understand.
//
// Text handling: \N and \n become hard line breaks inside a cue and are written
// back as \N, \h becomes a space, and override blocks such as {\an8} are left
// alone. UTF-8, including Arabic and Hebrew, is passed through unchanged.
#include <cstdint>
#include <string>
#include <vector>

#include "cue.hpp"

namespace cf {

struct AssStyle {
    std::string name;
    std::vector<std::string> fields;
};

class AssFile {
public:
    static bool parse(const std::string& data, AssFile& out, std::string* error = nullptr);
    static AssFile fromText(const std::string& data);

    std::vector<Cue> cues() const;              // Dialogue events only, file order
    void setCues(const std::vector<Cue>& cues); // patches, appends or drops Dialogue events
    std::string serialise() const;

    const std::vector<std::string>& eventFormat() const { return eventFormat_; }
    const std::vector<std::string>& styleFormat() const { return styleFormat_; }
    const std::vector<AssStyle>& styles() const { return styles_; }
    int findStyle(const std::string& name) const;
    bool setStyleField(const std::string& styleName, const std::string& field,
                       const std::string& value);
    int addStyle(const std::string& name, const std::vector<std::string>& fields);

    std::string scriptInfo(const std::string& key) const;
    bool setScriptInfo(const std::string& key, const std::string& value);

    bool isSsa() const { return ssa_; }
    bool hasBom() const { return bom_; }
    std::string eol() const { return eol_; }
    int eventCount() const;
    int dialogueCount() const;
    bool valid() const { return !eventFormat_.empty(); }

private:
    struct Node {
        enum class Kind { Raw, Event, Style } kind = Kind::Raw;
        std::string text;                 // Raw: the whole line
        std::string prefix;               // Event/Style: "Dialogue: ", "Style: " as written
        std::vector<std::string> fields;  // Event/Style: values in Format order
        bool comment = false;             // Event: Comment: instead of Dialogue:
    };

    std::string render(const Node& n) const;
    std::size_t insertPosForNewEvents() const;
    std::vector<std::string> templateEventFields() const;

    bool bom_ = false;
    bool ssa_ = false;
    std::string eol_ = "\n";
    bool trailingNewline_ = false;
    std::vector<Node> nodes_;
    std::vector<std::string> eventFormat_;
    std::vector<std::string> styleFormat_;
    std::vector<AssStyle> styles_;
};

// Helpers, exposed because the tests and the project loader use them.
std::string assTime(int64_t ms);
bool parseAssTime(const std::string& text, int64_t& out);
std::string assUnescape(const std::string& field);
std::string assEscape(const std::string& text);

} // namespace cf
