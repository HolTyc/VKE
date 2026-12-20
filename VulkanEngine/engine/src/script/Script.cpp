#include "vke/Script.hpp"

#include "vke/Application.hpp"

namespace vke {

// Out-of-line so script translation units never see Vulkan/GLFW headers;
// these resolve from the editor executable when scripts.so is dlopen'ed.

Window& Script::window() const {
    return app_->window();
}

Renderer3D& Script::renderer() const {
    return app_->renderer();
}

Network& Script::network() const {
    return app_->network();
}

bool Script::keyDown(int key) const {
    return app_->window().keyDown(key);
}

bool Script::mouseButtonDown(int button) const {
    return app_->window().mouseButtonDown(button);
}

glm::vec2 Script::mousePosition() const {
    double x = 0.0, y = 0.0;
    app_->window().cursorPos(x, y);
    return {float(x), float(y)};
}

void Script::setCursorCaptured(bool captured) const {
    app_->window().setCursorCaptured(captured);
}

bool Script::cursorCaptured() const {
    return app_->window().cursorCaptured();
}

} // namespace vke
