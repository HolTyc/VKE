#pragma once

#include <cstdint>
#include <functional>
#include <string_view>

namespace vke {
class Entity;

// Seeded independently of UUIDs. Runs without an explicit seed use system entropy.
float random(); // uniform [0, 1)
void setSeed(uint64_t seed);
void log(std::string_view message);
void warn(std::string_view message);

// A synchronous observer for editor and test tools. Pointers are valid only until
// the callback returns. No recording or allocation is required in a game.
using TraceSink = std::function<void(std::string_view kind, std::string_view message,
                                     const Entity* actor, const Entity* other)>;
void setTraceSink(TraceSink sink);
void trace(std::string_view kind, std::string_view message, const Entity* actor = nullptr,
           const Entity* other = nullptr);

namespace detail {
uint64_t nextUuid();
// An exception from game code: kind "error" for observers, otherwise printed.
void reportError(std::string_view message, const Entity* actor = nullptr);
}
} // namespace vke

namespace vke::detail {
// Record the currently executing script when running under a game worker.
// The observer can be absent, including in packaged games.
struct Hook {
    const char* script;
    const char* hook;
    const Entity* actor;
    const char* file;
    int line;
};
using HookObserver = void (*)(const Hook&);
extern thread_local HookObserver observeHook;
class ScriptCall {
public:
    ScriptCall(const char* type, const char* hook, const Entity* actor,
               const char* file = nullptr, int line = 0);
    ~ScriptCall();
    ScriptCall(const ScriptCall&) = delete;
private:
    Hook previous_{};
};
} // namespace vke::detail
