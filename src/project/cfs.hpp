#pragma once
// ClipForge Studio - project file (.cfs) (engine 0.2)
//
// A .cfs file is UTF-8 JSON. Schema version 2 is documented in README.md and in
// docs/cfs-schema.md. Loading also accepts version 1 files written by ClipForge
// Studio 0.1 and upgrades them in memory.
//
// Media paths are stored relative to the project file whenever they live under
// it, so a project folder can be moved or copied. Nothing here touches Qt or
// FFmpeg: file IO is std::ifstream / std::ofstream.
#include <string>
#include <vector>

#include "../timeline/timeline.hpp"
#include "../subtitles/subtitles.hpp"
#include "json.hpp"

namespace cf {

// --- small portable file helpers ------------------------------------------
bool fileExists(const std::string& path);
bool readFile(const std::string& path, std::string& out);
// Writes to path + ".tmp" and renames it into place, so a crash mid-write can
// never leave a half-written project behind.
bool writeFileAtomic(const std::string& path, const std::string& data, std::string* error = nullptr);
bool copyFile(const std::string& from, const std::string& to);
std::string baseName(const std::string& path);
std::string dirName(const std::string& path);
std::string joinPath(const std::string& dir, const std::string& rel);
bool isAbsolutePath(const std::string& path);
std::string stripTrailingSlashes(const std::string& path);

struct MissingMedia {
    std::string source;    // path as stored in the project
    std::string resolved;  // path we looked for
    int clipCount = 0;
};

class Project {
public:
    static const int kFormatVersion = 2;
    static const char* kFormatName;

    Project();

    Timeline timeline;
    SubtitleList subtitles;
    std::string name = "Untitled";
    std::string mediaRoot = "media";
    std::string path;         // last loaded or saved file
    std::string subtitleSource; // optional sidecar (.srt/.ass) the cues came from

    // --- text form ---------------------------------------------------------
    std::string serialise(const std::string& baseDir = std::string()) const;
    bool loadText(const std::string& data, const std::string& baseDir,
                  std::string* error = nullptr);

    // --- files -------------------------------------------------------------
    bool save(const std::string& filePath, std::string* error = nullptr);
    bool load(const std::string& filePath, std::string* error = nullptr);
    std::string dir() const { return dirName(path); }

    // --- media -------------------------------------------------------------
    std::string resolve(const std::string& source) const;
    std::vector<MissingMedia> missingMedia() const;
    int relink(const std::string& source, const std::string& newPath);
    // Picks a replacement for every missing source whose file name matches
    // exactly one path in the list. The caller supplies the list (the Qt layer
    // walks the folder), which keeps the engine free of platform directory APIs.
    int relinkByBasename(const std::vector<std::string>& candidatePaths);
    std::vector<std::string> candidatesFor(const std::string& source,
                                           const std::vector<std::string>& pool) const;

    // --- autosave and recovery --------------------------------------------
    // "<project>.autosave"
    static std::string autosavePathFor(const std::string& projectPath);
    bool writeAutosave(std::string* error = nullptr);
    // Tries the project, then "<project>.bak", then "<project>.autosave".
    static bool recover(const std::string& projectPath, Project& out,
                        std::string* usedSource = nullptr, std::string* error = nullptr);

    // --- history -----------------------------------------------------------
    // One history shared by the timeline and the subtitles, so a single Undo
    // walks back through both in the order the edits happened.
    CommandStack& history() { return *hist_; }
    const CommandStack& history() const { return *hist_; }
    void clearHistory();
    void setHistory(CommandStack* stack);
    bool undo();
    bool redo();

private:
    json::Value toJson(const std::string& baseDir) const;
    CommandStack ownHistory_;
    CommandStack* hist_ = &ownHistory_;
};

} // namespace cf
