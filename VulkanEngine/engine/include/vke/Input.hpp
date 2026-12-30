#pragma once

#include <glm/vec2.hpp>

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vke {

class Window;

// A named input such as "jump" or "move_x", so that games ask for what the
// player wants instead of for keys. Bindings are key, mouse and gamepad names
// (Input::bindings lists them). An axis has negative bindings as well.
struct InputAction {
    std::string name;
    std::vector<std::string> positive, negative;
};

class Input {
public:
    // move_x, move_y, jump and fire, on keyboard, mouse and gamepad.
    static std::vector<InputAction> defaults();
    static const std::vector<std::string>& bindings();

    static std::string bindingName(int code, bool mouse = false);
    // Evaluate the current bindings without a device or a window.
    void sample(const std::function<float(const std::string&)>& binding);

    void setActions(std::vector<InputAction> actions);
    const std::vector<InputAction>& actions() const { return actions_; }

    float axis(const std::string& action) const; // -1 to 1, analog for sticks
    bool held(const std::string& action) const;
    // True once per press. Inside onFixedUpdate a press waits for the next
    // fixed step, so it is neither missed nor seen twice at any frame rate.
    bool pressed(const std::string& action) const;
    bool released(const std::string& action) const;
    // Pixels right and down. Like a press, movement lasts one fixed step.
    glm::vec2 mouseDelta() const { return fixed_ ? fixedMouseDelta_ : mouseDelta_; }

    // ---- engine side -------------------------------------------------------
    void poll(const Window& window); // once per frame, by Application
    void resetMouse(const Window& window);
    void beginFixed() { fixed_ = true; }
    void endFixed();
    void reset(); // forgets presses, for a fresh start of the game
    // Replaces the devices, for tests and replays: binding -> 0 to 1.
    std::function<float(const std::string& binding)> source;

private:
    struct State {
        float value = 0;
        bool held = false, pressed = false, released = false;
        bool fixedPressed = false, fixedReleased = false; // since the last fixed step
    };
    const State& state(const std::string& action) const;

    std::vector<InputAction> actions_ = defaults();
    std::unordered_map<std::string, State> states_;
    bool fixed_ = false;
    glm::dvec2 lastMouse_{0};
    glm::vec2 mouseDelta_{0}, fixedMouseDelta_{0};
    bool haveMouse_ = false, captured_ = false;
};

} // namespace vke
