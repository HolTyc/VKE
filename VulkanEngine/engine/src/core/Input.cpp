#include "vke/Input.hpp"

#include "vke/Window.hpp"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>

namespace vke {

namespace {

constexpr float deadZone = .2f, heldAbove = .5f;

struct Binding {
    enum class Device { Key, Mouse, PadButton, PadAxis } device;
    int code;
    float sign = 1;
};

const std::vector<std::pair<std::string, Binding>>& table() {
    using D = Binding::Device;
    static const auto all = [] {
        std::vector<std::pair<std::string, Binding>> t;
        for (char c = 'A'; c <= 'Z'; ++c) t.push_back({std::string(1, c), {D::Key, GLFW_KEY_A + (c - 'A')}});
        for (char c = '0'; c <= '9'; ++c) t.push_back({std::string(1, c), {D::Key, GLFW_KEY_0 + (c - '0')}});
        for (int i = 1; i <= 12; ++i) t.push_back({"F" + std::to_string(i), {D::Key, GLFW_KEY_F1 + i - 1}});
        for (auto [name, key] : std::initializer_list<std::pair<const char*, int>>{
                 {"Space", GLFW_KEY_SPACE}, {"Enter", GLFW_KEY_ENTER}, {"Escape", GLFW_KEY_ESCAPE},
                 {"Tab", GLFW_KEY_TAB}, {"Backspace", GLFW_KEY_BACKSPACE}, {"Delete", GLFW_KEY_DELETE},
                 {"Left", GLFW_KEY_LEFT}, {"Right", GLFW_KEY_RIGHT}, {"Up", GLFW_KEY_UP}, {"Down", GLFW_KEY_DOWN},
                 {"LeftShift", GLFW_KEY_LEFT_SHIFT}, {"RightShift", GLFW_KEY_RIGHT_SHIFT},
                 {"LeftControl", GLFW_KEY_LEFT_CONTROL}, {"RightControl", GLFW_KEY_RIGHT_CONTROL},
                 {"LeftAlt", GLFW_KEY_LEFT_ALT}, {"RightAlt", GLFW_KEY_RIGHT_ALT},
                 {"Comma", GLFW_KEY_COMMA}, {"Period", GLFW_KEY_PERIOD}, {"Slash", GLFW_KEY_SLASH},
                 {"Minus", GLFW_KEY_MINUS}})
            t.push_back({name, {D::Key, key}});
        for (auto [name, button] : std::initializer_list<std::pair<const char*, int>>{
                 {"MouseLeft", GLFW_MOUSE_BUTTON_LEFT}, {"MouseRight", GLFW_MOUSE_BUTTON_RIGHT},
                 {"MouseMiddle", GLFW_MOUSE_BUTTON_MIDDLE}})
            t.push_back({name, {D::Mouse, button}});
        for (auto [name, button] : std::initializer_list<std::pair<const char*, int>>{
                 {"PadA", GLFW_GAMEPAD_BUTTON_A}, {"PadB", GLFW_GAMEPAD_BUTTON_B}, {"PadX", GLFW_GAMEPAD_BUTTON_X},
                 {"PadY", GLFW_GAMEPAD_BUTTON_Y}, {"PadLB", GLFW_GAMEPAD_BUTTON_LEFT_BUMPER},
                 {"PadRB", GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER}, {"PadBack", GLFW_GAMEPAD_BUTTON_BACK},
                 {"PadStart", GLFW_GAMEPAD_BUTTON_START}, {"PadUp", GLFW_GAMEPAD_BUTTON_DPAD_UP},
                 {"PadDown", GLFW_GAMEPAD_BUTTON_DPAD_DOWN}, {"PadLeft", GLFW_GAMEPAD_BUTTON_DPAD_LEFT},
                 {"PadRight", GLFW_GAMEPAD_BUTTON_DPAD_RIGHT}})
            t.push_back({name, {D::PadButton, button}});
        // GLFW reports down as positive on sticks and -1 for a released trigger.
        t.insert(t.end(), {{"LeftStickLeft", {D::PadAxis, GLFW_GAMEPAD_AXIS_LEFT_X, -1}},
                           {"LeftStickRight", {D::PadAxis, GLFW_GAMEPAD_AXIS_LEFT_X, 1}},
                           {"LeftStickUp", {D::PadAxis, GLFW_GAMEPAD_AXIS_LEFT_Y, -1}},
                           {"LeftStickDown", {D::PadAxis, GLFW_GAMEPAD_AXIS_LEFT_Y, 1}},
                           {"RightStickLeft", {D::PadAxis, GLFW_GAMEPAD_AXIS_RIGHT_X, -1}},
                           {"RightStickRight", {D::PadAxis, GLFW_GAMEPAD_AXIS_RIGHT_X, 1}},
                           {"RightStickUp", {D::PadAxis, GLFW_GAMEPAD_AXIS_RIGHT_Y, -1}},
                           {"RightStickDown", {D::PadAxis, GLFW_GAMEPAD_AXIS_RIGHT_Y, 1}},
                           {"PadLT", {D::PadAxis, GLFW_GAMEPAD_AXIS_LEFT_TRIGGER, 1}},
                           {"PadRT", {D::PadAxis, GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER, 1}}});
        return t;
    }();
    return all;
}

float read(const Window& window, const GLFWgamepadstate* pad, const std::string& name) {
    static const std::unordered_map<std::string, Binding> bindings(table().begin(), table().end());
    const auto it = bindings.find(name);
    if (it == bindings.end()) return 0;
    const Binding& b = it->second;
    switch (b.device) {
        case Binding::Device::Key: return window.keyDown(b.code) ? 1.f : 0.f;
        case Binding::Device::Mouse: return window.mouseButtonDown(b.code) ? 1.f : 0.f;
        case Binding::Device::PadButton: return pad && pad->buttons[b.code] ? 1.f : 0.f;
        case Binding::Device::PadAxis: {
            if (!pad) return 0;
            float value = pad->axes[b.code] * b.sign;
            if (b.code >= GLFW_GAMEPAD_AXIS_LEFT_TRIGGER) value = (value + 1) / 2;
            return std::clamp((value - deadZone) / (1 - deadZone), 0.f, 1.f);
        }
    }
    return 0;
}

} // namespace

std::vector<InputAction> Input::defaults() {
    return {{"move_x", {"D", "Right", "PadRight", "LeftStickRight"}, {"A", "Left", "PadLeft", "LeftStickLeft"}},
            {"move_y", {"W", "Up", "PadUp", "LeftStickUp"}, {"S", "Down", "PadDown", "LeftStickDown"}},
            {"jump", {"Space", "PadA"}, {}},
            {"fire", {"MouseLeft", "PadX", "PadRT"}, {}}};
}

const std::vector<std::string>& Input::bindings() {
    static const auto names = [] {
        std::vector<std::string> out;
        for (const auto& entry : table()) out.push_back(entry.first);
        return out;
    }();
    return names;
}

void Input::setActions(std::vector<InputAction> actions) {
    actions_ = std::move(actions);
    states_.clear();
}

const Input::State& Input::state(const std::string& action) const {
    static const State none;
    const auto it = states_.find(action);
    return it == states_.end() ? none : it->second;
}

float Input::axis(const std::string& action) const { return state(action).value; }
bool Input::held(const std::string& action) const { return state(action).held; }

bool Input::pressed(const std::string& action) const {
    return fixed_ ? state(action).fixedPressed : state(action).pressed;
}

bool Input::released(const std::string& action) const {
    return fixed_ ? state(action).fixedReleased : state(action).released;
}

void Input::poll(const Window& window) {
    GLFWgamepadstate pad;
    bool found = false;
    for (int id = GLFW_JOYSTICK_1; !source && !found && id <= GLFW_JOYSTICK_LAST; ++id)
        found = glfwJoystickIsGamepad(id) && glfwGetGamepadState(id, &pad);
    auto strongest = [&](const std::vector<std::string>& names) {
        float value = 0;
        for (const auto& name : names)
            value = std::max(value, source ? source(name) : read(window, found ? &pad : nullptr, name));
        return value;
    };
    for (const InputAction& action : actions_) {
        State& s = states_[action.name];
        s.value = std::clamp(strongest(action.positive) - strongest(action.negative), -1.f, 1.f);
        const bool held = std::abs(s.value) >= heldAbove;
        s.pressed = held && !s.held;
        s.released = !held && s.held;
        s.held = held;
        s.fixedPressed |= s.pressed;
        s.fixedReleased |= s.released;
    }
}

void Input::endFixed() {
    fixed_ = false;
    for (auto& [name, s] : states_) s.fixedPressed = s.fixedReleased = false;
}

void Input::reset() {
    // Keys that are still down must not count as new presses.
    for (auto& [name, s] : states_) s.pressed = s.released = s.fixedPressed = s.fixedReleased = false;
    fixed_ = false;
}

} // namespace vke
