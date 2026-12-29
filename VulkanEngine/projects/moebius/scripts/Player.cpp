#include "Game.hpp"

#include <vke/Renderer3D.hpp>

#include <utility>

using namespace game;

// Moves the robot, carries power cells and places the camera. The entity's
// position is the robot's eye, so that the view changes sides of a portal at
// the same moment as the body.
class Player : public vke::Script {
public:
    float runSpeed = 4.8f, walkSpeed = 1.7f, jump = 5.4f;
    float lookSensitivity = 0.1f;
    float cameraDistance = 2.3f;
    vke::EntityRef camera, gunView;

    void onStart() override {
        state = {};
        setCursorCaptured(true);
        mouse = mousePosition();
        checkpoint = transform().position;
        renderer().ambientLight = {.20f, .20f, .26f};
        renderer().clearColor = {.03f, .03f, .07f, 1};
    }
    void onDestroy() override { setCursorCaptured(false); }

    void onUpdate(float dt) override {
        const glm::vec2 now = mousePosition();
        state.look.y -= (now.x - mouse.x) * lookSensitivity + input().axis("look_x") * 160 * dt;
        state.look.x -= (now.y - mouse.y) * lookSensitivity - input().axis("look_y") * 110 * dt;
        mouse = now;
        state.look.x = glm::clamp(state.look.x, -89.0f, 89.0f);
        state.look.z *= std::exp(-7 * dt);
        if (input().pressed("view")) state.thirdPerson = !state.thirdPerson;
        placeCamera(dt);
    }

    void onFixedUpdate(float dt) override {
        auto* body = this->body();
        if (!body) return;
        const float yaw = glm::radians(state.look.y);
        const glm::vec3 ahead(-std::sin(yaw), 0, -std::cos(yaw)), right(std::cos(yaw), 0, -std::sin(yaw));
        const glm::vec2 stick(input().axis("move_x"), input().axis("move_y"));
        glm::vec3 wish = right * stick.x + ahead * stick.y;
        if (glm::length(wish) > 1) wish = glm::normalize(wish);
        const float speed = input().held("walk") ? walkSpeed : runSpeed;

        // Friction is off, so ride platforms by hand.
        const glm::vec3 ground = body->grounded ? groundVelocity() : glm::vec3(0);
        glm::vec3 flat = glm::vec3(body->velocity.x, 0, body->velocity.z) - ground;
        if (body->grounded) {
            const glm::vec3 change = wish * speed - flat;
            const float most = 50 * dt, length = glm::length(change);
            flat += length > most ? change / length * most : change;
        } else if (glm::length(wish) > 0) {
            const float along = glm::dot(flat, glm::normalize(wish));
            flat += wish * glm::clamp(speed - along, 0.0f, 16 * dt);
        }
        body->velocity.x = flat.x + ground.x;
        body->velocity.z = flat.z + ground.z;

        coyote = body->grounded ? 0.1f : coyote - dt;
        wanted = input().pressed("jump") ? 0.12f : wanted - dt;
        if (wanted > 0 && coyote > 0) {
            body->velocity.y = jump + std::max(ground.y, 0.0f);
            coyote = wanted = 0;
            state.jumped = true;
            audio().play("assets/sound/jump.wav", 0.45f);
        }
        if (const float fast = glm::length(body->velocity); fast > 45) body->velocity *= 45 / fast;

        if (body->grounded && !state.grounded) {
            state.landed = -falling;
            if (falling < -3) audio().play("assets/sound/land.wav", std::min(-falling / 25, 0.7f));
        }
        falling = body->velocity.y;
        state.grounded = body->grounded;
        state.speed = glm::length(flat);
        if (state.speed > 0.3f)
            state.moveYaw = glm::degrees(std::atan2(-glm::dot(flat, right), glm::dot(flat, ahead)));
        if (state.grounded && state.speed > 0.5f && (stride += state.speed * dt) > 0.62f) {
            stride = 0;
            left = !left;
            audio().play("assets/sound/step.wav", 0.18f + state.speed * 0.02f, left ? 1.0f : 1.12f);
        }
        // Dance when there is nothing else to do on stage.
        still = state.onStage && glm::length(wish) == 0 && state.grounded ? still + dt : 0;
        state.dancing = still > 0.5f;

        if (input().pressed("restart") || std::exchange(lost, false) || transform().position.y < -40) respawn();
        if (input().pressed("use")) use();
        hold(dt);
    }

    void onTeleport(vke::Entity& entry, vke::Entity& exit) override {
        audio().play("assets/sound/enter.wav", 0.5f);
        const glm::mat3 passage(vke::portalPassage(entry, exit));
        const glm::mat3 view = passage * rotation(state.look);
        const glm::vec3 forward = -view[2];
        const float yaw = std::atan2(-forward.x, -forward.z), pitch = std::asin(glm::clamp(forward.y, -1.0f, 1.0f));
        const glm::vec3 right(std::cos(yaw), 0, -std::sin(yaw)), up = glm::cross(right, forward);
        state.look = glm::degrees(glm::vec3(pitch, yaw, std::atan2(glm::dot(view[0], up), glm::dot(view[0], right))));
        state.dizzy = std::abs(passage[1].y) < 0.9f; // floors and walls swapped
        if (auto* body = this->body(); body && exit.transform().forward().y < -0.7f)
            body->velocity.y = std::max(body->velocity.y, 6.5f);
    }

    void onTriggerEnter(vke::Entity& other) override {
        if (other.name == "Slime") {
            audio().play("assets/sound/splash.wav", 0.6f);
            lost = true; // moving a body inside a callback has no effect
        }
        if (other.name == "Checkpoint") checkpoint = other.worldPosition();
        if (other.name == "Stage") state.onStage = true;
    }
    void onTriggerExit(vke::Entity& other) override {
        if (other.name == "Stage") state.onStage = false;
    }

    VKE_SCRIPT(Player, VKE_PROPERTY(runSpeed), VKE_PROPERTY(walkSpeed), VKE_PROPERTY(jump), VKE_PROPERTY(lookSensitivity),
               VKE_PROPERTY(cameraDistance), VKE_PROPERTY(camera), VKE_PROPERTY(gunView))

private:
    glm::vec3 groundVelocity() const {
        const auto hit = vke::Physics::raycast(scene(), transform().position, {0, -1, 0}, eyeHeight + 0.15f, &entity());
        const auto* body = hit ? hit.entity->get<vke::RigidBodyComponent>() : nullptr;
        return body && body->kinematic ? body->velocity : glm::vec3(0);
    }

    // ---- views ------------------------------------------------------------------
    // First person, over the shoulder, or circling the stage. The two outside
    // views follow the robot through portals: while the line from the eye to
    // the camera crosses one, the camera is still on the other side.
    void placeCamera(float dt) {
        auto* cam = camera.get(scene());
        if (!cam) return;
        outside += ((state.thirdPerson || state.dancing ? 1.0f : 0.0f) - outside) * toward(dt, 9);
        orbit = state.dancing ? orbit + dt * 28 : 0;
        blendOrbit += ((state.dancing ? 1.0f : 0.0f) - blendOrbit) * toward(dt, 3);
        const bool inside = outside < 0.04f;
        const glm::vec3 eye = transform().position;

        glm::vec3 angles = state.look;
        if (blendOrbit > 0.001f) angles = glm::mix(angles, glm::vec3(-12, state.look.y + 180 + orbit, 0), blendOrbit);
        glm::mat4 pose(rotation(angles));
        const float reach = cameraDistance * outside;
        const glm::vec3 offset = glm::mat3(pose) * glm::vec3(0.42f * outside * (1 - blendOrbit), 0.26f * outside, reach);
        glm::vec3 from = eye, way = offset;
        float left = glm::length(offset);
        bool through = false;
        glm::mat4 passage(1);
        for (int i = 0; i < 3 && left > 0.001f; ++i) {
            const glm::vec3 d = glm::normalize(way);
            const auto hit = vke::Physics::raycast(scene(), from, d, left + 0.2f, &entity());
            vke::Entity* portal = vke::portalBetween(scene(), from, from + d * left);
            const glm::vec3 n = portal ? portal->transform().forward() : glm::vec3(0);
            const float edge = portal ? glm::dot(portal->worldPosition() - from, n) / glm::dot(d, n) : left;
            if (hit && hit.distance < edge - 0.02f && !loose(*hit.entity)) left = std::max(hit.distance - 0.2f, 0.0f);
            if (!portal || left < edge) break;
            const glm::mat4 next = vke::portalPassage(*portal, *vke::portalExit(scene(), *portal));
            from = next * glm::vec4(from + d * (edge + 0.002f), 1);
            way = glm::mat3(next) * d;
            left -= edge;
            passage = next * passage;
            through = true;
        }
        const glm::vec3 at = left > 0.001f ? from + glm::normalize(way) * left : from;
        const glm::mat3 facing = glm::mat3(passage) * glm::mat3(pose);
        cam->transform().position = at;
        cam->transform().rotation = vke::Transform::eulerFrom(facing, cam->transform().rotation);

        // The robot and its gun are only drawn when the camera is outside.
        const bool visible = glm::length(offset) > 0.001f && (through || glm::length(at - eye) > 0.55f);
        forEachMesh(entity(), [&](const vke::Entity& e, vke::MeshRendererComponent& mesh) {
            if (e.name != "Shadow") mesh.visibility = visible ? vke::Visibility::Everywhere : vke::Visibility::PortalViews;
        });
        if (auto* view = gunView.get(scene())) view->transform().scale = glm::vec3(inside && state.hasGun ? 1.0f : 0.0f);

        const glm::vec3 forward = rotation(state.look) * glm::vec3(0, 0, -1);
        state.aim = forward;
        if (!inside && !through && !state.dancing)
            if (const auto hit = vke::Physics::raycast(scene(), at + forward * (left + 0.3f), forward, 200, &entity()))
                state.aim = glm::normalize(hit.point - eye);
    }

    // ---- carrying ------------------------------------------------------------------
    void respawn() {
        drop();
        transform().position = checkpoint;
        if (auto* body = this->body()) body->velocity = {};
        state.dizzy = true;
    }

    void use() {
        if (held) return drop();
        glm::vec3 from = transform().position, direction = state.aim;
        float reach = 2.6f;
        for (int i = 0; i < 3 && reach > 0; ++i) {
            const auto hit = vke::Physics::raycast(scene(), from, direction, reach, &entity());
            vke::Entity* portal = vke::portalBetween(scene(), from, from + direction * reach);
            const glm::vec3 n = portal ? portal->transform().forward() : glm::vec3(0);
            const float edge = portal ? glm::dot(portal->worldPosition() - from, n) / glm::dot(direction, n) : reach;
            if (hit && (!portal || hit.distance < edge - 0.05f)) {
                if (hit.entity->name != "Power Cell") return;
                held = *hit.entity;
                state.carrying = true;
                audio().play("assets/sound/grab.wav", 0.5f);
                if (auto* cell = hit.entity->get<vke::RigidBodyComponent>()) cell->gravityScale = 0;
                return;
            }
            if (!portal) return;
            const glm::mat4 passage = vke::portalPassage(*portal, *vke::portalExit(scene(), *portal));
            from = passage * glm::vec4(from + direction * (edge + 0.002f), 1);
            direction = glm::mat3(passage) * direction;
            reach -= edge;
        }
    }

    void drop() {
        if (auto* cell = held.get(scene()))
            if (auto* body = cell->get<vke::RigidBodyComponent>()) {
                body->gravityScale = 1;
                if (const float fast = glm::length(body->velocity); fast > 6) body->velocity *= 6 / fast;
            }
        held = {};
        state.carrying = false;
    }

    void hold(float dt) {
        auto* cell = held.get(scene());
        auto* body = cell ? cell->get<vke::RigidBodyComponent>() : nullptr;
        if (!body) return;
        glm::vec3 direction = rotation(state.look) * glm::vec3(0, 0, -1);
        direction.y = glm::clamp(direction.y, -0.30f, 0.8f);
        const glm::vec3 eye = transform().position;
        glm::vec3 target = eye + glm::normalize(direction) * 1.15f - glm::vec3(0, 0.22f, 0);
        if (auto* portal = vke::portalBetween(scene(), eye, target)) {
            const glm::vec3 beyond = vke::portalPassage(*portal, *vke::portalExit(scene(), *portal)) * glm::vec4(target, 1);
            if (glm::length(cell->worldPosition() - beyond) < glm::length(cell->worldPosition() - target)) target = beyond;
        }
        const glm::vec3 way = target - cell->worldPosition();
        if (glm::length(way) > 2.8f) return drop();
        body->velocity = way / dt * 0.25f;
        if (const float fast = glm::length(body->velocity); fast > 14) body->velocity *= 14 / fast;
        // Bodies do not turn by themselves: show its face to whoever carries it.
        auto& turn = cell->transform().rotation;
        turn = {0, turn.y + wrap(state.look.y + 180 - turn.y) * toward(dt, 10), 0};
    }

    glm::vec2 mouse{};
    glm::vec3 checkpoint{};
    float coyote = 0, wanted = 0, falling = 0, stride = 0, still = 0;
    float outside = 0, orbit = 0, blendOrbit = 0;
    bool left = false, lost = false;
    vke::EntityRef held;
};
