// Levels in 3D: colliders, characters, pathfinding and the agent senses,
// without a window or GPU.
#include "Check.hpp"

#include <vke/Physics.hpp>
#include <vke/Portal.hpp>
#include <vke/Scene.hpp>
#include <vke/ScriptHost.hpp>

#include <cmath>
#include <functional>
#include <string>

using namespace vke;
using glm::vec3;

namespace {
constexpr float step = 1.f / 60;

struct World {
    Scene scene;
    Physics physics;

    Entity& block(const char* name, vec3 position, vec3 size, vec3 turn = vec3(0)) {
        auto& e = scene.createEntity(name);
        e.transform().position = position;
        e.transform().scale = size;
        e.transform().rotation = turn;
        e.add<ColliderComponent>();
        return e;
    }
    void run(float seconds, const std::function<void()>& each = [] {}) {
        for (int i = 0; i < int(std::round(seconds / step)); ++i) {
            each();
            physics.step(scene, step);
        }
    }
};
RigidBodyComponent& rb(Entity& e) { return *e.get<RigidBodyComponent>(); }
bool near(float a, float b, float tolerance = .02f) { return std::abs(a - b) <= tolerance; }

// ------------------------------------------------------------------ callbacks

// Destroys its own entity in the middle of a callback and goes on.
struct Quitter : Script {
    int* log;
    int after = 7;
    explicit Quitter(int* log) : log(log) {}
    ~Quitter() override { after = -1000; ++log[1]; }
    void quit() {
        scene().destroyEntity(entity().id());
        log[0] += after;
        log[2] += log[1];
        log[3] += entity().name == "Quitter";
    }
    void onCollisionEnter(const Collision&) override { quit(); }
    void onTeleport(Entity&, Entity&) override { quit(); }
};

void callbacks() {
    {
        // A body moved by a callback, after the step and before it is shown.
        World w;
        w.physics.gravity = vec3(0);
        auto& body = w.scene.createEntity("Body");
        body.add<RigidBodyComponent>().velocity.x = 6;
        auto& rider = w.scene.createEntity("Rider");
        w.scene.setParent(rider, &body);
        rider.add<RigidBodyComponent>(); // does not move, so it has to be put back
        w.physics.prepare(w.scene);
        w.physics.step(w.scene, step);
        check(near(rider.worldPosition().x, 0, 1e-4f), "A body below a body moves by itself");
        w.physics.interpolate(w.scene, .5f);
        check(near(body.transform().position.x, .05f, 1e-4f) && near(rider.worldPosition().x, 0, 1e-4f),
              "and is drawn by itself");
        w.physics.prepare(w.scene);
        w.physics.step(w.scene, step);
        body.transform().position = {50, 1, 2};
        w.physics.interpolate(w.scene, .5f);
        check(body.transform().position == vec3(50, 1, 2), "A position written in a callback stays");
        w.physics.prepare(w.scene);
        w.physics.step(w.scene, step);
        check(near(body.transform().position.x, 50.1f, .001f), "and the body goes on from there");
        w.physics.interpolate(w.scene, .5f);
        check(near(body.transform().position.x, 50.05f, .001f), "drawn between its steps again");
    }
    for (const bool teleport : {false, true}) {
        World w;
        ScriptHost scripts;
        int log[4] = {};
        auto& e = w.scene.createEntity("Quitter");
        auto& other = w.scene.createEntity("Other");
        ScriptSlot slot;
        slot.type = "Quitter";
        slot.instance = std::unique_ptr<Script, ScriptDeleter>(new Quitter(log));
        slot.instance->_bind(nullptr, &w.scene, &e);
        e.add<ScriptComponent>().slots.push_back(std::move(slot));
        const uint32_t id = e.id();
        scripts.start(w.scene);
        if (teleport) scripts.teleported(e, other, other);
        else scripts.contact(e, other, ContactEvent::Type::CollisionEnter, {0, 1, 0}, 1);
        check(log[0] == 7 && log[2] == 0 && log[3] == 1, "A script may destroy its own entity in a callback and go on");
        check(log[1] == 1 && !w.scene.find(id), "It is freed when the callback returns");
    }
    {
        World w;
        auto& front = w.block("Front", {0, 0, -2}, vec3(1));
        auto& back = w.block("Back", {0, 0, -6}, vec3(1));
        auto& gate = w.scene.createEntity("Gate");
        auto& exit = w.scene.createEntity("Exit");
        exit.transform().position.x = 20;
        gate.transform().position.z = -1;
        gate.add<PortalComponent>().target = exit.uuid();
        exit.add<PortalComponent>().target = gate.uuid();
        w.scene.forEach<Transform>([&](Entity& e, Transform&) {
            if (&e != &front) return;
            check(portalBetween(w.scene, vec3(0), {0, 0, -3}) == &gate, "Find a portal");
            w.scene.destroyEntity(front.id());
            w.scene.destroyEntity(gate.id());
            check(Physics::raycast(w.scene, vec3(0), {0, 0, -1}, 20).entity == &back,
                  "Rays pass what was destroyed in this step");
            check(!portalBetween(w.scene, vec3(0), {0, 0, -3}), "and so do lines through portals");
        });
    }
}
} // namespace

int main(int argc, char** argv) {
    const std::string suite = argc > 1 ? argv[1] : "";
    const std::pair<const char*, void (*)()> suites[] = {{"callbacks", callbacks}};
    for (const auto& [name, run] : suites)
        if (suite.empty() || suite == name) run();
    return failures ? 1 : 0;
}
