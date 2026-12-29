#include <vke/Renderer3D.hpp>
#include <vke/Script.hpp>

#include <cmath>
#include <utility>

// First-person movement that works with portals. The entity's position is the
// player's eye: the body hangs below it, so the view goes through a portal at
// the very moment the entity does. The camera is a child that does the looking.
class Player : public vke::Script {
public:
    float speed = 5.5f;
    float jump = 5.5f;
    float lookSensitivity = 0.1f; // degrees per pixel
    vke::EntityRef camera, avatar;

    void onStart() override {
        setCursorCaptured(true);
        mouse = mousePosition();
        checkpoint = transform().position;
        renderer().ambientLight = {0.16f, 0.17f, 0.19f};
    }
    void onDestroy() override { setCursorCaptured(false); }

    void onUpdate(float dt) override {
        auto* eye = camera.get(scene());
        if (!eye) return;
        glm::vec3& look = eye->transform().rotation;
        const glm::vec2 now = mousePosition();
        look.y -= (now.x - mouse.x) * lookSensitivity + input().axis("look_x") * 160 * dt;
        look.x -= (now.y - mouse.y) * lookSensitivity - input().axis("look_y") * 110 * dt;
        mouse = now;
        look.x = glm::clamp(look.x, -89.0f, 89.0f);
        look.z *= std::exp(-7 * dt); // stand up straight again after a tilted portal
        // The body only shows up in portals.
        if (auto* body = avatar.get(scene())) body->transform().rotation.y = look.y;
    }

    void onFixedUpdate(float dt) override {
        auto* body = this->body();
        auto* eye = camera.get(scene());
        if (!body || !eye) return;
        const float yaw = glm::radians(eye->transform().rotation.y);
        glm::vec3 wish = glm::vec3(-std::sin(yaw), 0, -std::cos(yaw)) * input().axis("move_y") +
                         glm::vec3(std::cos(yaw), 0, -std::sin(yaw)) * input().axis("move_x");
        if (glm::length(wish) > 1) wish = glm::normalize(wish);

        glm::vec3 flat(body->velocity.x, 0, body->velocity.z);
        if (body->grounded) {
            const glm::vec3 change = wish * speed - flat;
            const float most = 55 * dt, length = glm::length(change);
            flat += length > most ? change / length * most : change;
        } else if (glm::length(wish) > 0) {
            // In the air you can steer, but never lose the speed a portal gave you.
            const float along = glm::dot(flat, glm::normalize(wish));
            flat += wish * glm::clamp(speed - along, 0.0f, 14 * dt);
        }
        body->velocity.x = flat.x;
        body->velocity.z = flat.z;

        jumpTime = body->grounded ? 0.1f : jumpTime - dt;
        if (input().pressed("jump") && jumpTime > 0) {
            body->velocity.y = jump;
            jumpTime = 0;
        }
        if (const float fast = glm::length(body->velocity); fast > 45) body->velocity *= 45 / fast;
        if (input().pressed("restart") || std::exchange(lost, false) || transform().position.y < -40) respawn();
        if (input().pressed("use")) use();
        hold(dt);
    }

    void onTeleport(vke::Entity& entry, vke::Entity& exit) override {
        audio().play("assets/enter.wav", 0.5f);
        auto* eye = camera.get(scene());
        if (!eye) return;
        // Turn the view with the portals, as pitch, yaw and a roll that fades.
        const glm::mat3 view = glm::mat3(vke::portalPassage(entry, exit)) * glm::mat3(eye->transform().rotationMatrix());
        const glm::vec3 forward = -view[2];
        const float yaw = std::atan2(-forward.x, -forward.z), pitch = std::asin(glm::clamp(forward.y, -1.0f, 1.0f));
        const glm::vec3 right(std::cos(yaw), 0, -std::sin(yaw)), up = glm::cross(right, forward);
        eye->transform().rotation =
            glm::degrees(glm::vec3(pitch, yaw, std::atan2(glm::dot(view[0], up), glm::dot(view[0], right))));
        // Enough of a push to climb out of a portal in the floor.
        if (auto* body = this->body(); body && exit.transform().forward().y < -0.7f)
            body->velocity.y = std::max(body->velocity.y, 7.5f);
    }

    void onTriggerEnter(vke::Entity& other) override {
        if (other.name == "Goo") lost = true; // bodies can only be moved from onFixedUpdate
        if (other.name == "Checkpoint") checkpoint = other.worldPosition();
    }

    VKE_SCRIPT(Player, VKE_PROPERTY(speed), VKE_PROPERTY(jump), VKE_PROPERTY(lookSensitivity), VKE_PROPERTY(camera),
               VKE_PROPERTY(avatar))

private:
    void respawn() {
        drop();
        transform().position = checkpoint;
        if (auto* body = this->body()) body->velocity = {};
    }

    // ---- carrying things ------------------------------------------------------
    glm::vec3 forward() const {
        const auto* eye = camera.get(scene());
        return eye ? eye->transform().forward() : glm::vec3(0, 0, -1);
    }

    void use() {
        if (held) return drop();
        // Reach for what is in front, also through portals.
        glm::vec3 from = transform().position, direction = forward();
        float reach = 3.2f;
        for (int i = 0; i < 3 && reach > 0; ++i) {
            const auto hit = vke::Physics::raycast(scene(), from, direction, reach, &entity());
            vke::Entity* portal = vke::portalBetween(scene(), from, from + direction * reach);
            const float edge = portal ? glm::dot(portal->worldPosition() - from, portal->transform().forward()) /
                                            glm::dot(direction, portal->transform().forward()) : reach;
            if (hit && (!portal || hit.distance < edge - 0.05f)) {
                if (hit.entity->name != "Cube") return;
                held = *hit.entity;
                if (auto* cube = hit.entity->get<vke::RigidBodyComponent>()) cube->gravityScale = 0;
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
        if (auto* cube = held.get(scene()))
            if (auto* body = cube->get<vke::RigidBodyComponent>()) {
                body->gravityScale = 1;
                if (const float fast = glm::length(body->velocity); fast > 6) body->velocity *= 6 / fast;
            }
        held = {};
    }

    void hold(float dt) {
        auto* cube = held.get(scene());
        auto* body = cube ? cube->get<vke::RigidBodyComponent>() : nullptr;
        if (!body) return;
        glm::vec3 direction = forward();
        direction.y = std::max(direction.y, -0.45f); // not under your own feet
        const glm::vec3 eye = transform().position;
        glm::vec3 target = eye + glm::normalize(direction) * 1.8f - glm::vec3(0, 0.25f, 0);
        // Held through a portal, the cube is on whichever side it has reached.
        if (auto* portal = vke::portalBetween(scene(), eye, target)) {
            const glm::vec3 beyond =
                vke::portalPassage(*portal, *vke::portalExit(scene(), *portal)) * glm::vec4(target, 1);
            if (glm::length(cube->worldPosition() - beyond) < glm::length(cube->worldPosition() - target)) target = beyond;
        }
        const glm::vec3 way = target - cube->worldPosition();
        if (glm::length(way) > 3.2f) return drop();
        body->velocity = way / dt * 0.25f;
        if (const float fast = glm::length(body->velocity); fast > 14) body->velocity *= 14 / fast;
    }

    glm::vec2 mouse{};
    glm::vec3 checkpoint{};
    float jumpTime = 0;
    bool lost = false;
    vke::EntityRef held;
};
