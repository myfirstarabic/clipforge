#include "timeline.hpp"

#include <algorithm>
#include <cstdlib>

namespace cf {

const char* trackKindName(TrackKind k) {
    switch (k) {
        case TrackKind::Video: return "video";
        case TrackKind::Audio: return "audio";
        case TrackKind::Subtitle: return "subtitle";
    }
    return "video";
}

bool trackKindFromName(const std::string& name, TrackKind& out) {
    if (name == "video" || name == "Video" || name == "V") { out = TrackKind::Video; return true; }
    if (name == "audio" || name == "Audio" || name == "A") { out = TrackKind::Audio; return true; }
    if (name == "subtitle" || name == "Subtitle" || name == "subs" || name == "S") {
        out = TrackKind::Subtitle;
        return true;
    }
    return false;
}

Timeline::Timeline() { reset(); }

void Timeline::reset() {
    tracks_.clear();
    clips_.clear();
    marks_.clear();
    playhead_ = 0;
    nextTrackId_ = 1;
    nextClipId_ = 1;
    tracks_.push_back(Track{freeTrackId(), TrackKind::Video, "V1", false, false, true});
    hist_->clear();
}

void Timeline::setHistory(CommandStack* stack) { hist_ = stack ? stack : &privateHistory_; }

bool Timeline::apply(const std::string& label, const std::function<bool()>& body) {
    State before = state();
    if (!body()) return false;
    State after = state();
    hist_->push(label, [this, before]() { restore(before); }, [this, after]() { restore(after); });
    return true;
}

int Timeline::freeTrackId() { return nextTrackId_++; }

int Timeline::freeClipId() {
    for (;;) {
        int id = nextClipId_++;
        bool used = false;
        for (const auto& c : clips_)
            if (c.id == id) { used = true; break; }
        if (!used) return id;
    }
}

const Track* Timeline::track(int trackId) const {
    for (const auto& t : tracks_)
        if (t.id == trackId) return &t;
    return nullptr;
}

int Timeline::trackIndex(int trackId) const {
    for (std::size_t i = 0; i < tracks_.size(); ++i)
        if (tracks_[i].id == trackId) return int(i);
    return -1;
}

int Timeline::addTrack(TrackKind kind, const std::string& name) {
    int id = 0;
    apply("add track", [&]() {
        std::string label = name;
        if (label.empty()) {
            int n = 0;
            for (const auto& t : tracks_)
                if (t.kind == kind) ++n;
            const char prefix = kind == TrackKind::Video ? 'V' : (kind == TrackKind::Audio ? 'A' : 'S');
            label = std::string(1, prefix) + std::to_string(n + 1);
        }
        Track t;
        t.id = freeTrackId();
        t.kind = kind;
        t.name = label;
        tracks_.push_back(t);
        id = t.id;
        return true;
    });
    return id;
}

bool Timeline::removeTrack(int trackId) {
    return apply("remove track", [&]() {
        int idx = trackIndex(trackId);
        if (idx < 0 || tracks_.size() <= 1) return false;
        tracks_.erase(tracks_.begin() + idx);
        clips_.erase(std::remove_if(clips_.begin(), clips_.end(),
                                    [trackId](const Clip& c) { return c.track == trackId; }),
                     clips_.end());
        return true;
    });
}

bool Timeline::renameTrack(int trackId, const std::string& name) {
    return apply("rename track", [&]() {
        int idx = trackIndex(trackId);
        if (idx < 0 || name.empty()) return false;
        tracks_[std::size_t(idx)].name = name;
        return true;
    });
}

bool Timeline::setTrackLocked(int trackId, bool locked) {
    return apply("lock track", [&]() {
        int idx = trackIndex(trackId);
        if (idx < 0 || tracks_[std::size_t(idx)].locked == locked) return false;
        tracks_[std::size_t(idx)].locked = locked;
        return true;
    });
}

bool Timeline::setTrackMuted(int trackId, bool muted) {
    return apply("mute track", [&]() {
        int idx = trackIndex(trackId);
        if (idx < 0 || tracks_[std::size_t(idx)].muted == muted) return false;
        tracks_[std::size_t(idx)].muted = muted;
        return true;
    });
}

bool Timeline::setTrackVisible(int trackId, bool visible) {
    return apply("toggle track visibility", [&]() {
        int idx = trackIndex(trackId);
        if (idx < 0 || tracks_[std::size_t(idx)].visible == visible) return false;
        tracks_[std::size_t(idx)].visible = visible;
        return true;
    });
}

const Clip* Timeline::clip(int clipId) const {
    for (const auto& c : clips_)
        if (c.id == clipId) return &c;
    return nullptr;
}

bool Timeline::isFree(int trackId, int64_t start, int64_t dur, int ignoreClipId) const {
    if (dur <= 0) return false;
    const int64_t end = start + dur;
    for (const auto& c : clips_) {
        if (c.track != trackId || c.id == ignoreClipId) continue;
        if (start < c.end() && c.start < end) return false;
    }
    return true;
}

int Timeline::addClip(int trackId, const std::string& source, int64_t start, int64_t in, int64_t dur,
                      const std::string& name) {
    int created = 0;
    apply("add clip", [&]() {
        if (!track(trackId) || dur <= 0 || in < 0 || start < 0) return false;
        if (!isFree(trackId, start, dur, 0)) return false;
        Clip c;
        c.id = freeClipId();
        c.track = trackId;
        c.start = start;
        c.in = in;
        c.dur = dur;
        c.source = source;
        c.name = name;
        clips_.push_back(c);
        created = c.id;
        return true;
    });
    return created;
}

int Timeline::appendClip(int trackId, const std::string& source, int64_t dur, const std::string& name) {
    if (dur <= 0) return 0;
    return addClip(trackId, source, endOfTrack(trackId), 0, dur, name);
}

bool Timeline::removeClip(int clipId) {
    return apply("remove clip", [&]() {
        for (std::size_t i = 0; i < clips_.size(); ++i) {
            if (clips_[i].id == clipId) {
                clips_.erase(clips_.begin() + long(i));
                return true;
            }
        }
        return false;
    });
}

bool Timeline::rippleDelete(int clipId) {
    return apply("ripple delete", [&]() {
        int idx = -1;
        for (std::size_t i = 0; i < clips_.size(); ++i)
            if (clips_[i].id == clipId) { idx = int(i); break; }
        if (idx < 0) return false;
        const Clip gone = clips_[std::size_t(idx)];
        clips_.erase(clips_.begin() + idx);
        for (auto& c : clips_) {
            if (c.track != gone.track) continue;
            if (c.start >= gone.start) {
                c.start -= gone.dur;
                if (c.start < 0) c.start = 0;
            }
        }
        return true;
    });
}

bool Timeline::moveClip(int clipId, int64_t newStart) {
    return apply("move clip", [&]() {
        if (newStart < 0) return false;
        for (auto& c : clips_) {
            if (c.id != clipId) continue;
            if (c.start == newStart) return false;
            if (!isFree(c.track, newStart, c.dur, clipId)) return false;
            c.start = newStart;
            return true;
        }
        return false;
    });
}

bool Timeline::moveClipToTrack(int clipId, int newTrackId, int64_t newStart) {
    return apply("move clip to track", [&]() {
        if (newStart < 0 || !track(newTrackId)) return false;
        for (auto& c : clips_) {
            if (c.id != clipId) continue;
            if (c.track == newTrackId && c.start == newStart) return false;
            if (!isFree(newTrackId, newStart, c.dur, clipId)) return false;
            c.track = newTrackId;
            c.start = newStart;
            return true;
        }
        return false;
    });
}

bool Timeline::trim(int clipId, int64_t newStart, int64_t newIn, int64_t newDur) {
    return apply("trim clip", [&]() {
        if (newStart < 0 || newIn < 0 || newDur <= 0) return false;
        for (auto& c : clips_) {
            if (c.id != clipId) continue;
            if (!isFree(c.track, newStart, newDur, clipId)) return false;
            c.start = newStart;
            c.in = newIn;
            c.dur = newDur;
            return true;
        }
        return false;
    });
}

bool Timeline::trimStart(int clipId, int64_t newStart) {
    return apply("trim clip start", [&]() {
        if (newStart < 0) return false;
        for (auto& c : clips_) {
            if (c.id != clipId) continue;
            const int64_t delta = newStart - c.start;
            if (delta == 0) return false;
            const int64_t newIn = c.in + delta;
            const int64_t newDur = c.dur - delta;
            if (newIn < 0 || newDur <= 0) return false;
            if (!isFree(c.track, newStart, newDur, clipId)) return false;
            c.start = newStart;
            c.in = newIn;
            c.dur = newDur;
            return true;
        }
        return false;
    });
}

bool Timeline::trimEnd(int clipId, int64_t newEnd) {
    return apply("trim clip end", [&]() {
        for (auto& c : clips_) {
            if (c.id != clipId) continue;
            const int64_t newDur = newEnd - c.start;
            if (newDur <= 0 || newDur == c.dur) return false;
            if (!isFree(c.track, c.start, newDur, clipId)) return false;
            c.dur = newDur;
            return true;
        }
        return false;
    });
}

bool Timeline::splitNoHistory(int clipId, int64_t at, int* newId) {
    for (std::size_t i = 0; i < clips_.size(); ++i) {
        if (clips_[i].id != clipId) continue;
        Clip& left = clips_[i];
        if (at <= left.start || at >= left.end()) return false;
        const int64_t leftDur = at - left.start;
        Clip right = left;
        right.id = freeClipId();
        right.start = at;
        right.in = left.in + leftDur;
        right.dur = left.dur - leftDur;
        if (!isFree(right.track, right.start, right.dur, left.id)) {
            // roll the id back is harmless: freeClipId never reuses an id
            return false;
        }
        left.dur = leftDur;
        clips_.insert(clips_.begin() + long(i) + 1, right);
        if (newId) *newId = right.id;
        return true;
    }
    return false;
}

int Timeline::splitClip(int clipId, int64_t at) {
    int created = 0;
    apply("split clip", [&]() { return splitNoHistory(clipId, at, &created); });
    return created;
}

int Timeline::splitAt(int64_t at) {
    int count = 0;
    apply("split at playhead", [&]() {
        std::vector<int> ids;
        for (const auto& c : clips_) {
            const Track* t = track(c.track);
            if (t && t->locked) continue;
            if (at > c.start && at < c.end()) ids.push_back(c.id);
        }
        for (int id : ids)
            if (splitNoHistory(id, at, nullptr)) ++count;
        return count > 0;
    });
    return count;
}

int Timeline::splitAtPlayhead() { return splitAt(playhead_); }

bool Timeline::setClipSource(int clipId, const std::string& source) {
    return apply("relink clip", [&]() {
        for (auto& c : clips_) {
            if (c.id != clipId) continue;
            if (c.source == source) return false;
            c.source = source;
            return true;
        }
        return false;
    });
}

int Timeline::relinkSource(const std::string& from, const std::string& to) {
    int changed = 0;
    apply("relink media", [&]() {
        for (auto& c : clips_) {
            if (c.source != from) continue;
            c.source = to;
            ++changed;
        }
        return changed > 0;
    });
    return changed;
}

bool Timeline::setClipGain(int clipId, double gain) {
    return apply("set clip gain", [&]() {
        for (auto& c : clips_) {
            if (c.id != clipId) continue;
            const double wanted = gain < 0.0 ? 0.0 : (gain > 4.0 ? 4.0 : gain);
            if (c.gain == wanted) return false;
            c.gain = wanted;
            return true;
        }
        return false;
    });
}

bool Timeline::setClipFades(int clipId, int64_t fadeInMs, int64_t fadeOutMs) {
    return apply("set clip fades", [&]() {
        for (auto& c : clips_) {
            if (c.id != clipId) continue;
            int64_t in = fadeInMs < 0 ? 0 : fadeInMs;
            int64_t out = fadeOutMs < 0 ? 0 : fadeOutMs;
            if (in > c.dur) in = c.dur;
            if (out > c.dur) out = c.dur;
            // The two ramps may meet but never overlap: the later one gives way.
            if (in + out > c.dur) out = c.dur - in;
            if (c.fadeInMs == in && c.fadeOutMs == out) return false;
            c.fadeInMs = in;
            c.fadeOutMs = out;
            return true;
        }
        return false;
    });
}

bool Timeline::setTrackGain(int trackId, double gain) {
    return apply("set track gain", [&]() {
        for (auto& t : tracks_) {
            if (t.id != trackId) continue;
            const double wanted = gain < 0.0 ? 0.0 : (gain > 4.0 ? 4.0 : gain);
            if (t.gain == wanted) return false;
            t.gain = wanted;
            return true;
        }
        return false;
    });
}

double clipGainAt(const Clip& clip, int64_t tMs) {
    if (tMs < clip.start || tMs >= clip.end()) return 0.0;
    double gain = clip.gain;
    const int64_t into = tMs - clip.start;
    const int64_t left = clip.end() - tMs;
    if (clip.fadeInMs > 0 && into < clip.fadeInMs)
        gain *= double(into) / double(clip.fadeInMs);
    if (clip.fadeOutMs > 0 && left < clip.fadeOutMs)
        gain *= double(left) / double(clip.fadeOutMs);
    return gain;
}

bool Timeline::setClipName(int clipId, const std::string& name) {
    return apply("rename clip", [&]() {
        for (auto& c : clips_) {
            if (c.id != clipId) continue;
            if (c.name == name) return false;
            c.name = name;
            return true;
        }
        return false;
    });
}

bool Timeline::setPlayhead(int64_t t) {
    return apply("move playhead", [&]() {
        if (t < 0 || t == playhead_) return false;
        playhead_ = t;
        return true;
    });
}

bool Timeline::addMark(int64_t t) {
    return apply("add mark", [&]() {
        if (t < 0) return false;
        if (std::find(marks_.begin(), marks_.end(), t) != marks_.end()) return false;
        marks_.push_back(t);
        std::sort(marks_.begin(), marks_.end());
        return true;
    });
}

bool Timeline::removeMark(int64_t t) {
    return apply("remove mark", [&]() {
        auto it = std::find(marks_.begin(), marks_.end(), t);
        if (it == marks_.end()) return false;
        marks_.erase(it);
        return true;
    });
}

std::vector<int64_t> Timeline::snapPoints() const {
    std::vector<int64_t> pts;
    pts.reserve(clips_.size() * 2 + marks_.size() + 2);
    pts.push_back(0);
    pts.push_back(playhead_);
    for (int64_t m : marks_) pts.push_back(m);
    for (const auto& c : clips_) {
        pts.push_back(c.start);
        pts.push_back(c.end());
    }
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
    return pts;
}

int64_t Timeline::snap(int64_t t, const SnapOptions& opts) const {
    if (!opts.enabled) return t;
    int64_t best = t;
    int64_t bestDist = opts.threshold + 1;
    auto consider = [&](int64_t candidate) {
        const int64_t d = candidate > t ? candidate - t : t - candidate;
        if (d <= opts.threshold && d < bestDist) {
            bestDist = d;
            best = candidate;
        }
    };
    if (opts.toZero) consider(0);
    if (opts.toPlayhead) consider(playhead_);
    if (opts.toMarks)
        for (int64_t m : marks_) consider(m);
    if (opts.toClipEdges)
        for (const auto& c : clips_) {
            consider(c.start);
            consider(c.end());
        }
    return best;
}

int64_t Timeline::duration() const {
    int64_t d = 0;
    for (const auto& c : clips_) d = std::max(d, c.end());
    return d;
}

int64_t Timeline::endOfTrack(int trackId) const {
    int64_t d = 0;
    for (const auto& c : clips_)
        if (c.track == trackId) d = std::max(d, c.end());
    return d;
}

const Clip* Timeline::clipAt(int trackId, int64_t t) const {
    for (const auto& c : clips_)
        if (c.track == trackId && t >= c.start && t < c.end()) return &c;
    return nullptr;
}

std::vector<const Clip*> Timeline::visibleAt(int64_t t) const {
    std::vector<const Clip*> out;
    for (const auto& tr : tracks_) {
        if (!tr.visible) continue;
        for (const auto& c : clips_)
            if (c.track == tr.id && t >= c.start && t < c.end()) out.push_back(&c);
    }
    return out;
}

std::vector<const Clip*> Timeline::clipsOnTrack(int trackId) const {
    std::vector<const Clip*> out;
    for (const auto& c : clips_)
        if (c.track == trackId) out.push_back(&c);
    std::sort(out.begin(), out.end(),
              [](const Clip* a, const Clip* b) { return a->start < b->start; });
    return out;
}

std::vector<Overlap> Timeline::findOverlaps() const {
    std::vector<Overlap> out;
    for (const auto& tr : tracks_) {
        std::vector<const Clip*> list = clipsOnTrack(tr.id);
        for (std::size_t i = 0; i < list.size(); ++i) {
            for (std::size_t j = i + 1; j < list.size(); ++j) {
                if (list[j]->start >= list[i]->end()) break;
                Overlap o;
                o.a = std::min(list[i]->id, list[j]->id);
                o.b = std::max(list[i]->id, list[j]->id);
                out.push_back(o);
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Overlap& x, const Overlap& y) {
        return x.a != y.a ? x.a < y.a : x.b < y.b;
    });
    return out;
}

std::vector<std::pair<int64_t, int64_t>> Timeline::gaps(int trackId) const {
    std::vector<std::pair<int64_t, int64_t>> out;
    std::vector<const Clip*> list = clipsOnTrack(trackId);
    for (std::size_t i = 0; i + 1 < list.size(); ++i) {
        if (list[i + 1]->start > list[i]->end())
            out.push_back({list[i]->end(), list[i + 1]->start});
    }
    return out;
}

bool Timeline::undo() { return hist_->undo(); }
bool Timeline::redo() { return hist_->redo(); }
void Timeline::clearHistory() { hist_->clear(); }

Timeline::State Timeline::state() const {
    State s;
    s.tracks = tracks_;
    s.clips = clips_;
    s.marks = marks_;
    s.playhead = playhead_;
    s.nextTrackId = nextTrackId_;
    s.nextClipId = nextClipId_;
    return s;
}

void Timeline::restore(const State& s) {
    tracks_ = s.tracks;
    clips_ = s.clips;
    marks_ = s.marks;
    playhead_ = s.playhead;
    nextTrackId_ = s.nextTrackId;
    nextClipId_ = s.nextClipId;
}

} // namespace cf
