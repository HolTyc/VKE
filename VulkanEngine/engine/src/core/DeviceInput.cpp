#include "vke/Input.hpp"

#include "vke/Window.hpp"
#include "InputBindings.hpp"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>

namespace vke {

namespace {

constexpr float deadZone = .2f;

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

void Input::resetMouse(const Window& window) {
    window.cursorPos(lastMouse_.x, lastMouse_.y);
    captured_ = window.cursorCaptured();
    haveMouse_ = true;
    mouseDelta_ = fixedMouseDelta_ = {};
}

void Input::poll(const Window& window) {
    // GLFW may warp the cursor when capture changes. A replay never warps.
    if (!haveMouse_ || (captured_ != window.cursorCaptured() && !window.hasVirtualCursor())) {
        resetMouse(window);
    } else {
        glm::dvec2 position;
        window.cursorPos(position.x, position.y);
        mouseDelta_ = glm::vec2(position - lastMouse_);
        fixedMouseDelta_ += mouseDelta_;
        lastMouse_ = position;
    }

    GLFWgamepadstate pad;
    bool found = false;
    for (int id = GLFW_JOYSTICK_1; !source && !found && id <= GLFW_JOYSTICK_LAST; ++id)
        found = glfwJoystickIsGamepad(id) && glfwGetGamepadState(id, &pad);
    sample([&](const std::string& binding) {
        return source ? source(binding) : read(window, found ? &pad : nullptr, binding);
    });
}

} // namespace vke
