#include "vke/GameRuntime.hpp"

#include "vke/Application.hpp"
#include "vke/GameUI.hpp"
#include "vke/Network.hpp"
#include "vke/Renderer3D.hpp"
#include "vke/SceneSerializer.hpp"
#include "vke/ScriptHost.hpp"
#include "vke/Trace.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace vke {
namespace {

void emit(Scene& scene, float dt) {
    scene.forEach<ParticleEmitterComponent>([&](Entity& entity, ParticleEmitterComponent& effect) {
        for (auto& p : effect.particles) {
            p.age += dt;
            p.position += p.velocity * dt + effect.gravity * (.5f * dt * dt);
            p.velocity += effect.gravity * dt;
        }
        std::erase_if(effect.particles, [&](const auto& p) { return p.age >= effect.lifetime; });
        if (!effect.emitting || effect.lifetime <= 0 || effect.rate <= 0) return;
        // A per-emitter limit also bounds work if a script sets a very high rate.
        constexpr int capacity = 4096;
        effect.remainder += std::min(float(capacity), dt * effect.rate);
        const int requested = int(effect.remainder);
        effect.remainder -= requested;
        const int count = std::min(requested, capacity - int(effect.particles.size()));
        for (int i = 0; i < count; ++i) {
            const auto scatter = [&] { return (random() * 2 - 1) * effect.spread; };
            const glm::vec3 spread{scatter(), scatter(), scene.is2D ? 0.f : scatter()};
            effect.particles.push_back({entity.worldPosition(), effect.velocity + spread, 0});
        }
    });
}

void followTargets(Scene& scene, float dt) {
    scene.forEach<CameraFollowComponent>([&](Entity& e, CameraFollowComponent& follow) {
        auto* target = scene.findByUuid(follow.target);
        if (!target || target == &e) return;
        const float k = follow.speed <= 0 ? 1.f : -std::expm1(-dt * follow.speed);
        auto position = glm::mix(e.worldPosition(), target->worldPosition() + follow.offset, k);
        for (int i = 0; i < 2; ++i)
            if (follow.min[i] <= follow.max[i]) position[i] = std::clamp(position[i], follow.min[i], follow.max[i]);
        if (scene.is2D) position.z = e.worldPosition().z;
        e.setWorldPosition(position);
    });
}

} // namespace

void GameRuntime::start(const std::string& scene) {
    remaining_ = 0;
    steps_ = 0;
    app_.physics().reset();
    app_.navigation().reset();
    app_.input().reset();
    app_.input().resetMouse(app_.window());
    app_.session().clear();
    app_.pendingScene_.clear();
    app_.gameTime_ = {};
    const auto& renderer = app_.renderer();
    before_ = {renderer.clearColor, renderer.postProcessParams, renderer.ambientLight,
               renderer.postProcessStrength, renderer.portalDepth, app_.input().source};
    uiInput_.setActions({{"next", {"Tab", "Down", "Right", "PadDown", "PadRight", "LeftStickDown", "LeftStickRight"}, {}},
                         {"previous", {"Up", "Left", "PadUp", "PadLeft", "LeftStickUp", "LeftStickLeft"}, {}},
                         {"accept", {"Enter", "Space", "PadA"}, {}},
                         {"click", {"MouseLeft"}, {}}});
    app_.network().sceneLoaded(app_.scene(), scene);
    startScripts();
}

void GameRuntime::startScripts() {
    // The first hooks already hear and see everything in its place.
    updateAttachments(app_.scene());
    app_.audio().updateListener(app_.scene());
    scripts_.start(app_.scene());
}

void GameRuntime::pollButtons() {
    auto& input = app_.input();
    if (input.source) uiInput_.sample(input.source);
    else uiInput_.poll(app_.window());
    UIInput buttons;
    buttons.next = uiInput_.pressed("next") || input.pressed("ui_next");
    buttons.previous = uiInput_.pressed("previous") || input.pressed("ui_previous");
    buttons.accept = uiInput_.pressed("accept") || input.pressed("ui_accept");
    if (!app_.window().cursorCaptured() && (!ImGui::GetCurrentContext() || !ImGui::GetIO().WantCaptureMouse)) {
        double x, y;
        app_.window().cursorPos(x, y);
        buttons.cursor = {float(x), float(y)};
        buttons.click = uiInput_.pressed("click");
    }
    const auto size = app_.window().windowExtent();
    updateButtons(app_.scene(), {float(size.width), float(size.height)}, buttons, app_.renderer().cameraOverride());
}

void GameRuntime::update(float dt) {
    Scene& scene = app_.scene();
    Physics& physics = app_.physics();
    // For the whole frame. What scripts change now counts from the next one,
    // apart from physics steps, which end with a pause at once.
    const bool paused = app_.gameTime().paused;
    const float played = app_.gameTime().of(dt);
    // The host of a multiplayer session decides about the scene.
    if (const std::string file = app_.network().takeScene(); !file.empty() && !app_.loadScene(file))
        app_.network().sceneLoaded(scene, file);
    for (const auto& request : app_.network().takeRequests()) {
        Entity* target = scene.findByUuid(request.entity);
        if (target && target->active()) scripts_.request(*target, request.player, request.what);
        else if (target) warn(target->name + " is switched off, so its scripts do not get the request " + request.what + ".");
    }
    pollButtons();
    if (paused) app_.input().endFixed(); // the press that closes a menu is not also a jump
    else scene.forEach<SpriteAnimationComponent>([played](Entity&, SpriteAnimationComponent& animation) {
        animation.advance(played);
    });
    remaining_ += played;
    physics.prepare(scene);
    // The tolerance keeps 60 Hz displays at exactly one step per frame.
    while (remaining_ >= fixedStep - 1e-5f && !app_.gameTime().paused) {
        remaining_ = std::max(remaining_ - fixedStep, 0.f);
        ++steps_;
        app_.input().beginFixed();
        scripts_.fixedUpdate(scene, fixedStep);
        app_.navigation().update(scene, fixedStep);
        physics.step(scene, fixedStep);
        dispatchContacts();
        emit(scene, fixedStep);
        app_.input().endFixed();
    }
    physics.interpolate(scene, std::min(remaining_ / fixedStep, 1.f));
    scripts_.update(scene, played, dt, paused);
    if (!paused) followTargets(scene, played);
    if (!app_.pendingScene_.empty()) switchScene();
    app_.audio().update(scene);
}

void GameRuntime::switchScene() {
    // Nothing from the old scene is torn down until the new one is valid.
    // Every script hook has returned, including collision callbacks.
    const auto file = std::exchange(app_.pendingScene_, {});
    Scene next = app_.scene().successor();
    SceneSerializer io(next, app_.renderer());
    std::string error;
    if (!io.loadFromFile(std::filesystem::path(app_.renderer().assetRoot()) / file, error)) {
        warn("Cannot load " + file + ": " + error);
        return;
    }
    for (const auto& warning : io.warnings()) warn(warning);
    app_.gameTime_ = {};
    app_.audio().changeScene(app_.scene(), next);
    app_.scene() = std::move(next);
    app_.pendingScene_.clear(); // ignore requests from the old scene's onDestroy
    app_.texts_.clear();
    app_.window().setCursorCaptured(false);
    app_.physics().reset();
    app_.navigation().reset();
    app_.input().reset();
    app_.input().resetMouse(app_.window());
    scripts_.instantiate(app_.scene());
    trace("scene", file);
    app_.network().clearCallbacks();
    app_.network().sceneLoaded(app_.scene(), file);
    startScripts();
}

void GameRuntime::stop() {
    app_.gameTime_ = {};
    app_.network().disconnect();
    app_.network().clearCallbacks(); // they belong to scripts
    app_.audio().stopAll(app_.scene());
    app_.physics().reset();
    app_.navigation().reset();
    app_.pendingScene_.clear();
    app_.session().clear();
    auto& renderer = app_.renderer();
    renderer.clearColor = before_.clearColor;
    renderer.postProcessParams = before_.postParams;
    renderer.ambientLight = before_.ambientLight;
    renderer.postProcessStrength = before_.postStrength;
    renderer.portalDepth = before_.portalDepth;
    // A function from a script library must not outlive it.
    app_.input().source = before_.inputSource;
}

void GameRuntime::dispatchContacts() {
    // Callbacks may destroy either entity, so look both up every time.
    Scene& scene = app_.scene();
    for (const PortalEvent& event : app_.physics().portalEvents()) {
        Entity *self = scene.findByUuid(event.body), *entry = scene.findByUuid(event.entry), *exit = scene.findByUuid(event.exit);
        if (self && entry && exit) {
            trace("teleport", exit->name, self, entry);
            scripts_.teleported(*self, *entry, *exit);
        }
    }
    for (const ContactEvent& event : app_.physics().events()) {
        for (const bool swapped : {false, true}) {
            Entity* self = scene.findByUuid(swapped ? event.b : event.a);
            Entity* other = scene.findByUuid(swapped ? event.a : event.b);
            if (!swapped && self && other) {
                constexpr const char* types[]{"collision-enter", "collision-exit", "trigger-enter", "trigger-exit"};
                trace("contact", types[static_cast<int>(event.type)], self, other);
            }
            if (self && other) scripts_.contact(*self, *other, event.type, swapped ? -event.normal : event.normal, event.speed);
        }
    }
}

} // namespace vke
