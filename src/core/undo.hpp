#pragma once
// ClipForge Studio - command stack (engine 0.2)
//
// One CommandStack holds a bounded history of reversible edits. Each entry
// carries a label (shown in the UI), an undo closure and a redo closure. The
// timeline and the subtitle list both push onto a stack through the same
// helper, and a project can make them share one history by calling
// setHistory(&stack) on both.
#include <cstddef>
#include <deque>
#include <functional>
#include <string>

namespace cf {

class CommandStack {
public:
    struct Entry {
        std::string label;
        std::function<void()> undo;
        std::function<void()> redo;
    };

    explicit CommandStack(std::size_t limit = 200) : limit_(limit == 0 ? 1 : limit) {}

    void setLimit(std::size_t limit) {
        limit_ = limit == 0 ? 1 : limit;
        while (undo_.size() > limit_) undo_.pop_front();
    }
    std::size_t limit() const { return limit_; }

    void push(std::string label, std::function<void()> undoFn, std::function<void()> redoFn) {
        undo_.push_back(Entry{std::move(label), std::move(undoFn), std::move(redoFn)});
        while (undo_.size() > limit_) undo_.pop_front();
        redo_.clear();
    }

    bool undo() {
        if (undo_.empty()) return false;
        Entry e = std::move(undo_.back());
        undo_.pop_back();
        if (e.undo) e.undo();
        redo_.push_back(std::move(e));
        return true;
    }

    bool redo() {
        if (redo_.empty()) return false;
        Entry e = std::move(redo_.back());
        redo_.pop_back();
        if (e.redo) e.redo();
        undo_.push_back(std::move(e));
        return true;
    }

    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    std::size_t undoDepth() const { return undo_.size(); }
    std::size_t redoDepth() const { return redo_.size(); }
    std::string undoLabel() const { return undo_.empty() ? std::string() : undo_.back().label; }
    std::string redoLabel() const { return redo_.empty() ? std::string() : redo_.back().label; }

    void clear() {
        undo_.clear();
        redo_.clear();
    }

private:
    std::size_t limit_;
    std::deque<Entry> undo_;
    std::deque<Entry> redo_;
};

} // namespace cf
