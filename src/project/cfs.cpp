#include "cfs.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>

namespace cf {

const char* Project::kFormatName = "clipforge-project";

namespace {

// Gains are clamped on the way in as well as on the way out: a hand-edited file
// must not be able to put the mixer outside the range the model allows.
double clampGain(double gain) {
    if (gain < 0.0) return 0.0;
    if (gain > 4.0) return 4.0;
    return gain;
}

std::string relativeTo(const std::string& file, const std::string& dir) {
    if (dir.empty() || !isAbsolutePath(file)) return file;
    std::string prefix = stripTrailingSlashes(dir);
    if (prefix.empty()) return file;
    if (file.size() > prefix.size() + 1 && file.compare(0, prefix.size(), prefix) == 0 &&
        (file[prefix.size()] == '/' || file[prefix.size()] == '\\'))
        return file.substr(prefix.size() + 1);
    return file;
}

std::string kindToString(TrackKind k) { return trackKindName(k); }

} // namespace

bool fileExists(const std::string& path) {
    if (path.empty()) return false;
    std::ifstream f(path.c_str(), std::ios::binary);
    return f.good();
}

bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) return false;
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    out.swap(data);
    return true;
}

bool writeFileAtomic(const std::string& path, const std::string& data, std::string* error) {
    if (path.empty()) {
        if (error) *error = "empty path";
        return false;
    }
    const std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp.c_str(), std::ios::binary | std::ios::trunc);
        if (!f) {
            if (error) *error = "cannot open " + tmp;
            return false;
        }
        f.write(data.data(), std::streamsize(data.size()));
        f.flush();
        if (!f) {
            if (error) *error = "cannot write " + tmp;
            return false;
        }
    }
    std::remove(path.c_str());
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        std::remove(tmp.c_str());
        if (error) *error = "cannot replace " + path;
        return false;
    }
    return true;
}

bool copyFile(const std::string& from, const std::string& to) {
    std::string data;
    if (!readFile(from, data)) return false;
    return writeFileAtomic(to, data, nullptr);
}

namespace {

// Both separators count: paths are stored as UTF-8 text, so a project written
// on Windows carries '\\' while one written on Android carries '/'.
std::size_t lastSeparator(const std::string& path) {
    const std::size_t fwd = path.find_last_of('/');
    const std::size_t bwd = path.find_last_of('\\');
    if (fwd == std::string::npos) return bwd;
    if (bwd == std::string::npos) return fwd;
    return fwd > bwd ? fwd : bwd;
}

} // namespace

std::string stripTrailingSlashes(const std::string& path) {
    std::string s = path;
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\')) s.pop_back();
    return s;
}

std::string baseName(const std::string& path) {
    const std::size_t slash = lastSeparator(path);
    if (slash == std::string::npos) return path;
    return path.substr(slash + 1);
}

std::string dirName(const std::string& path) {
    const std::string s = stripTrailingSlashes(path);
    const std::size_t slash = lastSeparator(s);
    if (slash == std::string::npos) return std::string();
    if (slash == 0) return "/";
    return s.substr(0, slash);
}

bool isAbsolutePath(const std::string& path) {
    if (path.empty()) return false;
    if (path[0] == '/') return true;
    if (path.size() > 2 && path[1] == ':' && (path[2] == '/' || path[2] == '\\')) return true;
    return false;
}

std::string joinPath(const std::string& dir, const std::string& rel) {
    if (rel.empty()) return dir;
    if (isAbsolutePath(rel) || dir.empty()) return rel;
    const std::string base = stripTrailingSlashes(dir);
    if (base.empty()) return rel;
    return base + "/" + rel;
}

Project::Project() { setHistory(&ownHistory_); }

void Project::setHistory(CommandStack* stack) {
    hist_ = stack ? stack : &ownHistory_;
    timeline.setHistory(hist_);
    subtitles.setHistory(hist_);
}

void Project::clearHistory() { hist_->clear(); }

bool Project::undo() { return hist_->undo(); }
bool Project::redo() { return hist_->redo(); }

std::string Project::resolve(const std::string& source) const {
    if (source.empty()) return source;
    if (isAbsolutePath(source)) return source;
    const std::string base = dir();
    return joinPath(base, source);
}

std::vector<MissingMedia> Project::missingMedia() const {
    std::vector<MissingMedia> out;
    for (const auto& c : timeline.clips()) {
        if (c.source.empty()) continue;
        bool seen = false;
        for (auto& m : out) {
            if (m.source == c.source) {
                ++m.clipCount;
                seen = true;
                break;
            }
        }
        if (seen) continue;
        MissingMedia m;
        m.source = c.source;
        m.resolved = resolve(c.source);
        m.clipCount = 1;
        if (!fileExists(m.resolved)) out.push_back(m);
    }
    return out;
}

int Project::relink(const std::string& source, const std::string& newPath) {
    return timeline.relinkSource(source, newPath);
}

std::vector<std::string> Project::candidatesFor(const std::string& source,
                                                const std::vector<std::string>& pool) const {
    const std::string want = baseName(source);
    std::vector<std::string> out;
    for (const auto& p : pool)
        if (baseName(p) == want) out.push_back(p);
    return out;
}

int Project::relinkByBasename(const std::vector<std::string>& candidatePaths) {
    int relinked = 0;
    const std::vector<MissingMedia> missing = missingMedia();
    for (const auto& m : missing) {
        const std::vector<std::string> hits = candidatesFor(m.source, candidatePaths);
        if (hits.size() != 1) continue;
        if (relink(m.source, hits.front()) > 0) ++relinked;
    }
    return relinked;
}

json::Value Project::toJson(const std::string& baseDir) const {
    json::Value root = json::Value::object();
    root.set("format", json::Value(kFormatName));
    root.set("version", json::Value(int64_t(kFormatVersion)));
    root.set("app", json::Value("ClipForge Studio"));
    root.set("appVersion", json::Value("0.2.0"));
    root.set("name", json::Value(name));
    root.set("mediaRoot", json::Value(mediaRoot));
    root.set("playhead", json::Value(int64_t(timeline.playhead())));

    json::Value tracks = json::Value::array();
    for (const auto& t : timeline.tracks()) {
        json::Value o = json::Value::object();
        o.set("id", json::Value(int64_t(t.id)));
        o.set("kind", json::Value(kindToString(t.kind)));
        o.set("name", json::Value(t.name));
        o.set("locked", json::Value(t.locked));
        o.set("muted", json::Value(t.muted));
        o.set("visible", json::Value(t.visible));
        o.set("gain", json::Value(t.gain));
        tracks.push(std::move(o));
    }
    root.set("tracks", std::move(tracks));

    json::Value clips = json::Value::array();
    for (const auto& c : timeline.clips()) {
        json::Value o = json::Value::object();
        o.set("id", json::Value(int64_t(c.id)));
        o.set("track", json::Value(int64_t(c.track)));
        o.set("start", json::Value(int64_t(c.start)));
        o.set("in", json::Value(int64_t(c.in)));
        o.set("dur", json::Value(int64_t(c.dur)));
        o.set("source", json::Value(relativeTo(c.source, baseDir)));
        o.set("name", json::Value(c.name));
        o.set("gain", json::Value(c.gain));
        o.set("fadeIn", json::Value(int64_t(c.fadeInMs)));
        o.set("fadeOut", json::Value(int64_t(c.fadeOutMs)));
        clips.push(std::move(o));
    }
    root.set("clips", std::move(clips));

    json::Value marks = json::Value::array();
    for (int64_t m : timeline.marks()) marks.push(json::Value(int64_t(m)));
    root.set("marks", std::move(marks));

    json::Value subs = json::Value::object();
    subs.set("format", json::Value(subtitles.format() == SubtitleList::Format::Ass ? "ass" : "srt"));
    subs.set("source", json::Value(relativeTo(subtitleSource, baseDir)));
    const SrtFormat srt = subtitles.srtFormat();
    json::Value srtMeta = json::Value::object();
    srtMeta.set("bom", json::Value(srt.bom));
    srtMeta.set("eol", json::Value(srt.eol));
    subs.set("srt", std::move(srtMeta));
    json::Value cues = json::Value::array();
    for (const auto& c : subtitles.cues()) {
        json::Value o = json::Value::object();
        o.set("index", json::Value(int64_t(c.index)));
        o.set("start", json::Value(int64_t(c.start)));
        o.set("end", json::Value(int64_t(c.end)));
        o.set("text", json::Value(c.text));
        o.set("style", json::Value(c.style));
        cues.push(std::move(o));
    }
    subs.set("cues", std::move(cues));
    root.set("subtitles", std::move(subs));
    return root;
}

std::string Project::serialise(const std::string& baseDir) const {
    return toJson(baseDir).dump(2) + "\n";
}

bool Project::loadText(const std::string& data, const std::string& baseDir, std::string* error) {
    json::Value root;
    std::string parseError;
    if (!json::Value::parse(data, root, &parseError)) {
        if (error) *error = "not valid JSON: " + parseError;
        return false;
    }
    if (!root.isObject()) {
        if (error) *error = "project root is not an object";
        return false;
    }
    const json::Value& versionValue = root["version"];
    const int64_t version = versionValue.isNumber() ? versionValue.asInt() : 0;
    if (version <= 0) {
        if (error) *error = "missing version";
        return false;
    }
    if (version > kFormatVersion) {
        if (error) *error = "project version " + std::to_string(version) + " is newer than this build";
        return false;
    }

    Timeline::State state;
    state.playhead = root["playhead"].asInt(0);
    if (state.playhead < 0) state.playhead = 0;

    std::set<int> trackIds;
    if (version >= 2) {
        for (const auto& tv : root["tracks"].items()) {
            Track t;
            t.id = int(tv["id"].asInt(0));
            TrackKind kind = TrackKind::Video;
            trackKindFromName(tv["kind"].asString("video"), kind);
            t.kind = kind;
            t.name = tv["name"].asString();
            t.locked = tv["locked"].asBool(false);
            t.muted = tv["muted"].asBool(false);
            t.visible = tv["visible"].asBool(true);
            // Version 3 added audio gain; older files load at unity.
            t.gain = clampGain(tv["gain"].asDouble(1.0));
            if (t.id <= 0) continue;
            if (t.name.empty()) t.name = kindToString(kind);
            state.tracks.push_back(t);
            trackIds.insert(t.id);
        }
    }

    for (const auto& cv : root["clips"].items()) {
        Clip c;
        c.id = int(cv["id"].asInt(0));
        c.track = int(cv["track"].asInt(0));
        c.start = cv["start"].asInt(0);
        c.in = cv["in"].asInt(0);
        c.dur = cv["dur"].asInt(0);
        c.source = cv["source"].asString();
        c.name = cv["name"].asString();
        c.gain = clampGain(cv["gain"].asDouble(1.0));
        c.fadeInMs = cv["fadeIn"].asInt(0);
        c.fadeOutMs = cv["fadeOut"].asInt(0);
        if (c.fadeInMs < 0) c.fadeInMs = 0;
        if (c.fadeOutMs < 0) c.fadeOutMs = 0;
        if (c.dur > 0) {
            if (c.fadeInMs > c.dur) c.fadeInMs = c.dur;
            if (c.fadeOutMs > c.dur) c.fadeOutMs = c.dur;
            if (c.fadeInMs + c.fadeOutMs > c.dur) c.fadeOutMs = c.dur - c.fadeInMs;
        }
        if (c.id <= 0 || c.dur <= 0 || c.start < 0 || c.in < 0) continue;
        if (c.track <= 0) c.track = state.tracks.empty() ? 1 : state.tracks.front().id;
        state.clips.push_back(c);
        if (!trackIds.count(c.track)) {
            Track t;
            t.id = c.track;
            t.kind = TrackKind::Video;
            t.name = "V" + std::to_string(c.track);
            state.tracks.push_back(t);
            trackIds.insert(c.track);
        }
    }
    if (state.tracks.empty()) {
        Track t;
        t.id = 1;
        t.kind = TrackKind::Video;
        t.name = "V1";
        state.tracks.push_back(t);
    }
    for (const auto& mv : root["marks"].items()) state.marks.push_back(mv.asInt(0));

    // Ids must stay unique; keep the timeline's allocator ahead of them.
    state.nextClipId = 1;
    for (const auto& c : state.clips) state.nextClipId = std::max(state.nextClipId, c.id + 1);
    state.nextTrackId = 1;
    for (const auto& t : state.tracks) state.nextTrackId = std::max(state.nextTrackId, t.id + 1);

    std::vector<Cue> cues;
    const json::Value& subs = root["subtitles"];
    if (version >= 2 && subs.isObject()) {
        for (const auto& cv : subs["cues"].items()) {
            Cue c;
            c.index = int(cv["index"].asInt(0));
            c.start = cv["start"].asInt(0);
            c.end = cv["end"].asInt(0);
            c.text = cv["text"].asString();
            c.style = cv["style"].asString();
            if (c.end <= c.start) continue;
            cues.push_back(c);
        }
    } else if (subs.isArray()) { // version 1 stored a bare array of cues
        for (const auto& cv : subs.items()) {
            Cue c;
            c.start = cv["start"].asInt(0);
            c.end = cv["end"].asInt(0);
            c.text = cv["text"].asString();
            if (c.end <= c.start) continue;
            cues.push_back(c);
        }
    }

    // Everything below this point is committed: validate first, then swap in.
    name = root["name"].asString("Untitled");
    mediaRoot = root["mediaRoot"].asString("media");
    subtitleSource = subs["source"].asString();
    const std::string subFormat = subs["format"].asString("srt");

    timeline.restore(state);
    subtitles.reset();
    const SrtFormat srtMeta = [&]() {
        SrtFormat f;
        const json::Value& m = subs["srt"];
        if (m.isObject()) {
            f.bom = m["bom"].asBool(false);
            const std::string eol = m["eol"].asString("\n");
            f.eol = eol == "\r\n" ? "\r\n" : "\n";
            f.tailKnown = false;
        }
        return f;
    }();
    subtitles.setSrtFormat(srtMeta);

    if (subFormat == "ass") {
        std::string sidecar;
        const std::string resolvedSidecar = joinPath(baseDir, subtitleSource);
        if (!subtitleSource.empty() && readFile(resolvedSidecar, sidecar)) {
            std::string ignored;
            subtitles.loadText(sidecar, &ignored); // restores the style block
        }
        subtitles.setFormat(SubtitleList::Format::Ass);
    } else {
        subtitles.setFormat(SubtitleList::Format::Srt);
    }
    if (subs.isArray() || (subs.isObject() && subs["cues"].isArray())) subtitles.replaceAll(cues);
    clearHistory();
    return true;
}

bool Project::save(const std::string& filePath, std::string* error) {
    const std::string base = dirName(filePath);
    const std::string text = serialise(base);

    // Validate what we are about to write: a saved project is always loadable.
    {
        Project probe;
        std::string probeError;
        if (!probe.loadText(text, base, &probeError)) {
            if (error) *error = "refusing to write an unloadable project: " + probeError;
            return false;
        }
    }
    if (fileExists(filePath)) copyFile(filePath, filePath + ".bak");
    if (!writeFileAtomic(filePath, text, error)) return false;
    path = filePath;
    return true;
}

bool Project::load(const std::string& filePath, std::string* error) {
    std::string data;
    if (!readFile(filePath, data)) {
        if (error) *error = "cannot read " + filePath;
        return false;
    }
    if (!loadText(data, dirName(filePath), error)) return false;
    path = filePath;
    return true;
}

std::string Project::autosavePathFor(const std::string& projectPath) {
    return projectPath + ".autosave";
}

bool Project::writeAutosave(std::string* error) {
    if (path.empty()) {
        if (error) *error = "project has no path";
        return false;
    }
    const std::string text = serialise(dir());
    Project probe;
    std::string probeError;
    if (!probe.loadText(text, dir(), &probeError)) {
        if (error) *error = "autosave snapshot is not loadable: " + probeError;
        return false;
    }
    return writeFileAtomic(autosavePathFor(path), text, error);
}

bool Project::recover(const std::string& projectPath, Project& out, std::string* usedSource,
                      std::string* error) {
    std::string lastError;
    const std::string candidates[] = {projectPath, projectPath + ".bak",
                                      autosavePathFor(projectPath)};
    for (const std::string& candidate : candidates) {
        if (!fileExists(candidate)) continue;
        Project p;
        std::string loadError;
        if (p.load(candidate, &loadError)) {
            p.path = projectPath; // keep saving to the real project file
            out = p;
            if (usedSource) *usedSource = candidate;
            return true;
        }
        lastError = candidate + ": " + loadError;
    }
    if (error) *error = lastError.empty() ? "no project file to recover" : lastError;
    return false;
}

} // namespace cf
