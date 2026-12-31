#include "vke/Script.hpp"

#include "vke/Application.hpp"
#include "vke/GameUI.hpp"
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
    if (!e) {
        warn("Cannot spawn " + prefab + ": " + error);
        return nullptr;
    }
    e->transform().position = position;
    // Known before the scripts of the prefab start.
    if (auto* shared = e->get<NetworkComponent>()) shared->owner = network().peerId();
    if (auto* source = entity_->get<ScriptComponent>()) {
        const auto bind = [&](auto& self, Entity& part) -> void {
            if (auto* scripts = part.get<ScriptComponent>()) scripts->host_ = source->host_;
            for (auto* child : part.children()) self(self, *child);
        };
        bind(bind, *e);
    }
    return e;
}

bool Script::loadScene(const std::string& path) const {
    if (network().inSession() && !network().isHost()) {
        warn("Only the host can change the scene of a session. " + entity_->name + " asked for " + path + ".");
        return false;
    }
    return app_->loadScene(path);
}

bool Script::mine() const {
    for (const Entity* e = entity_; e; e = e->parent())
        if (const auto* shared = e->get<NetworkComponent>()) return !shared->remote;
    return true;
}

void Script::request(Entity& target, const std::string& what) const { network().request(target, what); }

Session& Script::session() const { return app_->session(); }

void Script::setPaused(bool paused) const { app_->setGamePaused(paused); }
bool Script::paused() const { return app_->gameTime().paused; }
float Script::timeScale() const { return app_->gameTime().scale; }

void Script::setTimeScale(float scale) const {
    if (scale >= .01f && scale <= 10) app_->setTimeScale(scale); // false for NaN too
    else warn("Time scale " + std::to_string(scale) + " is outside .01 to 10 and was ignored. Use setPaused(true) to stop the game.");
}

void Script::drawText(const std::string& text, glm::vec2 at, float size, const glm::vec4& color) const {
    app_->drawText(text, at, size, color);
}

std::optional<glm::vec2> Script::worldToScreen(glm::vec3 position) const {
    const auto size = window().windowExtent();
    return vke::worldToScreen(scene(), position, {size.width, size.height}, renderer().cameraOverride());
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
