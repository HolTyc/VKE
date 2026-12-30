#include "vke/Script.hpp"

#include "vke/Application.hpp"
#include "vke/SceneSerializer.hpp"
#include "vke/Trace.hpp"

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

Input& Script::input() const { return app_->input(); }
Physics& Script::physics() const { return app_->physics(); }
Navigation& Script::navigation() const { return app_->navigation(); }
Audio& Script::audio() const { return app_->audio(); }

RigidBodyComponent* Script::body() const {
    for (const Entity* e = entity_; e; e = e->parent())
        if (auto* found = e->get<RigidBodyComponent>()) return found;
    return nullptr;
}

Entity* Script::spawn(const std::string& prefab, const glm::vec3& position) const {
    std::string error;
    SceneSerializer io(*scene_, app_->renderer());
    Entity* e = scene_->find(io.instantiate(prefab, error));
    if (e) e->transform().position = position;
    else warn("Cannot spawn " + prefab + ": " + error);
    return e;
}

bool Script::loadScene(const std::string& path) const { return app_->loadScene(path); }
Session& Script::session() const { return app_->session(); }

void Script::drawText(const std::string& text, glm::vec2 at, float size, const glm::vec4& color) const {
    app_->drawText(text, at, size, color);
}

bool Script::keyDown(int key) const {
    if (input().source) return input().source(Input::bindingName(key)) >= .5f;
    return app_->window().keyDown(key);
}

bool Script::mouseButtonDown(int button) const {
    if (input().source) return input().source(Input::bindingName(button, true)) >= .5f;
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
