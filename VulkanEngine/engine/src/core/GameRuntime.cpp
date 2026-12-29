#include "vke/GameRuntime.hpp"

#include "vke/Application.hpp"
#include "vke/ScriptHost.hpp"

#include <algorithm>

namespace vke {

void GameRuntime::start() {
    remaining_ = 0;
    steps_ = 0;
    app_.physics().reset();
    app_.input().reset();
    scripts_.start(app_.scene());
}

void GameRuntime::update(float dt) {
    Scene& scene = app_.scene();
    Physics& physics = app_.physics();
    remaining_ += dt;
    physics.prepare(scene);
    // The tolerance keeps 60 Hz displays at exactly one step per frame.
    while (remaining_ >= fixedStep - 1e-5f) {
        remaining_ = std::max(remaining_ - fixedStep, 0.f);
        ++steps_;
        app_.input().beginFixed();
        scripts_.fixedUpdate(scene, fixedStep);
        physics.step(scene, fixedStep);
        dispatchContacts();
        app_.input().endFixed();
    }
    physics.interpolate(scene, std::min(remaining_ / fixedStep, 1.f));
    scripts_.update(scene, dt);
    app_.audio().update(scene);
}

void GameRuntime::stop() {
    app_.audio().stopAll(app_.scene());
    app_.physics().reset();
}

void GameRuntime::dispatchContacts() {
    // Callbacks may destroy either entity, so look both up every time.
    Scene& scene = app_.scene();
    for (const PortalEvent& event : app_.physics().portalEvents()) {
        Entity *self = scene.findByUuid(event.body), *entry = scene.findByUuid(event.entry), *exit = scene.findByUuid(event.exit);
        if (self && entry && exit) scripts_.teleported(*self, *entry, *exit);
    }
    for (const ContactEvent& event : app_.physics().events()) {
        for (const bool swapped : {false, true}) {
            Entity* self = scene.findByUuid(swapped ? event.b : event.a);
            Entity* other = scene.findByUuid(swapped ? event.a : event.b);
            if (self && other) scripts_.contact(*self, *other, event.type, swapped ? -event.normal : event.normal, event.speed);
        }
    }
}

} // namespace vke
