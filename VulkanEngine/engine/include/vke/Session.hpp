#pragma once

#include "Trace.hpp"

#include <glm/vec3.hpp>

#include <string>
#include <type_traits>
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
        const auto it = values_.find(key);
        if (it == values_.end()) return fallback;
        return std::visit([&](const auto& value) -> T {
            using Stored = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Stored, T>) return value;
            else if constexpr (std::is_arithmetic_v<Stored> && std::is_arithmetic_v<T>) return static_cast<T>(value);
            else {
                warn("session value " + key + " is asked for with another type than it was stored with");
                return fallback;
            }
        }, it->second);
    }

    bool contains(const std::string& key) const { return values_.contains(key); }
    void erase(const std::string& key) { values_.erase(key); }
    void clear() { values_.clear(); }

private:
    std::unordered_map<std::string, Value> values_;
};

} // namespace vke
