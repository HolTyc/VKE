// Physics, input and audio without a window or GPU.
#include "Check.hpp"

#include <vke/Audio.hpp>
#include <vke/File.hpp>
#include <vke/Input.hpp>
#include <vke/Physics.hpp>
#include <vke/Portal.hpp>
#include <vke/Scene.hpp>
#include <vke/Trace.hpp>
#include <vke/Window.hpp>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <unistd.h>

using namespace vke;
using glm::vec3;

namespace {
constexpr float step = 1.f / 60;
using Type = ContactEvent::Type;

struct World {
    Scene scene;
    Physics physics;
    int events[4] = {};

    explicit World(bool flat) { scene.is2D = flat; }

    Entity& block(const char* name, vec3 position, vec3 size, float turn = 0) {
        auto& e = scene.createEntity(name);
        e.transform().position = position;
        e.transform().scale = size;
        e.transform().rotation.z = turn;
        e.add<ColliderComponent>();
        return e;
    }
    Entity& body(const char* name, vec3 position, vec3 size = vec3(1), bool ball = false) {
        auto& e = block(name, position, size);
        if (ball) e.get<ColliderComponent>()->shape = ColliderComponent::Shape::Sphere;
        e.add<RigidBodyComponent>();
        return e;
    }
    template <typename Each>
    void run(float seconds, Each&& each) {
        for (int i = 0; i < int(std::round(seconds / step)); ++i) {
            each();
            physics.step(scene, step);
            for (const auto& event : physics.events()) ++events[int(event.type)];
        }
    }
    void run(float seconds) { run(seconds, [] {}); }
    int count(Type type) const { return events[int(type)]; }
};
RigidBodyComponent& rb(Entity& e) { return *e.get<RigidBodyComponent>(); }
vec3& at(Entity& e) { return e.transform().position; }
bool near(float a, float b, float tolerance = .02f) { return std::abs(a - b) <= tolerance; }

void restingProps() {
    World w(false);
    auto& ground = w.block("Floor", {0,-.5f,0}, {40,1,40});
    auto& cup = w.body("Cup", {0,1,0}, {.07f,.08f,.07f});
    rb(cup).tumble = true;
    cup.transform().rotation = {13,8,66};
    rb(cup).angularVelocity = {.4f,1.3f,-2};
    auto& can = w.body("Can", {0,2,2});
    auto& barrel = w.body("Barrel", {0,.5f,-3});
    for (auto* e : {&can, &barrel}) {
        auto& c = *e->get<ColliderComponent>();
        c.shape = ColliderComponent::Shape::Cylinder;
        c.height = 1.5f;
        c.radius = .5f;
        rb(*e).tumble = true;
    }
    const auto cap = Physics::raycast(w.scene, {.45f,4,2}, {0,-1,0}, 4);
    check(cap.entity == &can && near(cap.distance,1.25f) && cap.normal.y > .99f, "Flat cap near the rim");
    auto side = Physics::raycast(w.scene, {0,2,4}, {0,0,-1}, 3);
    check(side.entity == &can && near(side.distance,1.5f), "Ray enters a round cylinder wall");
    barrel.transform().rotation.x = 90;
    rb(barrel).velocity.x = 2;
    w.run(.5f);
    check(rb(barrel).angularVelocity.z < -1 && near(at(barrel).y,.5f), "Cylinder rolls on its side");
    w.run(11.5f);
    check(rb(can).sleeping && near(at(can).y,.75f), "Cylinder stands on its flat end");
    check(rb(cup).sleeping && rb(cup).tumble && rb(cup).angularVelocity == vec3(0), "Small tumbling cup goes to sleep");
    rb(cup).velocity.y = 1;
    w.run(step);
    check(!rb(cup).sleeping && rb(cup).velocity.y > .5f, "An impulse wakes a resting prop");
    at(ground).y -= 3;
    w.run(.2f);
    check(!rb(can).sleeping && rb(can).velocity.y < -1, "Removal of support wakes a prop");
}

void tumbling() {
    World w(false);
    w.block("Ground", {0,-.5f,0}, {60,1,60});
    auto& ball = w.body("Rolling", {0,.5f,0}, vec3(1), true);
    rb(ball).tumble = true;
    rb(ball).velocity.x = 2;
    auto& crate = w.body("Crate", {0,2,4}, {1,2,1});
    rb(crate).tumble = true;
    crate.transform().rotation.z = 60;
    auto& still = w.body("Centered", {0,2,-4});
    rb(still).tumble = true;
    w.run(.5f);
    check(rb(ball).angularVelocity.z < -1 && rb(ball).velocity.x < 2, "Friction turns translation into rolling");
    w.run(3);
    check(glm::length(rb(still).angularVelocity) < .001f, "Centered contact has no torque");
    check(near(at(crate).y,.5f,.05f) && std::abs(crate.transform().up().x) > .99f &&
          glm::length(rb(crate).angularVelocity) < .1f, "An off-center hit tips a crate onto its side and it settles");
    auto& offset = w.body("Offset crate", {0,1.8f,9}, vec3(.6f));
    offset.get<ColliderComponent>()->offset.y = .5f;
    rb(offset).tumble = true;
    offset.transform().rotation.z = 35;
    rb(offset).angularVelocity.z = 1.5f;
    rb(offset).velocity.x = 1;
    rb(offset).damping = .35f;
    w.run(4);
    const auto settled = at(offset);
    w.run(2);
    check(glm::length(at(offset) - settled) < .001f && glm::length(rb(offset).velocity) < .001f,
          "An offset crate stays at rest after landing");
    const auto rotation = ball.transform().rotation;
    w.physics.interpolate(w.scene, .5f);
    check(rotation != ball.transform().rotation, "Interpolate angular motion");
    w.physics.prepare(w.scene);
    check(rotation == ball.transform().rotation, "Restore the fixed pose");
    w.physics.interpolate(w.scene, .5f);
    ball.transform().rotation.y = 42;
    w.physics.prepare(w.scene);
    check(ball.transform().rotation.y == 42, "A script can take over rotation");
}

void layers(bool flat) {
    using C = ColliderComponent;
    World w(flat);
    w.physics.gravity = {};
    auto& crate = w.block("Crate", {2, 0, 0}, vec3(1));
    auto& wall = w.block("Wall", {4, 0, 0}, vec3(1));
    auto& front = *crate.get<C>();
    front.layer = 15;
    auto ray = [&](int mask) { return Physics::raycast(w.scene, {}, {1, 0, 0}, 6, nullptr, mask); };
    check(ray(C::allLayers).entity == &crate && !ray(0), "All layers and no layers");
    const auto hit = ray(C::layerBit(0));
    check(hit.entity == &wall && near(hit.distance, 3.5f), "One ray skips the crate and measures from the original point");
    front.mask = 0;
    check(ray(C::layerBit(15)).entity == &crate, "Ray selection is independent of the contact mask");
    auto& ball = w.body("Ball", {}, vec3(.5f), true);
    auto& moving = *ball.get<C>();
    moving.layer = 1;
    moving.mask = C::layerBit(15);
    rb(ball).velocity.x = 300;
    w.run(step);
    check(near(at(ball).x, 5) && w.physics.events().empty(), "Either side can veto a swept collision");
    rb(ball).velocity = {};
    at(ball) = at(crate);
    front.trigger = true;
    w.run(step);
    check(w.physics.events().empty(), "An excluded trigger sends no events");
    front.mask = C::layerBit(1);
    w.run(step);
    check(w.count(Type::TriggerEnter) == 1, "Mutual masks enable the trigger");
    moving.mask = 0;
    w.run(2 * step);
    check(w.count(Type::TriggerExit) == 1 && w.physics.events().empty(), "Changing a mask ends contact exactly once");
    moving.mask = C::layerBit(15);
    front.trigger = false;
    at(ball) = {};
    rb(ball).velocity.x = 300;
    w.run(step);
    check(w.count(Type::CollisionEnter) == 1 && at(ball).x < 1.3f, "Allowed layers still stop fast bodies");
}

void resting(bool flat) {
    World w(flat);
    w.block("Ground", {0, -.5f, 0}, {20, 1, 20});
    auto& box = w.body("Box", {0, 3, 0});
    auto& ball = w.body("Ball", {3, 3, 0}, vec3(1), true);
    w.run(.2f);
    check(!rb(box).grounded && rb(box).velocity.y < -1.5f, "Fall");
    w.run(3);
    check(near(at(box).y, .5f, .01f) && near(at(ball).y, .5f, .01f), "Land on the ground");
    check(rb(box).grounded && rb(ball).grounded, "and know it");
    check(w.count(Type::CollisionEnter) == 2 && w.count(Type::CollisionExit) == 0, "One event for each landing");
    const float y = at(box).y;
    w.run(2);
    check(near(at(box).y, y, 1e-4f) && glm::length(rb(box).velocity) < .01f, "Rest without jitter");
    rb(box).velocity.y = 5;
    w.run(step);
    check(!rb(box).grounded && w.count(Type::CollisionExit) == 1, "Leave the ground at once");
    w.run(.3f);
    check(at(box).y > 1.3f, "Jump");
}

void fast(bool flat) {
    for (const bool ball : {false, true})
        for (const float speed : {30.f, 200.f, 3000.f}) {
            World w(flat);
            w.physics.gravity = vec3(0);
            w.block("Wall", {10, 0, 0}, {.05f, 4, 4});
            auto& shot = w.body("Shot", {0, .3f, 0}, vec3(.2f), ball);
            rb(shot).velocity.x = speed;
            w.run(1);
            check(at(shot).x < 10 && at(shot).x > 9.5f, "Fast bodies stop at a thin wall");

            World t(flat);
            t.physics.gravity = vec3(0);
            t.block("Gate", {10, 0, 0}, {.05f, 4, 4}).get<ColliderComponent>()->trigger = true;
            auto& runner = t.body("Runner", {0, 0, 0}, vec3(.2f), ball);
            rb(runner).velocity.x = speed;
            t.run(1);
            check(near(at(runner).x, speed, speed * .01f), "Triggers do not block");
            check(t.count(Type::TriggerEnter) == 1 && t.count(Type::TriggerExit) == 1 && !t.count(Type::CollisionEnter),
                  "A fast body still sets off a thin trigger, once");
        }
}

// The classic trouble with tile maps: catching on the seams between them.
void tiles(bool flat) {
    for (const bool ball : {false, true})
        for (const float speed : {1.7f, 5.f, 11.3f}) {
            World w(flat);
            for (int i = 0; i < 40; ++i) w.block("Tile", {float(i), -.5f, 0}, vec3(1, 1, 3));
            auto& runner = w.body("Runner", {1, .5f, 0}, vec3(.8f), ball);
            runner.get<ColliderComponent>()->friction = 0;
            w.run(.5f);
            const float start = at(runner).x;
            float lowest = 1e9f;
            w.run(2, [&] {
                rb(runner).velocity.x = speed;
                lowest = std::min(lowest, at(runner).y);
            });
            check(near(at(runner).x, start + speed * 2, .02f + speed * step) && lowest > .39f, "Run over a row of tiles");

            World v(flat);
            for (int i = 0; i < 40; ++i) v.block("Tile", {1, 4 - float(i), 0}, vec3(1, 1, 3));
            auto& faller = v.body("Faller", {.05f, 2, 0}, vec3(.8f), ball);
            at(faller).x = .05f;
            v.run(1.5f, [&] { rb(faller).velocity.x = speed; });
            const float expected = 2 - .5f * 9.81f * 1.5f * 1.5f;
            check(near(at(faller).y, expected, .2f), "Slide down a wall of tiles while pushing against it");
            check(at(faller).x < .11f, "without entering it");
        }
}

void motion(bool flat) {
    {
        World w(flat);
        w.block("Ground", {0, -.5f, 0}, {20, 1, 20});
        auto& ball = w.body("Ball", {0, 3, 0}, vec3(1), true);
        ball.get<ColliderComponent>()->bounciness = 1;
        float highest = 0;
        int bounces = 0;
        w.run(4, [&] {
            if (rb(ball).velocity.y > 5) highest = std::max(highest, at(ball).y);
        });
        bounces = w.count(Type::CollisionEnter);
        check(bounces >= 2 && bounces <= 4, "Bounce");
        w.run(1.5f, [&] { highest = std::max(highest, at(ball).y); });
        check(near(highest, 3, .35f), "Full bounciness keeps the height");
    }
    {
        World w(flat);
        auto& platform = w.body("Platform", {0, 0, 0}, {4, .5f, 4});
        rb(platform).kinematic = true;
        auto& rider = w.body("Rider", {0, 1, 0});
        w.run(.5f);
        rb(platform).velocity = {1.5f, 1, 0};
        w.run(3);
        check(near(at(platform).x, 4.5f) && near(at(platform).y, 3), "Kinematic bodies follow their velocity");
        check(near(at(rider).x, 4.5f, .4f) && near(at(rider).y, 3.75f, .02f), "and carry what stands on them");
    }
    {
        World w(flat);
        w.block("Ground", {0, -.5f, 0}, {60, 1, 20});
        std::vector<Entity*> stack;
        for (int i = 0; i < 6; ++i) stack.push_back(&w.body("Box", {0, .5f + i * 1.05f, 0}));
        w.run(6);
        for (int i = 0; i < 6; ++i)
            check(near(at(*stack[i]).y, .5f + i, .05f) && near(at(*stack[i]).x, 0), "Stacks stand still");
        auto& pusher = w.body("Pusher", {-5, .5f, 0});
        rb(pusher).mass = 50;
        w.run(3, [&] { rb(pusher).velocity.x = 3; });
        check(at(*stack[0]).x > 3 && at(pusher).x < at(*stack[0]).x - .9f, "Push another body");
    }
    {
        World w(flat);
        w.block("Ramp", {0, 0, 0}, {20, 1, 20}, -30);
        auto& ball = w.body("Ball", {-2, 3, 0}, vec3(1), true);
        ball.get<ColliderComponent>()->friction = 0;
        auto& box = w.body("Box", {-2, 5, 0});
        box.get<ColliderComponent>()->friction = 0;
        w.run(1.5f);
        check(rb(ball).velocity.x > 3 && near(rb(ball).velocity.y, -rb(ball).velocity.x * std::tan(glm::radians(30.f)), .2f),
              "Roll down a slope");
        check(rb(box).velocity.x > 2 && rb(box).velocity.y < -1, "Slide down a slope");
        auto& grip = w.body("Grip", {4, 3, 0});
        grip.get<ColliderComponent>()->friction = 2;
        w.scene.findByName("Ramp")->get<ColliderComponent>()->friction = 2;
        w.run(1);
        const vec3 held = at(grip);
        w.run(1);
        check(glm::length(at(grip) - held) < .05f, "Friction holds a body on a slope");
    }
    {
        // Inside something at the start: get out, do not explode.
        World w(flat);
        w.block("Ground", {0, -.5f, 0}, {20, 1, 20});
        auto& box = w.body("Box", {0, .1f, 0});
        float fastest = 0;
        w.run(2, [&] { fastest = std::max(fastest, glm::length(rb(box).velocity)); });
        check(near(at(box).y, .5f, .02f) && fastest < 1, "Leave an overlap gently");
    }
}

void structure() {
    World w(true);
    w.block("Ground", {0, -.5f, 0}, {20, 1, 1});
    // A body made of two parts, with a sensor below it.
    auto& body = w.scene.createEntity("Body");
    at(body) = {0, 3, 0};
    body.add<RigidBodyComponent>();
    auto& part = w.block("Part", {0, 0, 0}, {1, 1, 1});
    auto& foot = w.block("Foot", {0, -1, 0}, {.5f, 1, 1});
    w.scene.setParent(part, &body, false);
    w.scene.setParent(foot, &body, false);
    w.run(2);
    check(near(at(body).y, 1.5f, .02f), "Colliders on children belong to the body");
    check(at(foot) == vec3(0, -1, 0), "Children keep their local position");
    check(rb(body).grounded, "Any part can stand on something");

    // Two static things never report each other. A trigger needs a body.
    check(w.count(Type::CollisionEnter) == 1, "Parts of one body ignore each other");
    foot.get<ColliderComponent>()->trigger = true;
    w.run(2);
    check(w.count(Type::TriggerEnter) == 1 && w.count(Type::CollisionExit) == 1 && near(at(body).y, .5f, .02f),
          "A collider can turn into a trigger");

    // Destroying a body while it touches something is not an event.
    const int before = w.count(Type::TriggerExit) + w.count(Type::CollisionExit);
    w.scene.destroyEntity(body.id());
    w.run(.1f);
    check(w.count(Type::TriggerExit) + w.count(Type::CollisionExit) >= before, "Survive destroyed entities");
}

Entity& portal(World& w, const char* name, vec3 position, vec3 rotation) {
    auto& e = w.scene.createEntity(name);
    e.transform().position = position;
    e.transform().rotation = rotation;
    e.add<PortalComponent>().size = {1.4f, 2.3f};
    return e;
}
void link(Entity& a, Entity& b) {
    a.get<PortalComponent>()->target = b.uuid();
    b.get<PortalComponent>()->target = a.uuid();
}

void portals() {
    // One portal in a wall facing +Z, the other in a wall facing +X.
    auto room = [](World& w) -> std::pair<Entity*, Entity*> {
        w.block("Floor", {0, -.5f, 0}, {60, 1, 60});
        w.block("North", {0, 5, -5.5f}, {20, 10, 1});
        w.block("West", {-10.5f, 5, 10}, {1, 10, 20});
        auto& a = portal(w, "A", {0, 1.15f, -4.99f}, {0, 0, 0});
        auto& b = portal(w, "B", {-9.99f, 1.15f, 10}, {0, 90, 0});
        link(a, b);
        return {&a, &b};
    };
    for (const float speed : {2.f, 9.f, 60.f}) {
        World w(false);
        auto [a, b] = room(w);
        auto& cube = w.body("Cube", {.2f, .5f, 0}, vec3(.6f));
        cube.get<ColliderComponent>()->friction = 0;
        cube.get<RigidBodyComponent>()->gravityScale = 0;
        rb(cube).velocity = {0, 0, -speed};
        int trips = 0;
        w.run(12 / speed, [&] { trips += int(w.physics.portalEvents().size()); });
        trips += int(w.physics.portalEvents().size());
        check(trips == 1 && near(at(cube).z, 10.2f, .02f) && at(cube).x > -9.5f, "Go in one portal and out of the other");
        check(near(rb(cube).velocity.x, speed, .01f) && near(rb(cube).velocity.z, 0, .01f), "Keep the speed, change the course");
        // It travels as far as it would have without portals.
        check(near(at(cube).x - -9.99f, speed * std::round(12 / speed / step) * step - 4.99f, .02f * speed * step + .02f),
              "without losing any distance");
        check(std::abs(std::abs(glm::dot(cube.transform().right(), vec3(0, 0, 1))) - 1) < 1e-3f, "Turn with the portals");
    }
    {
        // Beside the opening the wall is still a wall, also for its edges.
        World w(false);
        room(w);
        auto& miss = w.body("Miss", {1.5f, .5f, 0}, vec3(.6f));
        auto& edge = w.body("Edge", {.6f, .5f, 0}, vec3(.6f));
        for (Entity* e : {&miss, &edge}) e->get<ColliderComponent>()->friction = 0, rb(*e).velocity = {0, 0, -6};
        w.run(2, [&] { rb(miss).velocity.z = rb(edge).velocity.z = -6; });
        check(near(at(miss).z, -4.7f, .02f) && near(at(edge).z, -4.7f, .02f), "The wall holds beside the opening");
        // Sideways inside the opening: the edge stops it.
        auto& inside = w.body("Inside", {0, .5f, -4.95f}, vec3(.6f));
        rb(inside).gravityScale = 0;
        w.run(1, [&] { rb(inside).velocity = {3, 0, 0}; });
        check(at(inside).x < .42f && at(inside).x > .35f, "The edge of a portal is solid");
        check(rb(inside).through != 0, "Know what is halfway through");
    }
    {
        // Momentum, a function of mass and velocity, is conserved.
        World w(false);
        w.block("Floor", {0, -.5f, 0}, {20, 1, 20});
        w.block("Wall", {-10.5f, 10, 0}, {1, 20, 20});
        auto& a = portal(w, "A", {0, .01f, 0}, {-90, 0, 0});
        auto& b = portal(w, "B", {-9.99f, 10, 0}, {0, 90, 0});
        link(a, b);
        auto& cube = w.body("Cube", {0, 11, 0}, vec3(.6f));
        rb(cube).keepUpright = true;
        float out = 0;
        w.run(1.8f, [&] {
            if (!w.physics.portalEvents().empty()) out = rb(cube).velocity.x;
        });
        check(near(out, std::sqrt(2 * 9.81f * 11), .4f), "Speedy thing goes in, speedy thing comes out");
        check(cube.transform().rotation == vec3(0), "An upright body is not turned");
    }
    {
        // Closed portals are walls.
        World w(false);
        auto [a, b] = room(w);
        b->get<PortalComponent>()->open = 0;
        auto& cube = w.body("Cube", {0, .5f, 0}, vec3(.6f));
        cube.get<ColliderComponent>()->friction = 0;
        w.run(2, [&] { rb(cube).velocity.z = -6; });
        check(near(at(cube).z, -4.7f, .02f), "Nothing enters a closed portal");
        b->get<PortalComponent>()->open = 1;
        check(portalBetween(w.scene, {0, 1, 0}, {0, 1, -8}) == a && !portalBetween(w.scene, {2, 1, 0}, {2, 1, -8}) &&
                  !portalBetween(w.scene, {0, 1, -8}, {0, 1, 0}),
              "Find the portal on a line, from its front only");
        const vec3 through = portalPassage(*a, *b) * glm::vec4(.5f, 1.15f, -3.99f, 1);
        check(glm::length(through - vec3(-10.99f, 1.15f, 10.5f)) < 1e-3f, "What is in front of one is behind the other");
    }
    {
        // Two portals above each other: falling forever, never through them.
        World w(false);
        w.block("Floor", {0, -.5f, 0}, {20, 1, 20});
        w.block("Ceiling", {0, 6.5f, 0}, {20, 1, 20});
        link(portal(w, "A", {0, .01f, 0}, {-90, 0, 0}), portal(w, "B", {0, 5.99f, 0}, {90, 0, 0}));
        auto& cube = w.body("Cube", {.1f, 3, .1f}, vec3(.6f));
        bool contained = true;
        w.run(5, [&] {
            contained &= at(cube).y > -.1f && at(cube).y < 6.1f && std::abs(at(cube).x) < .5f;
            rb(cube).velocity = glm::clamp(rb(cube).velocity, vec3(-40), vec3(40));
        });
        check(contained && rb(cube).velocity.y < -39, "Fall endlessly between two portals");
    }
}

void raycasts() {
    World w(false);
    auto& wall = w.block("Wall", {0, 0, -5}, {4, 4, 1}, 45);
    auto& ball = w.body("Ball", {0, 0, -2}, vec3(1), true);
    w.block("Gate", {0, 0, -1}, vec3(1)).get<ColliderComponent>()->trigger = true;
    auto hit = Physics::raycast(w.scene, {0, 0, 5}, {0, 0, -3}, 50);
    check(hit.entity == &ball && near(hit.distance, 6.5f) && near(hit.normal.z, 1), "Hit the first solid thing");
    hit = Physics::raycast(w.scene, {0, 0, 5}, {0, 0, -1}, 50, &ball);
    check(hit.entity == &wall && near(hit.point.z, -4.5f) && near(hit.normal.z, 1), "Ignore an entity");
    check(!Physics::raycast(w.scene, {2.3f, 2.3f, 5}, {0, 0, -1}, 50) && Physics::raycast(w.scene, {2.6f, 0, 5}, {0, 0, -1}, 50),
          "Respect rotation");
    check(!Physics::raycast(w.scene, {0, 0, 5}, {0, 0, -1}, 6) && !Physics::raycast(w.scene, {0, 0, 5}, {0, 0, 1}, 50),
          "Stop at the given distance");
}

void interpolation() {
    World w(true);
    w.physics.gravity = vec3(0);
    auto& body = w.body("Body", {0, 0, 0});
    rb(body).velocity.x = 6;
    float remaining = 0, last = 0, simulated = 0;
    const float dt = 1.f / 144;
    for (int frame = 0; frame < 288; ++frame) {
        w.physics.prepare(w.scene);
        for (remaining += dt; remaining >= step - 1e-5f; remaining = std::max(remaining - step, 0.f)) {
            w.physics.step(w.scene, step);
            simulated = at(body).x;
        }
        w.physics.interpolate(w.scene, remaining / step);
        // After the first steps the body has to advance evenly every frame.
        if (frame > 10) check(near(at(body).x - last, 6 * dt, .002f), "Smooth motion between steps");
        last = at(body).x;
    }
    check(near(simulated, 12, .15f), "The same speed at any frame rate");
    at(body).x = 50; // a script teleports it
    w.physics.prepare(w.scene);
    check(at(body).x == 50, "Scripts can move bodies between steps");
    w.physics.interpolate(w.scene, .5f);
    check(at(body).x == 50, "without being pulled back");
}

void repeatable() {
    auto play = [] {
        World w(false);
        w.block("Ground", {0, -.5f, 0}, {20, 1, 20});
        for (int i = 0; i < 40; ++i)
            w.body("Body", {std::sin(i * 1.3f) * 2, 1 + i * .4f, std::cos(i * 2.1f) * 2}, vec3(.5f + .02f * i), i % 2);
        w.run(4);
        std::vector<vec3> out;
        for (const auto& e : w.scene.entities()) out.push_back(at(*e));
        return out;
    };
    const auto first = play();
    check(first == play(), "The same start gives the same result");
    for (size_t i = 1; i < first.size(); ++i) check(first[i].y > .1f && std::isfinite(first[i].x), "Nothing falls through");
}

void inputs() {
    Window window(64, 64, "input");
    Input input;
    std::string down;
    input.source = [&](const std::string& name) { return name == down ? 1.f : name == "LeftStickLeft" && down == "half" ? .4f : 0.f; };
    int seen = 0;
    auto fixed = [&](int count) {
        for (int i = 0; i < count; ++i) {
            input.beginFixed();
            seen += input.pressed("jump");
            input.endFixed();
        }
    };
    input.poll(window);
    down = "Space";
    input.poll(window);
    check(input.pressed("jump") && input.held("jump") && !input.released("jump"), "Press an action");
    fixed(0); // a frame without a fixed step
    input.poll(window);
    check(!input.pressed("jump") && input.held("jump"), "Pressed lasts one frame");
    fixed(2);
    check(seen == 1, "A fixed step sees a press exactly once");
    down = "";
    input.poll(window);
    check(input.released("jump") && !input.held("jump"), "Release an action");
    down = "A";
    input.poll(window);
    check(input.axis("move_x") == -1 && input.held("move_x"), "Negative side of an axis");
    down = "half";
    input.poll(window);
    check(near(input.axis("move_x"), -.4f) && !input.held("move_x"), "Analog axis");
    check(input.axis("nothing") == 0 && !input.pressed("nothing"), "Unknown actions are silent");
    window.setVirtualCursor(100, 40);
    input.resetMouse(window);
    window.setVirtualCursor(120, 45);
    input.poll(window);
    window.setVirtualCursor(130.5, 37);
    input.poll(window);
    check(input.mouseDelta() == glm::vec2(10.5, -8), "Mouse delta is relative to the previous frame");
    input.beginFixed();
    check(input.mouseDelta() == glm::vec2(30.5, -3), "Mouse motion accumulates until the first fixed step");
    input.endFixed();
    input.beginFixed();
    check(input.mouseDelta() == glm::vec2(0), "Multiple fixed steps never repeat mouse motion");
    input.endFixed();
    check(input.mouseDelta() == glm::vec2(10.5, -8), "The frame still sees its own movement");
    input.poll(window);
    check(input.mouseDelta() == glm::vec2(0), "A stationary mouse clears the frame delta");
    for (const auto& action : Input::defaults())
        for (const auto* side : {&action.positive, &action.negative})
            for (const auto& name : *side)
                check(std::find(Input::bindings().begin(), Input::bindings().end(), name) != Input::bindings().end(),
                      "Default bindings exist");
}

void sounds(const std::filesystem::path& dir) {
    // Half a second of a 440 Hz tone.
    const int rate = 48000, count = rate / 2;
    std::string wav(44 + count * 2, '\0');
    auto put = [&](size_t offset, uint32_t value, int bytes) { std::memcpy(&wav[offset], &value, bytes); };
    std::memcpy(&wav[0], "RIFF", 4);
    put(4, uint32_t(wav.size() - 8), 4);
    std::memcpy(&wav[8], "WAVEfmt ", 8);
    put(16, 16, 4), put(20, 1, 2), put(22, 1, 2), put(24, rate, 4), put(28, rate * 2, 4), put(32, 2, 2), put(34, 16, 2);
    std::memcpy(&wav[36], "data", 4);
    put(40, count * 2, 4);
    for (int i = 0; i < count; ++i) put(44 + i * 2, uint16_t(int16_t(std::sin(i * 440 * 6.2831853 / rate) * 16000)), 2);
    std::string error;
    check(writeFileAtomic(dir / "tone.wav", wav, error), "Write a sound");

    Audio audio([&](const std::string& path) { return (dir / path).string(); });
    Scene scene;
    auto& e = scene.createEntity("Speaker");
    auto& source = e.add<AudioSourceComponent>();
    source.clip = "tone.wav";
    check(audio.render(.05f) == 0, "Silence");
    audio.update(scene);
    check(source.playing() && audio.render(.1f) > .3f, "Play on start");
    source.volume = .25f;
    audio.update(scene);
    audio.render(.05f);
    check(near(audio.render(.1f), .12f, .03f), "Change the volume");
    audio.render(.6f);
    check(!source.playing() && audio.render(.1f) == 0, "End");
    source.loop = true;
    source.play();
    audio.update(scene);
    audio.render(1.2f);
    check(source.playing() && audio.render(.1f) > .05f, "Loop");
    source.stop();
    audio.update(scene);
    check(!source.playing(), "Stop");

    source.volume = 1;
    source.spatial = true;
    source.range = 10;
    auto& camera = scene.createEntity("Camera");
    camera.add<CameraComponent>();
    e.transform().position.z = -2;
    source.play();
    audio.update(scene);
    audio.render(.1f);
    const float close = audio.render(.1f);
    e.transform().position.z = -9;
    audio.update(scene);
    audio.render(.1f);
    const float far = audio.render(.1f);
    check(close > far * 3 && far > 0, "Distance makes spatial sounds quieter");
    audio.stopAll(scene);
    check(audio.render(.05f) == 0, "Stop everything");

    // The first sound can come from onStart, before the first audio update.
    source.playOnStart = false; // keep the looping speaker silent after stopAll
    Audio effects([&](const std::string& path) { return (dir / path).string(); });
    camera.transform().position = {40, 0, 0};
    effects.updateListener(scene);
    effects.playAt("tone.wav", {40, 0, -2}, 1, 1, 10);
    effects.render(.05f);
    check(near(effects.render(.05f), close, .02f), "One-shot uses the camera and the source attenuation curve");
    camera.transform().position.z = 7;
    effects.update(scene);
    effects.render(.05f);
    check(near(effects.render(.05f), far, .02f), "Moving away makes a fixed one-shot quieter");
    effects.stopAll(scene);
    check(effects.render(.05f) == 0, "Stop clears positional one-shots");

    effects.playAt("tone.wav", {40, 0, -14});
    effects.render(.05f);
    check(effects.render(.05f) == 0, "The default range ends at 20 units");
    effects.stopAll(scene);
    scene.is2D = true;
    effects.update(scene);
    effects.playAt("tone.wav", {40, 0, -100}, .5f, 2);
    effects.render(.05f);
    check(near(effects.render(.05f), .25f, .03f), "2D ignores depth and respects one-shot volume");
    effects.render(.2f);
    check(effects.render(.05f) == 0, "Double pitch finishes the one-shot in half the time");
    effects.playAt("tone.wav", {40, 0, 0}, 1, 1, 0);
    check(effects.render(.05f) == 0, "An invalid range does not start a sound");

    // Music goes on in the next scene, and through a pause.
    {
        int started = 0;
        setTraceSink([&](std::string_view kind, std::string_view, const Entity*, const Entity*) { started += kind == "sound"; });
        Audio music([&](const std::string& path) { return (dir / path).string(); });
        const auto speaker = [](Scene& s, const char* clip, bool persistent) -> AudioSourceComponent& {
            auto& c = s.createEntity(clip).add<AudioSourceComponent>();
            c.clip = clip;
            c.volume = persistent ? .25f : 1;
            c.loop = true;
            c.persistent = persistent;
            return c;
        };
        Scene garden, next, silent;
        auto& tune = speaker(garden, "tone.wav", true);
        speaker(garden, "tone.wav", false); // the same file, but part of the scene
        music.update(garden);
        music.play("tone.wav");
        music.render(.05f);
        check(started == 3 && music.render(.1f) > .9f, "Music, wind and an effect");
        const auto* voice = tune.voice.get();
        auto& goesOn = speaker(next, "./tone.wav", true);
        goesOn.playOnStart = false;
        music.changeScene(garden, next);
        music.update(next);
        music.render(.05f);
        check(started == 3 && goesOn.voice.get() == voice && goesOn.playing() && !tune.voice, "The same music goes on once");
        check(near(music.render(.1f), .12f, .03f), "and everything else is silent");

        auto& wind = speaker(next, "tone.wav", false);
        music.update(next);
        music.play("tone.wav");
        music.hold(next, true);
        music.update(next);
        music.render(.05f);
        check(wind.playing() && near(music.render(.1f), .12f, .03f), "Only music plays in a pause");
        music.play("tone.wav", .5f);
        music.render(.05f);
        check(music.render(.1f) > .3f, "with the sounds of the menu");
        music.render(1);
        music.hold(next, false);
        music.render(.05f);
        check(music.render(.1f) > .9f && started == 6, "Then the others go on where they were");

        next.findByName("tone.wav")->setActive(false);
        music.render(1);
        music.update(next);
        music.render(.05f);
        check(!wind.playing() && near(music.render(.1f), .12f, .03f), "What is switched off is silent");
        next.findByName("tone.wav")->setActive(true);
        music.update(next);
        music.render(.05f);
        check(wind.playing() && started == 7 && music.render(.1f) > .5f, "and starts again");
        speaker(silent, "other.wav", true).playOnStart = false;
        music.changeScene(next, silent);
        music.update(silent);
        check(music.render(.1f) == 0, "Another scene without this music ends it");
        setTraceSink({});
    }

    audio.play("tone.wav", .5f);
    check(near(audio.render(.1f), .25f, .03f), "Play a sound once");
    audio.play("missing.wav");
    source.clip = "missing.wav";
    source.play();
    audio.update(scene);
    check(!source.playing(), "Missing files are silent");
    check(writeFileAtomic(dir / "broken.wav", "RIFF this is not a sound", error), "Write a broken sound");
    audio.stopAll(scene); // the last tone is still fading
    audio.play("broken.wav");
    source.clip = "broken.wav";
    source.play();
    audio.update(scene);
    check(!source.playing() && audio.render(.05f) == 0, "Broken files are silent");
    audio.play("tone.wav");
    check(audio.render(.1f) > .3f, "and do not affect other sounds");
}
} // namespace

int main() {
    ::setenv("VKE_HEADLESS", "1", 1);
    char pattern[] = "/tmp/vke-gameplay-XXXXXX";
    const std::filesystem::path dir = ::mkdtemp(pattern);
    for (const bool flat : {true, false}) {
        layers(flat);
        resting(flat);
        fast(flat);
        tiles(flat);
        motion(flat);
    }
    restingProps();
    tumbling();
    structure();
    portals();
    raycasts();
    interpolation();
    repeatable();
    inputs();
    sounds(dir);
    std::filesystem::remove_all(dir);
    return failures ? 1 : 0;
}
