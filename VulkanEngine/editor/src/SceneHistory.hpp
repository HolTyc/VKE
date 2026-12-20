#pragma once

#include <cstddef>
#include <deque>
#include <string>
#include <utility>

// Store the same representation as Play/Stop, never live script or GPU objects.
// Selection uses the order in the scene file since a reload creates fresh IDs.
class SceneHistory {
public:
    struct Entry {
        std::string json;
        int selection = -1;
    };

    void reset(Entry first) {
        entries_.clear();
        cursor_ = 0;
        saved_ = first.json;
        dirty_ = false;
        bytes_ = first.json.size();
        entries_.push_back(std::move(first));
    }

    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ + 1 < entries_.size(); }
    const Entry& current() const { return entries_[cursor_]; }
    void select(int selection) { entries_[cursor_].selection = selection; }
    void markSaved() {
        saved_ = current().json;
        dirty_ = false;
    }
    bool dirty() const { return dirty_; }

    void commit(Entry next) {
        if (next.json == current().json) {
            select(next.selection);
            return;
        }
        while (canRedo()) {
            bytes_ -= entries_.back().json.size();
            entries_.pop_back();
        }
        dirty_ = next.json != saved_;
        bytes_ += next.json.size();
        entries_.push_back(std::move(next));
        ++cursor_;
        while (cursor_ && (entries_.size() > 65 || bytes_ > 32u * 1024 * 1024)) {
            bytes_ -= entries_.front().json.size();
            entries_.pop_front();
            --cursor_;
        }
    }

    const Entry& target(bool redo) const { return entries_[redo ? cursor_ + 1 : cursor_ - 1]; }
    void advance(bool redo) {
        cursor_ = redo ? cursor_ + 1 : cursor_ - 1;
        dirty_ = current().json != saved_;
    }

private:
    std::deque<Entry> entries_;
    std::size_t cursor_ = 0, bytes_ = 0;
    std::string saved_;
    bool dirty_ = false;
};
