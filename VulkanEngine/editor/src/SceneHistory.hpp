#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

// Store the same representation as Play/Stop, never live script or GPU objects.
// Selection uses persistent ids since a reload creates fresh session ids.
class SceneHistory {
public:
    struct Entry {
        std::string json;
        std::vector<uint64_t> selection;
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
    const std::string& saved() const { return saved_; }
    void select(std::vector<uint64_t> selection) { entries_[cursor_].selection = std::move(selection); }
    void markSaved() {
        saved_ = current().json;
        dirty_ = false;
    }
    bool dirty() const { return dirty_; }

    void commit(Entry next) {
        if (next.json == current().json) {
            select(std::move(next.selection));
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

    // Applies the same change to every step, such as a renamed file. Undo then
    // still works and the saved state stays the saved state.
    template <typename Rewrite>
    void rewrite(Rewrite&& change) {
        bytes_ = 0;
        for (Entry& entry : entries_) {
            entry.json = change(entry.json);
            bytes_ += entry.json.size();
        }
        saved_ = change(saved_);
        dirty_ = current().json != saved_;
    }

    // Rebase each local undo/redo step onto an independently edited file.
    // The disk can differ from every local entry (e.g. a locked entity).
    template <typename Rewrite>
    void rebase(std::string saved, Rewrite&& change) {
        std::deque<Entry> next = entries_;
        std::size_t bytes = 0;
        for (auto& entry : next) {
            entry.json = change(entry.json);
            bytes += entry.json.size();
        }
        entries_.swap(next);
        bytes_ = bytes;
        saved_ = std::move(saved);
        dirty_ = current().json != saved_;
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
