#pragma once

// Project tests are a separate native library. They drive an actual game
// worker and are never compiled into a shipped game.
//
// VKE_TEST(Name, players = 2) runs the same body in one process per player,
// and run() moves all of them forward together. Whoever ends first plays on
// until everyone has. Players connect without real sockets: the PIN is always
// 123456 and every address leads to player 0.
#include "Network.hpp"
#include "Script.hpp"

#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace vke {
namespace detail {
struct TestDriver {
    virtual ~TestDriver() = default;
    virtual void load(const std::string&) = 0;
    virtual void set(const std::string&, float, bool pulse) = 0;
    virtual void moveMouse(float dx, float dy) = 0;
    virtual void run(float seconds) = 0;
    virtual void shot(const std::string&) = 0;
    virtual float time() const = 0;
    virtual int player() const = 0;
    virtual Application& app() = 0;
    virtual Scene& scene() = 0;
    virtual Input& input() = 0;
    virtual Session& session() = 0;
    virtual Network& network() = 0;
    virtual void disconnect(bool announce) = 0;
    virtual void frameRate(int fps) = 0;
};
struct TestDesc {
    const char* name;
    int players;
    void (*invoke)(TestDriver&);
    const char* file;
    int line;
};
__attribute__((visibility("hidden"))) inline std::vector<TestDesc>& localTests() {
    static std::vector<TestDesc> tests;
    return tests;
}
struct RegisterTest {
    explicit RegisterTest(TestDesc desc) { localTests().push_back(desc); }
};
} // namespace detail

class Test {
public:
    explicit Test(detail::TestDriver& driver) : driver_(driver) {}
    void load(const std::string& path = {}) { driver_.load(path); }
    void hold(const std::string& action, float value = 1) { driver_.set(action, value, false); }
    void press(const std::string& action) { driver_.set(action, 1, true); }
    void release(const std::string& action) { driver_.set(action, 0, false); }
    void moveMouse(float dx, float dy) { driver_.moveMouse(dx, dy); }
    void frameRate(int fps) { driver_.frameRate(fps); }
    void run(float seconds) { driver_.run(seconds); }
    void shot(const std::string& name) { driver_.shot(name); }
    void expect(bool ok, const std::string& reason) {
        if (ok) return;
        std::string text = reason + " (at " + std::to_string(time()) + " s";
        for (const auto& name : asked_)
            if (auto* e = scene().findByName(name)) {
                const auto p = e->worldPosition();
                text += ", " + name + " at " + std::to_string(p.x) + " " + std::to_string(p.y) + " " + std::to_string(p.z);
            } else text += ", " + name + " is gone";
        throw std::runtime_error(text + ")");
    }
    Entity& entity(const std::string& name) {
        asked_.insert(name);
        if (auto* e = scene().findByName(name)) return *e;
        throw std::runtime_error("Missing entity " + name);
    }
    Scene& scene() { return driver_.scene(); }
    Application& app() { return driver_.app(); }
    Input& input() { return driver_.input(); }
    Session& session() { return driver_.session(); } // values that scripts share
    Network& network() { return driver_.network(); }
    int player() const { return driver_.player(); } // zero-based
    float time() const { return driver_.time(); }
    // Without notice, the connection just goes dead, as if the cable was pulled.
    void disconnect(bool announce = true) { driver_.disconnect(announce); }
private:
    detail::TestDriver& driver_;
    std::set<std::string> asked_; // reported when an expectation fails
};
} // namespace vke

#define VKE_TEST(NAME, ...)                                                          \
    namespace {                                                                      \
    struct VkeTest_##NAME : ::vke::Test {                                             \
        using ::vke::Test::Test;                                                     \
        void body();                                                                 \
    };                                                                               \
    const ::vke::detail::RegisterTest register_##NAME({                               \
        #NAME, [] { int players = 1; __VA_ARGS__; return players; }(),                \
        [](::vke::detail::TestDriver& driver) { VkeTest_##NAME(driver).body(); },     \
        __FILE__, __LINE__});                                                        \
    }                                                                                \
    void VkeTest_##NAME::body()

#ifdef VKE_TEST_BUILD
extern "C" __attribute__((weak, visibility("default"))) const vke::detail::TestDesc*
vkeGetTests(size_t* count) {
    auto& tests = vke::detail::localTests();
    *count = tests.size();
    return tests.data();
}
#endif
