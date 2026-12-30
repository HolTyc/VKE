#include "vke/Trace.hpp"

#include <cstdio>
#include <random>
#include <utility>

namespace vke {
namespace {
std::mt19937_64 generator() {
    std::random_device device;
    std::seed_seq seed{device(), device(), device(), device()};
    return std::mt19937_64(seed);
}

thread_local auto gameplay = generator();
thread_local auto ids = generator();
thread_local TraceSink sink;
} // namespace

void setSeed(uint64_t seed) {
    gameplay.seed(seed);
    ids.seed(seed);
}

float random() {
    // Use exactly the representable mantissa bits on every standard library.
    return static_cast<float>(gameplay() >> 40) / 16777216.0f;
}

uint64_t detail::nextUuid() {
    uint64_t id;
    do id = ids(); while (!id);
    return id;
}

void setTraceSink(TraceSink target) { sink = std::move(target); }

void trace(std::string_view kind, std::string_view message, const Entity* actor, const Entity* other) {
    if (sink) sink(kind, message, actor, other);
}

void log(std::string_view message) {
    if (sink) trace("log", message);
    else std::fprintf(stderr, "[vke] %.*s\n", int(message.size()), message.data());
}

void warn(std::string_view message) {
    if (sink) trace("warning", message);
    else std::fprintf(stderr, "[vke] warning: %.*s\n", int(message.size()), message.data());
}

void detail::reportError(std::string_view message, const Entity* actor) {
    if (sink) trace("error", message, actor);
    else std::fprintf(stderr, "[vke] error: %.*s\n", int(message.size()), message.data());
}
} // namespace vke

namespace vke::detail {
thread_local HookObserver observeHook = nullptr;
static thread_local Hook active{};

ScriptCall::ScriptCall(const char* type, const char* hook, const Entity* actor, const char* file, int line) {
    if (!observeHook) return;
    previous_ = active;
    active = {type, hook, actor, file, line};
    observeHook(active);
}
ScriptCall::~ScriptCall() {
    if (!observeHook) return;
    active = previous_;
    observeHook(active);
}
} // namespace vke::detail
