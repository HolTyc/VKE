#pragma once

#include <glm/vec3.hpp>

#include <string>
#include <unordered_map>
#include <utility>
#include <variant>

namespace vke {

// Per-run state for levels of one game. No pointers or entity handles survive
// a scene change. A new play session always starts empty.
class Session {
public:
    using Value = std::variant<int, float, bool, glm::vec3, std::string>;

    void set(const std::string& key, Value value) { values_.insert_or_assign(key, std::move(value)); }
    template <class T>
    T get(const std::string& key, T fallback = {}) const {
        if (auto it = values_.find(key); it != values_.end())
            if (const T* value = std::get_if<T>(&it->second)) return *value;
        return fallback;
    }

    bool contains(const std::string& key) const { return values_.contains(key); }
    void erase(const std::string& key) { values_.erase(key); }
    void clear() { values_.clear(); }

private:
    std::unordered_map<std::string, Value> values_;
};

} // namespace vke
