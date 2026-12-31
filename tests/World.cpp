// Levels in 3D: colliders, characters, pathfinding and the agent senses,
// without a window or GPU.
#include "Check.hpp"

#include "scene/Shapes.hpp"
#include "scene/SpriteShadows.hpp"

#include <vke/Assets.hpp>
#include <vke/File.hpp>
#include <vke/GameProcess.hpp>
#include <vke/Navigation.hpp>
#include <vke/Physics.hpp>
#include <vke/Portal.hpp>
#include <vke/ProjectCheck.hpp>
#include <vke/Scene.hpp>
#include <vke/SceneSerializer.hpp>
#include <vke/ScriptHost.hpp>
#include <vke/Senses.hpp>

#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <random>
#include <stdexcept>
#include <set>
#include <string>
#include <unistd.h>

using namespace vke;
using glm::vec3;
namespace fs = std::filesystem;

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

fs::path scratch;

// A level mesh written as a model file.
struct Model {
    std::string vertices, faces;
    int count = 0;
    void quad(vec3 a, vec3 b, vec3 c, vec3 d) {
        for (const vec3& p : {a, b, c, d})
            vertices += "v " + std::to_string(p.x) + " " + std::to_string(p.y) + " " + std::to_string(p.z) + "\n";
        const auto n = [&](int i) { return " " + std::to_string(count + i); };
        faces += "f" + n(1) + n(2) + n(3) + "\nf" + n(1) + n(3) + n(4) + "\n";
        count += 4;
    }
    std::string save(const std::string& name) const {
        std::string error;
        check(writeFileAtomic(scratch / name, vertices + faces, error), "Write a model");
        return "model:" + name;
    }
};
Entity& level(World& w, const std::string& model) {
    w.scene.assetRoot = scratch;
    auto& e = w.scene.createEntity("Level");
    auto& c = e.add<ColliderComponent>();
    c.shape = ColliderComponent::Shape::Mesh;
    c.mesh = model;
    return e;
}
Entity& walker(World& w, vec3 position, float radius = .4f, float height = 1.8f) {
    auto& e = w.scene.createEntity("Walker");
    e.transform().position = position;
    auto& c = e.add<ColliderComponent>();
    c.shape = ColliderComponent::Shape::Capsule;
    c.radius = radius;
    c.height = height;
    e.add<RigidBodyComponent>();
    e.add<CharacterComponent>();
    return e;
}

// ------------------------------------------------------------------ callbacks

// Destroys its own entity in the middle of a callback and goes on.
struct Quitter : Script {
    int* log;
    int after = 7;
    bool fail;
    Quitter(int* log, bool fail) : log(log), fail(fail) {}
    ~Quitter() override { after = -1000; ++log[1]; }
    void quit() {
        scene().destroyEntity(entity().id());
        log[0] += after;
        log[2] += log[1];
        log[3] += entity().name == "Quitter";
        if (fail) throw std::runtime_error("after its entity is gone");
    }
    void onCollisionEnter(const Collision&) override { quit(); }
    void onTeleport(Entity&, Entity&) override { quit(); }
};

// Writes down which hooks ran, and how much time passed for it.
struct Diary : Script {
    std::string hooks;
    float time = 0;
    bool own = false, once = false;
    void note(const char* hook) {
        hooks += hook;
        if (once) entity().setActive(false);
    }
    void onStart() override { note("s"); }
    void onFixedUpdate(float) override { note("f"); }
    void onUpdate(float dt) override { note("u"), time += dt; }
    void onTriggerEnter(Entity&) override { note("+"); }
    void onTriggerExit(Entity&) override { note("-"); }
    bool realTime() const override { return own; }
};
Diary& diary(World& w, Entity& e) {
    static const ScriptClassDesc desc{"Diary", nullptr, nullptr, nullptr, 0, __FILE__, __LINE__};
    auto* scripts = e.has<ScriptComponent>() ? e.get<ScriptComponent>() : &e.add<ScriptComponent>();
    ScriptSlot& slot = scripts->slots.emplace_back();
    slot.type = "Diary";
    slot.instance = std::unique_ptr<Script, ScriptDeleter>(new Diary);
    slot.desc = &desc;
    slot.instance->_bind(nullptr, &w.scene, &e);
    return static_cast<Diary&>(*slot.instance);
}

// Entity::setActive for everything that needs no renderer.
void switchedOff() {
    World w;
    ScriptHost scripts;
    w.physics.gravity = vec3(0);
    auto& room = w.scene.createEntity("Room");
    auto& lamp = w.scene.createEntity("Lamp");
    lamp.add<LightComponent>();
    lamp.add<CameraComponent>();
    auto& spare = w.scene.createEntity("Spare lamp");
    spare.add<LightComponent>();
    spare.setActive(false);
    auto& wall = w.block("Wall", {3, 0, 0}, {1, 4, 4});
    auto& zone = w.block("Zone", {0, 0, 0}, vec3(1));
    zone.get<ColliderComponent>()->trigger = true;
    for (Entity* e : {&lamp, &spare, &wall, &zone}) w.scene.setParent(*e, &room);
    auto& visitor = w.block("Visitor", {0, 0, 0}, vec3(.5f));
    visitor.add<RigidBodyComponent>();
    Diary &shining = diary(w, lamp), &waiting = diary(w, spare), &inside = diary(w, zone), &guest = diary(w, visitor);
    const auto lights = [&](bool all) {
        int count = 0;
        const auto add = [&](Entity&, LightComponent&) { ++count; };
        if (all) w.scene.forAll<LightComponent>(add);
        else w.scene.forEach<LightComponent>(add);
        return count;
    };
    const auto frame = [&] {
        scripts.fixedUpdate(w.scene, step);
        w.physics.step(w.scene, step);
        for (const auto& event : w.physics.events())
            for (const bool swapped : {false, true})
                scripts.contact(*w.scene.findByUuid(swapped ? event.b : event.a), *w.scene.findByUuid(swapped ? event.a : event.b),
                                event.type, event.normal, event.speed);
        scripts.update(w.scene, step, step, false);
    };
    const auto blocked = [&] { return Physics::raycast(w.scene, vec3(0, 0, 0), {1, 0, 0}, 9, &visitor).entity == &wall; };
    scripts.start(w.scene);
    frame();
    check(shining.hooks == "sfu" && waiting.hooks.empty(), "onStart waits until its entity is switched on");
    check(lights(false) == 1 && lights(true) == 2 && w.scene.primaryCamera() == &lamp && blocked(), "What is on");
    check(inside.hooks == "sf+u" && guest.hooks == "sf+u", "Touching at the start");

    room.setActive(false);
    check(!lamp.active() && lamp.activeSelf() && !spare.activeSelf() && lights(false) == 0 && !w.scene.primaryCamera() && !blocked(),
          "A parent switches off what is below it");
    check(w.scene.findByName("Lamp") == &lamp && lights(true) == 2, "but it can still be found");
    rb(visitor).velocity.x = 6;
    frame();
    check(inside.hooks == "sf+u-" && guest.hooks == "sf+uf-u", "Both sides learn that they no longer touch");
    for (int i = 0; i < 90; ++i) frame();
    check(visitor.transform().position.x > 8 && shining.hooks == "sfu" && inside.hooks == "sf+u-", "and then nothing happens in there");

    room.setActive(true);
    check(lamp.active() && !spare.active() && lights(false) == 1 && blocked(), "Switched on again, each has its own setting");
    frame();
    check(shining.hooks == "sfufu" && waiting.hooks.empty(), "Scripts go on without another onStart");
    spare.setActive(true);
    frame();
    check(waiting.hooks == "sfu", "The first time on is the start");

    auto& cellar = w.scene.createEntity("Cellar");
    cellar.setActive(false);
    check(w.scene.setParent(lamp, &cellar) && !lamp.active() && w.scene.setParent(lamp, nullptr) && lamp.active(), "The new parent counts");

    // A script that switches its entity off ends the turn of those after it.
    auto& bomb = w.scene.createEntity("Bomb");
    diary(w, bomb).once = true;
    diary(w, bomb);
    auto& slots = bomb.get<ScriptComponent>()->slots;
    frame();
    check(static_cast<Diary&>(*slots[0].instance).hooks == "s" && static_cast<Diary&>(*slots[1].instance).hooks.empty(), "At once");
}

// Pause and time scale, as ScriptHost sees them.
void ownTime() {
    World w;
    ScriptHost scripts;
    Diary &game = diary(w, w.scene.createEntity("Game")), &menu = diary(w, w.scene.createEntity("Menu"));
    menu.own = true;
    scripts.start(w.scene);
    scripts.update(w.scene, .25f, .5f, false);
    check(game.time == .25f && menu.time == .5f, "Slow motion, and a script in real time");
    Diary& late = diary(w, w.scene.createEntity("Late"));
    scripts.update(w.scene, 0, .5f, true);
    check(game.hooks == "su" && menu.hooks == "suu" && menu.time == 1, "Only scripts in real time go on in a pause");
    check(late.hooks.empty(), "What was added in the pause starts after it");
    scripts.update(w.scene, .5f, .5f, false);
    check(game.time == .75f && late.hooks == "su", "The rest goes on where it was");
}

void callbacks() {
    switchedOff();
    ownTime();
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
    for (int variant = 0; variant < 4; ++variant) {
        const bool teleport = variant & 1, fail = variant & 2;
        static const ScriptClassDesc quitter{"Quitter", nullptr, nullptr, nullptr, 0, __FILE__, __LINE__};
        World w;
        ScriptHost scripts;
        int log[4] = {};
        auto& e = w.scene.createEntity("Quitter");
        auto& other = w.scene.createEntity("Other");
        ScriptSlot slot;
        slot.type = "Quitter";
        slot.instance = std::unique_ptr<Script, ScriptDeleter>(new Quitter(log, fail));
        slot.desc = &quitter;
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
// --------------------------------------------------------------------- shapes

// Distances against a dense sampling of both sides.
void distances() {
    using namespace shapes;
    std::mt19937 random(4);
    auto number = [&](float lo, float hi) { return lo + (hi - lo) * float(random() % 100001) / 100000; };
    auto point = [&](float size) { return vec3(number(-size, size), number(-size, size), number(-size, size)); };
    auto round = [&] {
        Shape s;
        s.kind = Shape::Kind::Round;
        s.center = point(1.5f);
        s.spine = random() % 4 ? point(.8f) : vec3(0);
        s.radius = number(.1f, .5f);
        return s;
    };
    float worst = 0, late = 0, early = 0;
    int touched = 0, rays = 0;
    for (int n = 0; n < 6000; ++n) {
        const Shape a = round();
        Shape b;
        if (n % 3 == 0) b = round();
        else if (n % 3 == 1) b = triangle(point(1.5f), point(1.5f), point(1.5f));
        else {
            Transform t;
            t.position = point(1);
            t.rotation = point(180);
            b = boxAround(t.matrix(), -glm::abs(point(1)) - .05f, vec3(.3f));
        }
        const float real = separation(a, b).distance;
        // The nearest of many balls along the spine, each checked by itself.
        float sampled = 1e9f;
        for (int i = 0; i <= 200; ++i) {
            Shape ball = a;
            ball.center += a.spine * (i * .01f - 1);
            ball.spine = vec3(0);
            sampled = std::min(sampled, separation(ball, b).distance);
        }
        if (real > -a.radius + .02f) worst = std::max(worst, std::abs(real - sampled));

        // Moving until contact, and no further.
        const vec3 velocity = point(6);
        const Hit hit = sweep(a, b, velocity, 1);
        Shape moved = a;
        float first = 2;
        for (int i = 0; i <= 500 && first > 1; ++i) {
            moved.center = a.center + velocity * (i * .002f);
            if (separation(moved, b).distance < -.02f) first = i * .002f;
        }
        if (first <= 1 && !hit.found) ++late;
        if (hit.found && hit.time > 0) {
            ++touched;
            moved.center = a.center + velocity * hit.time;
            early = std::max(early, std::abs(separation(moved, b).distance + rest));
        }

        // A thin ray against a small ball flying the same way.
        const vec3 from = point(4), way = glm::normalize(point(1) - from);
        Shape grain;
        grain.kind = Shape::Kind::Round;
        grain.center = from;
        grain.radius = .02f;
        if (separation(grain, b).distance < .01f) continue;
        float at = 0;
        vec3 normal;
        const Hit slow = sweep(grain, b, way, 8);
        if (raycast(b, from, way, false, at, normal) && at < 8) {
            ++rays;
            worst = std::max(worst, slow.found ? 0.f : 1.f);
            check(glm::dot(normal, way) < 0 && near(glm::length(normal), 1, 1e-3f), "A ray hits the outside");
            check(std::abs(separation([&] { Shape s = grain; s.center = from + way * at; return s; }(), b).distance + grain.radius) < .001f,
                  "where the surface is");
        }
    }
    check(worst < .01f, "Distances between round shapes, boxes and triangles");
    check(late == 0 && early < .001f && touched > 500 && rays > 500, "Sweeps stop at contact");

    // A box against a triangle, compared with a box that is almost flat.
    for (int n = 0; n < 2000; ++n) {
        Transform t;
        t.position = point(1.5f);
        t.rotation = point(180);
        const Shape box = boxAround(t.matrix(), vec3(-.4f), vec3(.4f));
        const float y = number(-1, 1);
        const Shape one = triangle({-1, y, -1}, {-1, y, 1}, {1, y, 1}), two = triangle({-1, y, -1}, {1, y, 1}, {1, y, -1});
        Shape plate;
        plate.center = {0, y, 0};
        plate.half = {1, 1e-4f, 1};
        const vec3 velocity = point(4);
        const Hit a = sweep(box, one, velocity, 1), b = sweep(box, two, velocity, 1), c = sweep(box, plate, velocity, 1);
        const float both = std::min(a.found ? a.time : 9, b.found ? b.time : 9);
        check((a.found || b.found) == c.found || both > .98f || (c.found && c.time > .98f) || separation(box, plate).distance > -.02f,
              "Boxes meet triangles");
        if (c.found && both < 9 && c.time > 0 && both > 0) check(near(both, c.time, .01f), "at the right time");
    }
}

void meshes() {
    Model m;
    for (int x = -8; x < 8; ++x)
        for (int z = -8; z < 8; ++z) m.quad({x, 0, z}, {x, 0, z + 1}, {x + 1, 0, z + 1}, {x + 1, 0, z});
    const auto file = m.save("floor.obj");
    for (const auto shape : {ColliderComponent::Shape::Box, ColliderComponent::Shape::Sphere, ColliderComponent::Shape::Capsule}) {
        for (const float speed : {3.f, 30.f}) {
            World w;
            level(w, file);
            auto& e = w.scene.createEntity("Body");
            e.transform().position = {-7, 3, .37f};
            auto& c = e.add<ColliderComponent>();
            c.shape = shape;
            c.height = 1;
            c.radius = shape == ColliderComponent::Shape::Capsule ? .3f : .5f;
            c.friction = 0;
            auto& body = e.add<RigidBodyComponent>();
            int enter = 0;
            w.run(2, [&] { for (auto& event : w.physics.events()) enter += event.type == ContactEvent::Type::CollisionEnter; });
            check(near(e.transform().position.y, .5f, .01f) && body.grounded && enter == 1, "Land on a mesh, with one event");
            float high = 0;
            w.run(13 / speed, [&] {
                body.velocity.x = speed;
                high = std::max(high, std::abs(e.transform().position.y - .5f));
            });
            check(near(e.transform().position.x, 6, .6f) && high < .01f, "Slide over its triangles without a bump");
            check(w.scene.findByUuid(body.ground)->name == "Level" && near(body.groundNormal.y, 1, .001f), "Know the ground");
        }
    }
    {
        // Turned, stretched and moved, for rays and bodies.
        World w;
        auto& e = level(w, file);
        e.transform().position = {3, 5, 0};
        e.transform().rotation = {0, 30, 90}; // a wall that faces along -X, turned
        e.transform().scale = {1, 2, -.5f};
        const auto hit = Physics::raycast(w.scene, {-10, 5, 0}, {1, 0, 0}, 50);
        check(hit && near(hit.distance, 13, .01f) && near(hit.normal.x, -std::cos(glm::radians(30.f)), .001f), "Rays hit meshes");
        check(!Physics::raycast(w.scene, {-10, 5, 5}, {1, 0, 0}, 50), "only where they are");
        w.physics.gravity = vec3(0);
        e.transform().rotation.y = 0;
        auto& ball = w.block("Ball", {-10, 5, 0}, vec3(1));
        ball.get<ColliderComponent>()->shape = ColliderComponent::Shape::Sphere;
        ball.add<RigidBodyComponent>().velocity.x = 900;
        w.run(.1f);
        check(ball.transform().position.x < 3, "Fast bodies stop at a mesh");
        e.get<ColliderComponent>()->mesh = "model:nothing.obj";
        check(!Physics::raycast(w.scene, {-10, 5, 0}, {1, 0, 0}, 50, &ball), "A missing mesh is not there");
    }
    std::string error;
    const auto knight = loadCollisionMesh(fs::path(VKE_TEST_MODEL), error);
    check(knight && knight->triangles() > 1000 && knight->tree().bounds().size().y > 1, "Read a .glb file");
    check(loadCollisionMesh(fs::path(VKE_TEST_MODEL), error) == knight, "once");
}

// ------------------------------------------------------------ shadows in 2D

bool dark(const std::vector<vec3>& shadows, const glm::vec2& at) {
    for (size_t i = 0; i < shadows.size(); i += 3) {
        const glm::mat3 corners(shadows[i], shadows[i + 1], shadows[i + 2]);
        if (std::abs(glm::determinant(corners)) < 1e-12f) continue;
        const vec3 parts = glm::inverse(corners) * vec3(at, 1);
        if (std::min({parts.x, parts.y, parts.z}) >= 0) return true;
    }
    return false;
}

void darkness() {
    using glm::vec2;
    World w;
    w.scene.is2D = true;
    auto& garden = w.scene.createEntity("Garden");
    auto& map = garden.add<TilemapComponent>();
    map.rows = {"..........", "...####...", ".........."};
    map.legend["#"].solid = true;
    garden.transform().position = {-5, 3, 0}; // the hedge from -2.5 to 1.5, at a height of 1.5 to 2.5
    const auto from = [&](vec2 light) { return spriteShadows(w.scene, light, 20); };
    auto shadow = from({0, 0});
    check(!dark(shadow, {0, 1.4f}) && !dark(shadow, {0, 2}) && !dark(shadow, {-2.4f, 1.6f}), "Light reaches the hedge and lights it");
    check(dark(shadow, {0, 2.6f}) && dark(shadow, {0, 15}) && dark(shadow, {-5, 9}), "Behind it, it is dark without an end");
    check(!dark(shadow, {4, 3}) && !dark(shadow, {-6, 3}), "Beside it, it is not");
    shadow = from({6, 0});
    check(!dark(shadow, {4, 3}) && dark(shadow, {-5, 4}) && !dark(shadow, {0, 6}), "The shadow moves with the light");
    shadow = from({0, 2});
    check(!dark(shadow, {.4f, 2.7f}) && dark(shadow, {-4, 2.9f}), "A light in a tile shines out of it");
    map.legend["#"].castShadows = false;
    check(from({0, 0}).empty(), "Water is solid and casts no shadow");
    map.legend["#"].castShadows = true;
    garden.setActive(false);
    check(from({0, 0}).empty(), "Nor does what is switched off");

    auto& pillar = w.scene.createEntity("Pillar");
    pillar.transform().position = {4, 0, 0};
    pillar.transform().scale = {2, 2, 1};
    auto& sprite = pillar.add<SpriteComponent>();
    check(from({0, 0}).empty(), "Sprites cast shadows only when asked");
    sprite.castShadows = true;
    check(dark(from({0, 0}), {9, 2.8f}) && !dark(from({0, 0}), {4, .9f}), "The rectangle of a sprite");
    pillar.add<ColliderComponent>().shape = ColliderComponent::Shape::Sphere;
    check(!dark(from({0, 0}), {9, 2.8f}) && dark(from({0, 0}), {9, 2}), "or its round collider");
    check(from({4.3f, .2f}).empty(), "What holds the light is not in its way");
    sprite.castShadows = false;

    // Any maze, turned and scaled, against walking along each ray.
    garden.setActive(true);
    std::mt19937 dice(5);
    std::uniform_real_distribution<float> part(0, 1);
    int differences = 0, darker = 0, compared = 0;
    for (int round = 0; round < 12; ++round) {
        map.rows.assign(12, std::string(16, '.'));
        for (auto& row : map.rows)
            for (char& c : row) c = part(dice) < .22f ? '#' : '.';
        map.tileSize = .5f + part(dice);
        garden.transform().rotation.z = round % 3 ? part(dice) * 360 : 0;
        garden.transform().scale = {.7f + part(dice), round % 4 ? .7f + part(dice) : -1.f, 1};
        const glm::mat4 pose = garden.worldMatrix(true), toMap = glm::inverse(pose);
        const auto cell = [&](const vec2& p) {
            const vec2 at = vec2(toMap * glm::vec4(p, 0, 1)) / map.tileSize + .5f;
            return glm::ivec2(glm::floor(vec2(at.x, 1 - at.y)));
        };
        const auto place = [&] {
            return vec2(pose * glm::vec4((part(dice) * 18 - 1.5f) * map.tileSize, (1.5f - part(dice) * 14) * map.tileSize, 0, 1));
        };
        const vec2 light = place();
        const glm::ivec2 own = cell(light);
        const auto solid = [&](const vec2& p) {
            const glm::ivec2 c = cell(p);
            return c != own && c.y >= 0 && c.y < 12 && c.x >= 0 && c.x < 16 && map.rows[size_t(c.y)][size_t(c.x)] == '#';
        };
        const auto shadows = spriteShadows(w.scene, light, 100);
        for (int i = 0; i < 400; ++i) {
            const vec2 p = place(), way = p - light;
            // Rays that only just touch a corner may go either way.
            const vec2 side = glm::normalize(vec2(-way.y, way.x)) * .01f;
            int result[3] = {};
            for (int k = 0; k < 3; ++k) {
                bool in = false;
                for (int n = 0; n <= 4000 && !result[k]; ++n) {
                    const bool now = solid(light + (way + side * float(k - 1)) * (float(n) / 4000));
                    result[k] = in && !now;
                    in = now;
                }
            }
            if (result[0] != result[1] || result[1] != result[2] || solid(p + side) != solid(p - side)) continue;
            ++compared;
            darker += result[1];
            differences += dark(shadows, p) != bool(result[1]);
        }
    }
    check(compared > 3000 && darker > 500 && darker < compared - 500, "Enough of both");
    if (differences > compared / 500) std::cerr << "FAILED: " << differences << " of " << compared << " places have the wrong light\n", ++failures;
}

void shapesSuite() {
    darkness();
    distances();
    meshes();
}

// ----------------------------------------------------------------- characters

float height(World& w, vec3 at, const Entity* ignore) {
    const auto hit = Physics::raycast(w.scene, {at.x, 50, at.z}, {0, -1, 0}, 100, ignore);
    return hit ? hit.point.y : -100;
}

// Stairs up to a platform, made of boxes or triangles.
void stairs(World& w, bool mesh, float rise, float run, int steps) {
    if (!mesh) {
        w.block("Floor", {0, -.5f, 0}, {40, 1, 8});
        for (int i = 0; i < steps; ++i)
            w.block("Step", {2 + run * (i + .5f), rise * (i + 1) * .5f, 0}, {run, rise * (i + 1), 8});
        w.block("Top", {2 + run * steps + 10, rise * steps * .5f, 0}, {20, rise * steps, 8});
        return;
    }
    Model m;
    m.quad({-20, 0, -4}, {-20, 0, 4}, {2, 0, 4}, {2, 0, -4});
    for (int i = 0; i <= steps; ++i) {
        const float x = 2 + run * i, y = rise * i, end = i == steps ? x + 20 : x + run;
        if (i) m.quad({x, y - rise, -4}, {x, y - rise, 4}, {x, y, 4}, {x, y, -4});
        if (i) m.quad({x, y, -4}, {x, y, 4}, {end, y, 4}, {end, y, -4});
        else m.quad({x - 1, 0, -4}, {x - 1, 0, 4}, {end, 0, 4}, {end, 0, -4});
    }
    level(w, m.save("stairs.obj"));
}

void climbing() {
    for (const bool mesh : {false, true})
        for (const float radius : {.25f, .4f, .5f})
            for (const float speed : {.5f, 2.f, 5.f, 12.f, 30.f}) {
                World w;
                stairs(w, mesh, .2f, .3f, 10);
                auto& e = walker(w, {0, 1, 0}, radius);
                w.run(.5f);
                int air = 0, frames = 0;
                float low = 0, back = 0, last = -9;
                auto go = [&](float direction, float until) {
                    for (int i = 0; i < 60 * 30 && direction * (until - e.transform().position.x) > 0; ++i) {
                        rb(e).velocity.x = speed * direction;
                        w.physics.step(w.scene, step);
                        ++frames;
                        air += !rb(e).grounded;
                        const vec3 p = e.transform().position;
                        low = std::min(low, p.y - .9f - height(w, p, &e));
                        if (direction > 0) back = std::min(back, p.y - last), last = p.y;
                    }
                };
                go(1, 7);
                const vec3 top = e.transform().position;
                check(top.x >= 7 && near(top.y, 2.9f, .01f) && rb(e).grounded, "Walk up stairs");
                check(frames < 7.5f / speed * 60 + 20, "without losing time");
                check(back > -.01f, "and never down on the way up");
                go(-1, 0);
                check(near(e.transform().position.y, .9f, .01f) && air == 0 && low > -.01f, "and down, always on the ground");
            }
    {
        World w;
        stairs(w, false, .5f, .3f, 3);
        auto& e = walker(w, {0, 1, 0});
        w.run(4, [&] { rb(e).velocity.x = 3; });
        check(near(e.transform().position.x, 1.6f, .02f) && near(e.transform().position.y, .9f, .01f), "Not up a step that is too high");
    }
    {
        // Onto a step under a ceiling that is too low, and under one that is not.
        for (const bool room : {false, true}) {
            World w;
            stairs(w, false, .3f, 5, 1);
            w.block("Ceiling", {5, (room ? 2.2f : 2.0f) + .5f, 0}, {4, 1, 8});
            auto& e = walker(w, {0, 1, 0});
            w.run(3, [&] { rb(e).velocity.x = 3; });
            const vec3 p = e.transform().position;
            check(room ? p.x > 6 : p.x < 3.1f && p.y < 1.3f, "Only where there is room above");
        }
    }
}

void slopes() {
    for (const bool mesh : {false, true})
        for (const float angle : {20.f, 40.f, 55.f, 70.f}) {
            World w;
            const float s = std::sin(glm::radians(angle)), c = std::cos(glm::radians(angle));
            if (mesh) {
                Model m;
                m.quad({-20, 0, -5}, {-20, 0, 5}, {0, 0, 5}, {0, 0, -5});
                for (int i = 0; i < 20; ++i)
                    for (int k = -5; k < 5; ++k)
                        m.quad({i * c, i * s, k}, {i * c, i * s, k + 1}, {(i + 1) * c, (i + 1) * s, k + 1}, {(i + 1) * c, (i + 1) * s, k});
                level(w, m.save("ramp" + std::to_string(int(angle)) + ".obj"));
            } else {
                w.block("Floor", {-10, -.5f, 0}, {20, 1, 10});
                w.block("Ramp", {10 * c + .5f * s, 10 * s - .5f * c, 0}, {20, 1, 10}, {0, 0, angle});
            }
            auto& e = walker(w, {3 * c - .4f * s, 3 * s + 1.5f, .3f});
            w.run(1);
            const vec3 start = e.transform().position;
            w.run(2);
            const vec3 end = e.transform().position;
            if (angle < 45) {
                check(rb(e).grounded && glm::length(end - start) < 1e-4f, "Stand still on a slope");
                check(near(glm::degrees(std::acos(rb(e).groundNormal.y)), angle, .2f), "and know how steep it is");
                for (const float speed : {1.f, 8.f, 30.f}) {
                    e.transform().position = {-2, .9f, .3f};
                    rb(e).velocity = vec3(0);
                    w.run(.1f);
                    int air = 0;
                    const float x = e.transform().position.x, far = std::min(10.f, speed * 3);
                    w.run(far / speed, [&] { rb(e).velocity.x = speed, air += !rb(e).grounded; });
                    const vec3 up = e.transform().position;
                    check(near(up.x - x, std::round(far / speed * 60) * speed / 60, .02f) && air == 0, "Walk up at full speed");
                    w.run(far / speed, [&] { rb(e).velocity.x = -speed, air += !rb(e).grounded; });
                    check(near(e.transform().position.y, .9f, .01f) && air == 0, "and down without taking off");
                }
            } else {
                check(end.y < start.y - .2f || start.y < 1.1f, "Slide down a steep slope");
                w.run(3, [&] { if (rb(e).grounded) rb(e).velocity = vec3(0); });
                check(near(e.transform().position.y, .9f, .01f) && rb(e).grounded, "to its end");
                float high = 0;
                w.run(3, [&] { rb(e).velocity.x = 5, high = std::max(high, e.transform().position.y); });
                check(high < 1.1f, "and never walk up");
                rb(e).velocity.y = 5;
                w.run(1.5f, [&] { rb(e).velocity.x = 5; });
                w.run(4, [&] { rb(e).velocity.x = 5; });
                check(near(e.transform().position.y, .9f, .2f), "not by jumping either");
            }
        }
}

void platforms() {
    {
        World w;
        w.block("Floor", {0, -.5f, 0}, {10, 1, 10});
        auto& e = walker(w, {0, 3, 0});
        int enter = 0, leave = 0;
        float speed = 0;
        w.run(2, [&] {
            rb(e).velocity.x = rb(e).grounded ? 1 : 0;
            for (auto& event : w.physics.events()) {
                enter += event.type == ContactEvent::Type::CollisionEnter;
                leave += event.type == ContactEvent::Type::CollisionExit;
                speed = std::max(speed, event.speed);
            }
        });
        check(enter == 1 && leave == 0 && near(speed, std::sqrt(2 * 9.81f * 2.1f), .2f), "One event for landing, with its speed");
        check(Physics::outline(w.scene, e).size() == 40 * 4 + 4, "Draw a capsule");
    }
    World w;
    w.block("Floor", {0, -.5f, 0}, {10, 1, 10});
    auto& lift = w.block("Lift", {0, .1f, 20}, {4, .2f, 4});
    auto& moving = lift.add<RigidBodyComponent>();
    moving.kinematic = true;
    auto& e = walker(w, {.5f, 1.2f, 20});
    w.run(.5f);
    check(w.scene.findByUuid(rb(e).ground) == &lift, "Stand on a platform");
    vec3 offset = e.transform().position - lift.transform().position;
    int air = 0;
    float time = 0;
    w.run(8, [&] {
        time += step;
        moving.velocity = {3 * std::sin(time * 2), 4 * std::cos(time * 3), 2 * std::cos(time)};
        air += !rb(e).grounded;
    });
    check(air == 0 && glm::length(e.transform().position - lift.transform().position - offset) < .02f, "Ride it in every direction");
    check(glm::length(rb(e).groundVelocity - moving.velocity) < 1e-4f && glm::length(rb(e).velocity) < 1e-4f,
          "Its velocity is relative to the platform");
    moving.velocity = {2, 0, 0};
    w.run(.1f);
    float x = e.transform().position.x - lift.transform().position.x;
    w.run(.5f, [&] { rb(e).velocity.x = 1; });
    check(near(e.transform().position.x - lift.transform().position.x - x, .5f, .01f), "Walk on it");
    rb(e).velocity = {0, 4, 0};
    w.run(.3f);
    check(!rb(e).grounded && near(rb(e).velocity.x, 2, .01f), "Jump off with its speed");
    w.run(1);
    check(rb(e).grounded && w.scene.findByUuid(rb(e).ground) == &lift, "and land on it again");

    // Loose things: pushed when they are high, stood on, and ridden.
    World v;
    v.block("Floor", {0, -.5f, 0}, {40, 1, 10});
    auto& crate = v.block("Crate", {3, .5f, 0}, vec3(1));
    crate.add<RigidBodyComponent>();
    crate.get<ColliderComponent>()->friction = 0;
    auto& p = walker(v, {0, 1, 0});
    v.run(2, [&] { rb(p).velocity.x = 3; });
    check(crate.transform().position.x > 4 && near(p.transform().position.y, .9f, .01f), "Push a crate");
    rb(crate).velocity = vec3(0);
    p.transform().position = crate.transform().position + vec3(0, 2, 0);
    rb(p).velocity = vec3(0);
    v.run(1);
    check(v.scene.findByUuid(rb(p).ground) == &crate && near(p.transform().position.y, 1.9f, .02f), "Stand on it");
}

// Walks in changing directions over hills, stairs, ramps and pits made of one
// mesh. Returns where it ended up.
vec3 wander(const std::string& file, float speed, unsigned seed, float& lowest, float& distance) {
    World w;
    level(w, file);
    auto& e = walker(w, {float(seed % 7) - 3, 6, float(seed % 5) - 2});
    std::mt19937 random(seed);
    float angle = 0;
    int frame = 0;
    vec3 last = e.transform().position;
    w.run(20, [&] {
        if (frame++ % 40 == 0) angle = float(random() % 628) / 100;
        if (random() % 200 == 0 && rb(e).grounded) rb(e).velocity.y = 6;
        rb(e).velocity.x = std::cos(angle) * speed;
        rb(e).velocity.z = std::sin(angle) * speed;
        const vec3 p = e.transform().position;
        distance += glm::length(glm::vec2(p.x - last.x, p.z - last.z));
        last = p;
        lowest = std::min(lowest, p.y - .9f - height(w, p, &e));
    });
    return e.transform().position;
}

void meshLevel() {
    Model m;
    auto hill = [](float x, float z) { return std::sin(x * .7f) * std::cos(z * .6f) * 1.2f; };
    constexpr int size = 15;
    for (int x = -size; x < size; ++x)
        for (int z = -size; z < size; ++z) {
            auto p = [&](int i, int k) {
                const vec3 at(x + i, 0, z + k);
                return vec3(at.x, at.x > 5 && at.x < 13 && std::abs(at.z) < 5 ? 1.5f : hill(at.x, at.z), at.z);
            };
            m.quad(p(0, 0), p(0, 1), p(1, 1), p(1, 0));
        }
    for (int i = 0; i < 12; ++i) { // stairs up a block
        const float x = -10 + i * .3f, y = 1.4f + i * .25f;
        m.quad({x, y - 3, 6}, {x, y - 3, 10}, {x, y, 10}, {x, y, 6});
        m.quad({x, y, 6}, {x, y, 10}, {x + .3f, y, 10}, {x + .3f, y, 6});
    }
    for (const float z : {6.f, 10.f})
        for (int i = 0; i < 12; ++i) {
            const float x = -10 + i * .3f, y = 1.4f + i * .25f;
            m.quad({x, y - 5, z}, {x, y, z}, {x + .3f, y, z}, {x + .3f, y - 5, z});
        }
    m.quad({-6.4f, 0, 6}, {-6.4f, 0, 10}, {-6.4f, 4.15f, 10}, {-6.4f, 4.15f, 6});
    for (const auto& [a, b] : {std::pair{vec3(-size, -4, -size), vec3(size, -4, -size)}, {vec3(size, -4, -size), vec3(size, -4, size)},
                               {vec3(size, -4, size), vec3(-size, -4, size)}, {vec3(-size, -4, size), vec3(-size, -4, -size)}})
        m.quad(a, b, b + vec3(0, 60, 0), a + vec3(0, 60, 0));
    const auto file = m.save("level.obj");
    for (const float speed : {1.f, 5.f, 10.f, 20.f, 30.f})
        for (unsigned seed = 1; seed <= 6; ++seed) {
            float lowest = 0, distance = 0;
            const vec3 end = wander(file, speed, seed, lowest, distance);
            check(lowest > -.2f && std::abs(end.x) < size && std::abs(end.z) < size, "Never through a mesh level");
            if (distance < speed * 5) std::cerr << "speed " << speed << " seed " << seed << " only " << distance << '\n', ++failures;
            if (std::getenv("VERBOSE")) std::cerr << speed << " " << seed << " lowest " << lowest << " walked " << distance << '\n';
        }
    float lowest = 0, distance = 0;
    const vec3 first = wander(file, 30, 3, lowest, distance);
    for (int i = 0; i < 20; ++i) check(wander(file, 30, 3, lowest, distance) == first, "The same walk ends at the same place");
}

void walkThroughPortals() {
    for (const float speed : {2.f, 6.f, 30.f}) {
        World w;
        w.block("Floor", {0, -.5f, 0}, {40, 1, 40});
        w.block("Wall", {0, 2, -5.5f}, {40, 4, 1});
        w.block("Other wall", {-15.5f, 2, 0}, {1, 4, 40});
        auto portal = [&](const char* name, vec3 at, float yaw) -> Entity& {
            auto& e = w.scene.createEntity(name);
            e.transform().position = at;
            e.transform().rotation.y = yaw;
            e.add<PortalComponent>();
            return e;
        };
        auto &a = portal("A", {0, 1.15f, -4.99f}, 0), &b = portal("B", {-14.99f, 1.15f, 5}, 90);
        a.get<PortalComponent>()->target = b.uuid();
        b.get<PortalComponent>()->target = a.uuid();
        auto& e = walker(w, {0, 1, 0});
        rb(e).keepUpright = true;
        w.run(.3f);
        int trips = 0, air = 0;
        vec3 way(0, 0, -speed);
        for (int i = 0; i < int(7 / speed * 60); ++i) {
            rb(e).velocity.x = way.x, rb(e).velocity.z = way.z;
            w.physics.step(w.scene, step);
            air += !rb(e).grounded;
            for (const auto& event : w.physics.portalEvents()) {
                ++trips;
                way = glm::mat3(portalPassage(*w.scene.findByUuid(event.entry), *w.scene.findByUuid(event.exit))) * way;
            }
        }
        const vec3 p = e.transform().position;
        check(trips == 1 && near(p.z, 5, .02f) && p.x > -14 && p.x < -12 && near(p.y, .9f, .01f) && air == 0,
              "Walk through a portal");
        // Beside it, the wall is a wall.
        e.transform().position = {1.5f, .9f, 0};
        w.run(4 / speed + 1, [&] { rb(e).velocity = {0, 0, -speed}; });
        check(near(e.transform().position.z, -4.6f, .02f), "but not beside it");
    }
    // Falls through one in the floor even at a run, and keeps its speed.
    World w;
    w.block("Floor", {0, -.5f, 0}, {40, 1, 40});
    w.block("Wall", {-15.5f, 10, 0}, {1, 20, 40});
    auto& a = w.scene.createEntity("A");
    a.transform().position.y = .01f;
    a.transform().rotation.x = -90;
    auto& b = w.scene.createEntity("B");
    b.transform().position = {-14.99f, 12, 0};
    b.transform().rotation.y = 90;
    a.add<PortalComponent>().target = b.uuid();
    b.add<PortalComponent>().target = a.uuid();
    auto& e = walker(w, {0, 11, 0});
    rb(e).keepUpright = true;
    float out = 0;
    w.run(2, [&] { if (!w.physics.portalEvents().empty()) out = rb(e).velocity.x; });
    check(near(out, std::sqrt(2 * 9.81f * 11), .4f), "Fall into the floor, fly out of the wall");
}

void flatCharacters() {
    World w;
    w.scene.is2D = true;
    w.block("Floor", {0, -.5f, 0}, {20, 1, 1});
    w.block("Step", {5, .15f, 0}, {4, .3f, 1});
    auto& e = walker(w, {0, 1, 0});
    w.run(2, [&] { rb(e).velocity.x = 2.5f; });
    check(near(e.transform().position.y, 1.2f, .01f) && e.transform().position.z == 0, "Climb a step in 2D");
}

void characters() {
    climbing();
    slopes();
    platforms();
    meshLevel();
    walkThroughPortals();
    flatCharacters();
}
// ----------------------------------------------------------------- navigation

using State = NavAgentComponent::State;

// A wall with a way around it, stairs to a platform, and an island behind a gap.
void obstacles(World& w) {
    w.block("Ground", {0, -.5f, 0}, {24, 1, 16});
    w.block("Wall", {-4, 1.5f, -2}, {.3f, 3, 12});
    for (int i = 0; i < 8; ++i) w.block("Step", {2 + .35f * i, .125f * (i + 1), -4}, {.35f, .25f * (i + 1), 3});
    w.block("Platform", {8, 1, -4}, {6.65f, 2, 4});
    w.block("Island", {18, -.5f, 0}, {6, 1, 16});
    w.block("Pillar", {-8, 1.5f, 4}, {1, 3, 1}, {0, 30, 0});
}
Entity& agent(World& w, vec3 at) {
    auto& e = walker(w, at);
    e.add<NavAgentComponent>();
    return e;
}
void travel(World& w, Navigation& nav, float seconds, const std::function<void()>& each = [] {}) {
    w.run(seconds, [&] {
        each();
        nav.update(w.scene, step);
    });
}

void navigation() {
    const vec3 start(-10, .1f, -4), top(9, 2.1f, -4), island(18, .1f, 0);
    {
        World w;
        obstacles(w);
        Navigation nav;
        const auto way = nav.find(w.scene, start, top);
        check(way && way.points.size() > 3 && near(way.points.back().y, 2, .01f), "Find the way up");
        // Around the end of the wall at z = 4, not through it.
        bool around = false;
        for (size_t i = 0; i + 1 < way.points.size(); ++i) {
            const vec3 a = way.points[i], b = way.points[i + 1];
            if ((a.x + 4) * (b.x + 4) >= 0) continue;
            around = glm::mix(a.z, b.z, (-4 - a.x) / (b.x - a.x)) > 4.3f;
        }
        check(around && way.length > 24 && way.length < 30, "around the wall and up the stairs");
        const auto none = nav.find(w.scene, start, island);
        check(!none && none.points.empty() && !none.problem.empty() && none.nearest.x > 11.3f, "No way over a gap");
        check(!nav.find(w.scene, start, {0, 30, 0}).found && !nav.find(w.scene, start, {60, 0, 0}).found, "nor to nowhere");
        check(!nav.find(w.scene, start, top, {.4f, 1.8f, .2f, 45}).found, "nor up steps that are too high");
        check(!nav.find(w.scene, start, top, {1.7f, 1.8f, .35f, 45}).found, "nor for someone too wide");
        for (int i = 0; i < 20; ++i) {
            Navigation again;
            if (i % 2) again.find(w.scene, top, {-10, 0, 7}); // other questions first
            check(again.find(w.scene, start, top).points == way.points, "The same way every time");
        }
        w.block("Bridge", {13.5f, -.1f, 5}, {4, .2f, 1.2f});
        const auto over = nav.find(w.scene, start, island);
        check(over.found, "Notice a new bridge");
        for (const vec3& p : over.points)
            check(p.x < 12 || p.x > 15 || std::abs(p.z - 5) < .6f, "and use it");
    }
    {
        // Low ceilings, slopes and level meshes.
        World w;
        Model m;
        m.quad({-10, 0, -10}, {-10, 0, 10}, {0, 0, 10}, {0, 0, -10});
        m.quad({0, 0, -10}, {0, 0, 0}, {6, 4, 0}, {6, 4, -10});   // 34 degrees
        m.quad({0, 0, 0}, {0, 0, 10}, {3, 4, 10}, {3, 4, 0});     // 53 degrees
        m.quad({3, 4, 0}, {3, 4, 10}, {12, 4, 10}, {12, 4, 0});
        m.quad({6, 4, -10}, {6, 4, 0}, {12, 4, 0}, {12, 4, -10});
        m.quad({6, 4, 0}, {6, 0, 0}, {3, 0, 0}, {3, 4, 0});
        level(w, m.save("hill.obj"));
        Navigation nav;
        const auto way = nav.find(w.scene, {-5, 0, 5}, {5, 4, 5});
        check(way.found, "Find the slope that is not too steep");
        for (size_t i = 0; i + 1 < way.points.size(); ++i)
            for (float t = 0; t < 1; t += .05f) {
                const vec3 p = glm::mix(way.points[i], way.points[i + 1], t);
                check(p.x < .3f || p.x > 5.7f || p.z < .1f || p.x > 2.9f, "and stay on it");
            }
        w.block("Roof", {3, 3.75f, -5}, {4, .2f, 10}, {0, 0, 33.7f});
        check(!nav.find(w.scene, {-5, 0, 5}, {5, 4, 5}).found, "Not where the ceiling is too low");
        check(nav.find(w.scene, {-5, 0, 5}, {5, 4, 5}, {.4f, 1.2f, .35f, 45}).found, "except for a child");
    }
    for (const float speed : {2.f, 5.f, 12.f}) {
        // Really walk there.
        World w;
        obstacles(w);
        Navigation nav;
        auto& e = agent(w, start + vec3(0, 1, 0));
        auto& n = *e.get<NavAgentComponent>();
        n.speed = speed;
        n.stopDistance = .1f;
        n.go(top);
        float seconds = 0;
        for (; seconds < 40 && n.state != State::Arrived; seconds += step) travel(w, nav, step);
        const vec3 p = e.transform().position;
        check(n.state == State::Arrived && near(p.x, 9, .11f) && near(p.z, -4, .11f) && near(p.y, 2.9f, .02f), "Arrive");
        check(seconds < 28 / speed + 1, "without detours");
        travel(w, nav, .5f);
        check(glm::length(e.transform().position - p) < .01f, "and stay there");
        n.go(island);
        travel(w, nav, 1);
        check(n.state == State::NoPath && !n.problem.empty() && glm::length(e.transform().position - p) < .01f,
              "Say that there is no way, and stay");
        w.block("Bridge", {13.5f, -.1f, 5}, {4, .2f, 1.2f});
        travel(w, nav, 40 / speed + 2);
        check(n.state == State::Arrived && e.transform().position.x > 15, "Go as soon as there is one");
    }
    {
        // An enemy after a player who runs around the wall.
        World w;
        obstacles(w);
        Navigation nav;
        auto& player = w.scene.createEntity("Player");
        player.transform().position = {-10, 1, 6};
        auto& e = agent(w, {-1, 1, -6});
        auto& n = *e.get<NavAgentComponent>();
        n.stopDistance = 1;
        n.follow(player.uuid());
        float time = 0;
        travel(w, nav, 9, [&] {
            time += step;
            player.transform().position = {-10 + 2 * std::sin(time), 1, 6 - time};
        });
        const vec3 d = player.transform().position - e.transform().position;
        check(glm::length(d) < 1.2f && e.transform().position.x < -5, "Follow someone who moves");
        const vec3 forward = e.transform().forward();
        check(glm::dot(glm::normalize(vec3(d.x, 0, d.z)), forward) > .8f, "and face them");
        w.scene.destroyEntity(player.id());
        travel(w, nav, .5f);
        check(n.state == State::Idle && glm::length(rb(e).velocity) < .01f, "Stop when they are gone");
    }
    {
        // The whole ground of a small level.
        World w;
        obstacles(w);
        for (int i = 0; i < 200; ++i)
            w.block("Crate", {std::sin(i * 2.4f) * 14 - 30, .5f, std::cos(i * 1.7f) * 14}, vec3(1), {0, i * 17.f, 0});
        w.block("Yard", {-28, -.5f, 0}, {32, 1, 32});
        w.block("Unreachable", {-30, 8, 0}, {4, 1, 4});
        Navigation nav;
        const auto before = std::chrono::steady_clock::now();
        const auto none = nav.find(w.scene, start, {-30, 8.6f, 0});
        const float all = std::chrono::duration<float>(std::chrono::steady_clock::now() - before).count();
        check(!none.found, "Search everywhere");
        const auto again = std::chrono::steady_clock::now();
        nav.find(w.scene, {-40, 0, 14}, top);
        const float one = std::chrono::duration<float>(std::chrono::steady_clock::now() - again).count();
        std::cerr << "ground of 40 x 32 and 24 x 16 units, 218 colliders: " << all * 1000 << " ms, then " << one * 1000 << " ms for a path\n";
        check(all < 1 && one < .2f, "Fast enough for the start of a level");
    }
}
// --------------------------------------------------------------------- senses

using nlohmann::json;

Entity& drawn(World& w, const char* name, vec3 position, vec3 size, bool collides = true, const char* mesh = "primitive:cube") {
    auto& e = w.block(name, position, size);
    if (!collides) e.remove<ColliderComponent>();
    e.add<MeshRendererComponent>().meshSource = mesh;
    return e;
}

void questions() {
    World w;
    drawn(w, "Floor", {0, -.5f, 0}, {20, 1, 20});
    drawn(w, "Wall", {0, 1.5f, -4}, {6, 3, .5f});
    drawn(w, "Ball", {3, 2, 2}, vec3(1), false, "primitive:sphere");
    auto& table = drawn(w, "Table", {-3, .8f, 2}, {2, .1f, 1});
    auto& leg = drawn(w, "Leg", {-3, .375f, 2}, {.1f, .75f, .1f}, false);
    w.scene.setParent(leg, &table);
    drawn(w, "Cup", {-3, 1.05f, 2}, vec3(.2f), false);
    drawn(w, "Hidden", {0, 1, -8}, vec3(1));
    auto& camera = w.scene.createEntity("Camera");
    camera.transform().position = {0, 1.5f, 8};
    camera.add<CameraComponent>();

    auto answer = ask(w.scene, {{"ask", "distance"}, {"entities", {"Table", "Ball"}}});
    check(near(answer["gap"], std::hypot(4.5f, .65f, .0f) - .0f, .2f) && near(answer["offset"][0], 6) && answer["between"].is_null(),
          "The distance between two things");
    check(near(answer["gap"], glm::length(vec3(3, 2, 2) - vec3(-2, .85f, 2)) - .5f, .002f), "measured between their surfaces");
    answer = ask(w.scene, {{"ask", "distance"}, {"entities", {"Camera", "Hidden"}}});
    check(answer["between"]["name"] == "Wall", "What is between them");
    answer = ask(w.scene, {{"ask", "size"}, {"entity", "Table"}});
    check(near(answer["size"][1], .85f, .001f) && near(answer["min"][1], 0, .001f) && near(answer["colliderSize"][1], .1f, .001f),
          "Size with children, and of the collider");
    answer = ask(w.scene, {{"ask", "below"}, {"entity", "Ball"}});
    check(answer["below"][0]["name"] == "Floor" && near(answer["below"][0]["gap"], 1.5f, .001f) && answer["supported"] == 0, "What is below");
    answer = ask(w.scene, {{"ask", "below"}, {"entity", "Cup"}});
    check(answer["below"][0]["name"] == "Table" && near(answer["below"][0]["gap"], .1f, .001f), "First");
    answer = ask(w.scene, {{"ask", "below"}, {"entity", {-2.4f, 5, 2}}});
    check(answer["below"].size() == 1 && near(answer["below"][0]["gap"], 4.15f, .001f), "below a place");
    answer = ask(w.scene, {{"ask", "visible"}});
    std::map<std::string, json> seen, hidden;
    for (const auto& item : answer["visible"]) seen[item["name"]] = item;
    for (const auto& item : answer["hidden"]) hidden[item["name"]] = item;
    check(seen.contains("Ball") && seen["Ball"]["right"] > 20 && seen["Ball"]["right"] < 35 && seen["Ball"]["seen"] == 1, "What the camera sees");
    check(hidden.contains("Hidden") && hidden["Hidden"]["behind"] == "Wall" && !seen.contains("Hidden"), "and what hides the rest");
    camera.transform().rotation.y = 180;
    answer = ask(w.scene, {{"ask", "visible"}});
    check(answer["visible"].size() <= 1, "Nothing behind it");
    w.scene.findByName("Ball")->setActive(false);
    for (const auto& bad : {json{{"ask", "size"}, {"entity", "Nobody"}}, json{{"ask", "size"}, {"entity", "Ball"}}, json{{"ask", "smell"}}}) {
        bool refused = false;
        try { ask(w.scene, bad); } catch (const std::runtime_error&) { refused = true; }
        check(refused, "Refuse what has no answer");
    }
}

// A level that a person would call finished.
void goodLevel(World& w) {
    drawn(w, "Ground", {0, -.5f, 0}, {30, 1, 30});
    drawn(w, "Wall North", {0, 1.5f, -15}, {30.5f, 3, .5f});
    drawn(w, "Wall West", {-15, 1.5f, 0}, {.5f, 3, 30.5f}); // they meet in a corner
    drawn(w, "Picture", {-14.7f, 1.5f, 4}, {.06f, 1, 1}, false);
    drawn(w, "Crate", {4, .5f, 4}, vec3(1));
    drawn(w, "Upper crate", {4.2f, 1.5f, 4}, vec3(1));
    drawn(w, "Post", {-5, .9f, 5}, {.3f, 2, .3f}); // let into the ground
    for (int i = 0; i < 8; ++i) drawn(w, "Step", {5 + i * .35f, .125f * (i + 1), -8}, {.35f, .25f * (i + 1), 3});
    drawn(w, "Gallery", {10.2f, 1, -8}, {5, 2, 3});
    drawn(w, "Stone", {19, -.5f, 0}, {4, 1, 4});       // an easy jump over 2 units
    drawn(w, "High stone", {24, .1f, 0}, {4, 1, 4});
    auto& coin = drawn(w, "Coin", {0, 1, 8}, vec3(.4f)); // turned by a script
    coin.get<ColliderComponent>()->trigger = true;
    coin.add<ScriptComponent>().slots.push_back({"Rotator", {}, nullptr});
    auto& pit = w.block("Fell down", {0, -20, 0}, {200, 1, 200});
    pit.get<ColliderComponent>()->trigger = true;
    auto& player = walker(w, {0, 1, 0});
    player.name = "Player";
}

void levels() {
    auto problems = [](World& w, const json& options = json::object()) {
        json question = options;
        question["ask"] = "level";
        const json answer = ask(w.scene, question);
        std::string out;
        for (const auto& issue : answer["diagnostics"])
            out += (out.empty() ? "" : " ") + issue["code"].get<std::string>() + ":" + issue["entity"]["name"].get<std::string>();
        if (out.empty() != answer["ok"].get<bool>() && answer.dump().find("note") == std::string::npos) out += " not ok";
        if (std::getenv("VERBOSE")) std::cerr << answer.dump(1) << '\n';
        return out;
    };
    auto planted = [&](const char* expected, const std::function<void(World&)>& plant) {
        World w;
        goodLevel(w);
        plant(w);
        const auto found = problems(w);
        if (found != expected) std::cerr << "FAILED: expected '" << expected << "', found '" << found << "'\n", ++failures;
    };
    planted("", [](World&) {});
    planted("floating:Barrel", [](World& w) { drawn(w, "Barrel", {-3, .8f, -3}, vec3(1)); });
    planted("floating:Lamp", [](World& w) { drawn(w, "Lamp", {-3, 2.5f, -3}, vec3(.3f), false, "primitive:sphere"); });
    planted("overlap:Chest", [](World& w) { drawn(w, "Chest", {-14.9f, .5f, 0}, {.8f, 1, 1}); });
    planted("overlap:Crate", [](World& w) { drawn(w, "Crate twin", {4, .5f, 4}, vec3(1)); });
    planted("overlap:Vase", [](World& w) {
        drawn(w, "Vase", {-3, .5f, -3}, vec3(.5f), false);
        drawn(w, "Block", {-3, .5f, -3}, vec3(1), false);
    });
    planted("unreachable:Balcony", [](World& w) { drawn(w, "Balcony", {-10, 3, -10}, {5, .3f, 5}); });
    planted("gap-too-wide:Island", [](World& w) { drawn(w, "Island", {24, -.5f, -14}, {5, 1, 5}); });
    planted("unreachable:Key", [](World& w) {
        w.block("Key", {-10, 9, 9}, vec3(1)).get<ColliderComponent>()->trigger = true;
    });
    planted("player-start:Player", [](World& w) { w.scene.findByName("Player")->transform().position = {0, 1, 40}; });
    {
        World w;
        goodLevel(w);
        drawn(w, "Island", {24, -.5f, -14}, {5, 1, 5});
        check(problems(w, {{"speed", 12}}).empty(), "A faster player gets there");
        check(problems(w, {{"speed", 12}, {"jump", .2f}}) != "", "but not without jumping");
        auto& lift = drawn(w, "Lift", {18.2f, 2.5f, -14}, {2, .2f, 2});
        lift.add<RigidBodyComponent>().kinematic = true;
        const json answer = ask(w.scene, {{"ask", "level"}});
        check(answer["ok"] == true && answer["diagnostics"].size() == 1 && answer["diagnostics"][0]["severity"] == "note", "A lift may carry them");
    }
    {
        // A room closed with walls, on a mesh level with a model.
        World w;
        Model m;
        m.quad({-15, 0, -15}, {-15, 0, 15}, {15, 0, 15}, {15, 0, -15});
        m.quad({5, 0, -15}, {5, 0, 15}, {5, 1.5f, 15}, {5, 1.5f, -15}); // seen over, not climbed
        auto& e = level(w, m.save("room.obj"));
        e.add<MeshRendererComponent>().meshSource = "model:room.obj";
        walker(w, {-5, 1, 0}).name = "Player";
        check(problems(w) == "unreachable:Level", "Ground behind a wall of a level mesh");
        check(problems(w, {{"jump", 1.6f}}).empty(), "unless the player jumps over it");
    }
    {
        // A yard behind a gate, a tower with a lift, and a ledge without any way.
        World w;
        drawn(w, "Ground", {0, -.5f, 0}, {30, 1, 30});
        drawn(w, "Left wall", {-8, 1.5f, -5}, {14, 3, .5f});
        drawn(w, "Right wall", {8, 1.5f, -5}, {14, 3, .5f});
        auto& gate = drawn(w, "Gate", {0, 1.5f, -5}, {2, 3, .3f});
        drawn(w, "Tower", {10, 3, 10}, {4, 6, 4});
        auto& lift = drawn(w, "Lift", {6.6f, .1f, 10}, {2.4f, .2f, 2.4f});
        lift.add<RigidBodyComponent>().kinematic = true;
        walker(w, {0, 1, 5}).name = "Player";
        const auto trigger = [&](const char* name, vec3 at) { w.block(name, at, vec3(1)).get<ColliderComponent>()->trigger = true; };
        trigger("Exit", {0, 1, -12});
        trigger("Bell", {10, 6.8f, 10});
        check(problems(w) == "unreachable:Exit unreachable:Bell", "Nobody knows of the gate and the lift");
        gate.add<LevelHintComponent>().opens = true;
        check(problems(w) == "unreachable:Bell", "A gate that opens leads to the exit");
        auto& hint = lift.add<LevelHintComponent>();
        hint.travel = {0, 5.8f, 0};
        const json fine = ask(w.scene, {{"ask", "level"}});
        check(fine["ok"] == true && fine["assumed"]["open"] == json::array({"Gate"}) && fine["assumed"]["lifts"] == json::array({"Lift"}),
              "and a lift to the bell");
        trigger("Star", {-12, 9, 12});
        check(problems(w) == "unreachable:Star", "What has nothing to do with them is still reported");
        w.scene.destroyEntity(w.scene.findByName("Star")->id());
        hint.travel = {0, 2.5f, 0};
        check(problems(w) == "lift:Lift unreachable:Bell", "A lift that stops in the air");
        hint.travel = {-3, 0, 0}; // the parent is turned: a way up of its own
        auto& base = w.scene.createEntity("Base");
        base.transform().rotation.z = -90;
        base.transform().scale = vec3(2);
        w.scene.setParent(lift, &base);
        check(problems(w).empty(), "The way is relative to the parent");
        // A ferry over a gap, for somebody who does not jump.
        World sea;
        drawn(sea, "South", {0, -.5f, 10}, {10, 1, 8});
        drawn(sea, "North", {0, -.5f, -10}, {10, 1, 8});
        auto& ferry = drawn(sea, "Ferry", {0, -.1f, 4.4f}, {2.5f, .2f, 2.5f});
        ferry.add<RigidBodyComponent>().kinematic = true;
        walker(sea, {0, 1, 10}).name = "Player";
        const json walks = {{"jump", 0}};
        check(problems(sea, walks).find("North") != std::string::npos, "The other shore");
        ferry.add<LevelHintComponent>().travel = {0, 0, -8.8f};
        check(problems(sea, walks).empty(), "A ferry over there");
        sea.scene.createEntity("Arch").add<LevelHintComponent>().opens = true;
        check(problems(sea, walks) == "hint:Arch", "A hint that does nothing is reported");
    }
    for (const std::string name : {"firstperson", "portal", "basic3d", "multiplayer"}) {
        World w;
        SceneSerializer io(w.scene, fs::path(VKE_EDITOR_TEMPLATE_DIR) / name);
        std::string error;
        check(io.loadFromFile(fs::path(VKE_EDITOR_TEMPLATE_DIR) / name / "scenes/main.scene", error), "Open a template");
        const auto found = problems(w);
        if (!found.empty()) std::cerr << "FAILED: template " << name << ": " << found << '\n', ++failures;
    }
}

void senses() {
    questions();
    levels();
}
// ------------------------------------------------------------------- project

// The new components in files, and pictures of a real project.
int project() {
    Model m;
    m.quad({-9, 0, -9}, {-9, 0, 9}, {9, 0, 9}, {9, 0, -9});
    m.save("ground.obj");
    std::string error;
    json scene = json::parse(R"({"version": 2, "entities": [
        {"id": "0000000000000001", "name": "Ground", "transform": {}, "collider": {"shape": "mesh"},
         "meshRenderer": {"mesh": "model:ground.obj"}},
        {"id": "0000000000000002", "name": "Walker", "transform": {"position": [-2, 1, 0]}, "rigidBody": {},
         "collider": {"shape": "capsule", "radius": 0.3, "height": 1.5}, "character": {"stepHeight": 0.2},
         "navAgent": {"speed": 4, "target": {"entity": "0000000000000003"}},
         "meshRenderer": {"mesh": "primitive:cube"}},
        {"id": "0000000000000003", "name": "Goal", "transform": {"position": [6, 0.5, 0]}, "meshRenderer": {"mesh": "primitive:sphere"}},
        {"id": "0000000000000004", "name": "Camera", "transform": {"position": [0, 6, 9], "rotation": [-35, 0, 0]}, "camera": {}},
        {"id": "0000000000000005", "name": "Below", "transform": {"position": [0, -3, 0]}, "meshRenderer": {"mesh": "primitive:cube"}}]})");
    auto save = [&] {
        check(writeFileAtomic(scratch / "scenes/main.scene", scene.dump(), error), "Write a scene");
        return checkProject(scratch, json::object());
    };
    fs::create_directories(scratch / "scenes");
    check(writeFileAtomic(scratch / "project.json", R"({"name": "World", "dimension": "3D"})", error), "Write a project");
    check(save().empty(), "Accept capsules, meshes, characters and agents");
    Scene read;
    SceneSerializer io(read, scratch);
    check(io.loadFromFile(scratch / "scenes/main.scene", error) && io.warnings().empty(), "Load them");
    const auto* c = read.findByName("Walker")->get<ColliderComponent>();
    check(c->shape == ColliderComponent::Shape::Capsule && c->height == 1.5f && read.findByName("Walker")->has<CharacterComponent>(), "with their values");
    const auto again = json::parse(io.serialize());
    check(again["entities"][0]["collider"]["shape"] == "mesh" && !again["entities"][0]["collider"].contains("height") &&
              again["entities"][1]["navAgent"]["target"]["entity"] == "0000000000000003", "Save them");
    check(renameReferences(R"({"entities": [{"collider": {"shape": "mesh", "mesh": "model:a.obj"}}]})", "a.obj", "b.obj").find("model:b.obj") != std::string::npos,
          "Follow a renamed file");
    scene["entities"][0]["collider"]["mesh"] = "model:gone.obj";
    scene["entities"][4]["collider"] = {{"shape", "mesh"}};
    scene["entities"][1]["character"]["maxSlope"] = 120;
    std::string codes;
    for (const auto& issue : save()) codes += issue["code"].get<std::string>() + " ";
    check(codes == "missing-asset out-of-range invalid-mesh ", "Report a missing file, a wrong value and a mesh without a model");
    scene["entities"][0]["collider"].erase("mesh");
    scene["entities"][4].erase("collider");
    scene["entities"][1]["character"]["maxSlope"] = 45;
    save();

    const auto shot = [&](json request) {
        request.update({{"mode", "shot"}, {"out", (scratch / "out.png").string()}, {"width", 320}, {"height", 180}});
        return runGame(scratch, request, 60);
    };
    json result = shot({{"ids", true}, {"duration", 4}});
    if (!result.value("ok", false)) {
        const auto why = result.value("error", "");
        std::cerr << "Cannot draw: " << why << "\n";
        check(why.find("Vulkan") != std::string::npos, "Take a picture");
        return 77;
    }
    json agent;
    for (const auto& e : result["entities"]) if (e["name"] == "Walker") agent = e;
    check(agent["navigation"]["state"] == "arrived" && agent["ground"] == "Ground" && near(agent["position"][0], 6, .6f),
          "An agent from a scene file follows its target in a game");
    const json picture = result["pictures"][0];
    std::map<std::string, int> pixels;
    std::set<std::string> colors;
    int all = 0;
    for (const auto& e : picture["entities"]) pixels[e["name"]] = e["pixels"], colors.insert(e["color"]), all += int(e["pixels"]);
    check(pixels.size() == 3 && colors.size() == 3 && pixels["Ground"] > 5000 && pixels["Goal"] > 10 && all < 320 * 180,
          "A color for each entity, with its size");
    check(picture["hidden"] == json::array({"Below"}), "and a list of the hidden ones");
    result = shot({{"ids", true}, {"view", "top"}});
    const json top = result["pictures"][0];
    // The ground is 18 units wide, and something 3 units below it is not seen.
    json ground;
    for (const auto& e : top["entities"]) if (e["name"] == "Ground") ground = e;
    const float wide = (int(ground["box"][2]) - int(ground["box"][0]) + 1) * top["unitsPerPixel"].get<float>();
    check(near(wide, 18, .3f) && top["up"] == "-z", "Measure in a picture from above");
    result = runGame(scratch, {{"mode", "ask"}, {"duration", 4}, {"question", {{"ask", "distance"}, {"entities", {"Walker", "Goal"}}}}}, 60);
    check(result["ok"] == true && near(result["centers"], .5f, .3f), "Ask while the game runs");
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    const std::string suite = argc > 1 ? argv[1] : "";
    char pattern[] = "/tmp/vke-world-XXXXXX";
    scratch = ::mkdtemp(pattern);
    const std::pair<const char*, void (*)()> suites[] = {
        {"callbacks", callbacks}, {"shapes", shapesSuite}, {"characters", characters}, {"navigation", navigation}, {"senses", senses}};
    for (const auto& [name, run] : suites)
        if (suite.empty() || suite == name) run();
    const int skipped = suite.empty() || suite == "project" ? project() : 0;
    fs::remove_all(scratch);
    return failures ? 1 : skipped;
}
