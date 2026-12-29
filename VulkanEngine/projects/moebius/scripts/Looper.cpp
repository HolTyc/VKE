#include "Game.hpp"

#include <algorithm>
#include <cmath>

using game::state;

// Left button: mint portal, right button: pink portal. Portals only stick to
// box colliders with the PortalSurface script. They slide along the wall until
// they fit, and fizzle when there is no room.
class Looper : public vke::Script {
public:
    vke::EntityRef player, mint, pink, mintShot, pinkShot, strip, handStrip;
    float shotSpeed = 70;

    void onStart() override {
        rest = transform().position;
        for (int i = 0; i < 2; ++i) {
            if (auto* p = portal(i)) p->get<vke::PortalComponent>()->open = 0;
            if (auto* shot = shotEntity(i)) shot->transform().scale = glm::vec3(0);
        }
    }

    void onFixedUpdate(float dt) override {
        if (state.hasGun && !state.dancing) {
            if (input().pressed("fire_mint")) fire(0);
            if (input().pressed("fire_pink")) fire(1);
        }
        for (int i = 0; i < 2; ++i) fly(i, dt);
    }

    void onUpdate(float dt) override {
        state.sinceShot += dt;
        // Recoil is a spring: a kick back and up that swings out.
        const int parts = std::max(1, int(std::ceil(dt / 0.008f)));
        for (int i = 0; i < parts; ++i) {
            const float h = dt / float(parts);
            speed += (-420 * recoil - 22 * speed) * h;
            recoil += speed * h;
        }
        state.energy *= std::exp(-3.2f * dt);
        state.phase += dt * (1.1f + 16 * state.energy);
        if (state.phase > 200 * glm::pi<float>()) state.phase -= 200 * glm::pi<float>();
        sway += (glm::vec2(state.look.y, state.look.x) - sway) * game::toward(dt, 14);
        const glm::vec2 lag = glm::clamp(glm::vec2(state.look.y, state.look.x) - sway, -12.0f, 12.0f);
        walk += dt * (state.grounded ? state.speed : 0) * 2.6f;
        const float bob = std::min(state.speed / 5, 1.0f);
        transform().position = rest + glm::vec3(0.006f * bob * std::sin(walk) - lag.x * 0.0012f,
                                                0.005f * bob * std::sin(walk * 2) + recoil * 0.10f, recoil);
        transform().rotation = {recoil * 190 + lag.y * 0.5f, 3 + lag.x * 0.5f, -recoil * 60};

        // The strip gets its shape from these numbers, see moebius.vert.
        for (vke::EntityRef ref : {strip, handStrip})
            if (auto* e = ref.get(scene()))
                if (auto* mesh = e->get<vke::MeshRendererComponent>()) {
                    mesh->material.shininess = state.phase;
                    mesh->material.specular = state.energy;
                    mesh->material.albedo = glm::vec4(state.color, 1);
                }
        for (int i = 0; i < 2; ++i) {
            auto* p = portal(i);
            auto* component = p ? p->get<vke::PortalComponent>() : nullptr;
            if (!component) continue;
            if (component->open > 0) component->open = std::min(component->open + dt * 5, 1.0f);
            for (auto* glow : p->children())
                if (auto* light = glow->get<vke::LightComponent>()) light->intensity = component->open * 0.9f;
            if (!state.hasGun || state.dancing) continue;
            const glm::vec4 color(component->color, component->open > 0 ? 1.0f : 0.45f);
            drawText(i == 0 ? "<" : ">", {i == 0 ? 0.4915f : 0.5085f, 0.5f}, 26, color);
        }
    }

    VKE_SCRIPT(Looper, VKE_PROPERTY(player), VKE_PROPERTY(mint), VKE_PROPERTY(pink), VKE_PROPERTY(mintShot),
               VKE_PROPERTY(pinkShot), VKE_PROPERTY(shotSpeed), VKE_PROPERTY(strip), VKE_PROPERTY(handStrip))

private:
    struct Shot {
        bool flying = false;
        glm::vec3 position{}, direction{}, up{};
        vke::RayHit hit;
        uint64_t wall = 0;
    };

    vke::Entity* portal(int i) const { return (i == 0 ? mint : pink).get(scene()); }
    vke::Entity* shotEntity(int i) const { return (i == 0 ? mintShot : pinkShot).get(scene()); }

    void fire(int i) {
        const auto* own = player.get(scene());
        if (!own) return;
        audio().play(i == 0 ? "assets/sound/mint.wav" : "assets/sound/pink.wav", 0.5f);
        speed += 2.6f;
        state.energy = 1;
        state.sinceShot = 0;
        state.color = i == 0 ? game::mint : game::pink;
        Shot& shot = shots[i];
        shot.direction = state.aim;
        shot.up = game::rotation(state.look)[1];
        shot.position = own->worldPosition();
        // Loose things do not stop a portal.
        float gone = 0;
        do {
            shot.hit = vke::Physics::raycast(scene(), shot.position + shot.direction * gone, shot.direction, 200 - gone, own);
            if (!shot.hit) break;
            gone += shot.hit.distance + 0.01f;
        } while (loose(*shot.hit.entity) && gone < 200);
        shot.wall = shot.hit && !loose(*shot.hit.entity) ? shot.hit.entity->uuid() : 0;
        shot.flying = true;
    }

    static bool loose(const vke::Entity& e) {
        const auto* body = e.get<vke::RigidBodyComponent>();
        return body && !body->kinematic;
    }

    void fly(int i, float dt) {
        Shot& shot = shots[i];
        auto* ball = shotEntity(i);
        if (!shot.flying) return;
        shot.position += shot.direction * shotSpeed * dt;
        const bool arrived = !shot.wall || glm::dot(shot.hit.point - shot.position, shot.direction) <= 0;
        if (ball) {
            ball->transform().position = shot.position;
            ball->transform().scale = glm::vec3(arrived ? 0.0f : 0.14f);
        }
        if (!arrived) return;
        shot.flying = false;
        if (shot.wall && place(i, shot)) audio().play("assets/sound/open.wav", 0.6f);
        else audio().play("assets/sound/fizzle.wav", 0.5f);
    }

    bool place(int i, const Shot& shot) {
        vke::Entity* wall = scene().findByUuid(shot.wall);
        vke::Entity* self = portal(i);
        const auto* box = wall ? wall->get<vke::ColliderComponent>() : nullptr;
        const auto* labels = wall ? wall->get<vke::ScriptComponent>() : nullptr;
        if (!self || !box || !labels || box->shape != vke::ColliderComponent::Shape::Box) return false;
        if (std::none_of(labels->slots.begin(), labels->slots.end(), [](auto& s) { return s.type == "PortalSurface"; }))
            return false;

        const glm::vec2 half = self->get<vke::PortalComponent>()->size * 0.5f;
        const glm::vec3 n = shot.hit.normal;
        // Upright on walls. On floors and ceilings, away from the player.
        glm::vec3 up = std::abs(n.y) < 0.7f ? glm::vec3(0, 1, 0) : std::abs(shot.direction.y) < 0.99f ? shot.direction : shot.up;
        up = glm::normalize(up - n * glm::dot(up, n));
        const glm::vec3 right = glm::cross(up, n);
        glm::vec3 p = shot.hit.point;

        const glm::mat4 world = wall->worldMatrix();
        const glm::vec3 center = world * glm::vec4(box->offset, 1);
        // Keeps the whole portal on this face of the box.
        auto clamp = [&] {
            for (int a = 0; a < 3; ++a) {
                const glm::vec3 edge = glm::vec3(world[a]) * box->size[a] * 0.5f;
                const float length = glm::length(edge);
                const glm::vec3 axis = edge / length;
                if (std::abs(glm::dot(axis, n)) > 0.9f) continue;
                const float needs = std::abs(glm::dot(axis, right)) * half.x + std::abs(glm::dot(axis, up)) * half.y;
                if (needs > length + 0.001f) return false;
                const float at = glm::dot(p - center, axis), room = std::max(length - needs, 0.0f);
                p += axis * (glm::clamp(at, -room, room) - at);
            }
            return true;
        };
        // Pushes it away from walls and boxes that stand in front of the face.
        auto avoid = [&](bool move) {
            for (const auto& [way, size] : {std::pair{right, half.x}, {-right, half.x}, {up, half.y}, {-up, half.y}}) {
                const auto hit = vke::Physics::raycast(scene(), p + n * 0.06f, way, size, player.get(scene()));
                if (!hit || loose(*hit.entity) || hit.distance > size - 0.002f) continue;
                if (!move) return false;
                p -= way * (size - hit.distance);
            }
            return true;
        };
        // And off the other portal.
        auto separate = [&](bool move) {
            const auto* other = portal(1 - i);
            if (!other || other->get<vke::PortalComponent>()->open <= 0) return true;
            const glm::mat4 pose = other->worldPose();
            const glm::vec3 d = p - glm::vec3(pose[3]);
            if (glm::dot(glm::vec3(pose[2]), n) < 0.99f || std::abs(glm::dot(d, n)) > 0.1f) return true;
            const glm::vec3 x(pose[0]), y(pose[1]);
            const float needX = half.x + std::abs(glm::dot(right, x)) * half.x + std::abs(glm::dot(up, x)) * half.y;
            const float needY = half.y + std::abs(glm::dot(right, y)) * half.x + std::abs(glm::dot(up, y)) * half.y;
            const float overX = needX - std::abs(glm::dot(d, x)), overY = needY - std::abs(glm::dot(d, y));
            if (overX <= 0.002f || overY <= 0.002f) return true;
            if (!move) return false;
            const bool sideways = overX < overY;
            const float side = glm::dot(d, sideways ? x : y) < 0 ? -1.0f : 1.0f;
            p += (sideways ? x * overX : y * overY) * side;
            return true;
        };
        if (!clamp()) return false;
        for (int pass = 0; pass < 4; ++pass) {
            avoid(true);
            separate(true);
            clamp();
        }
        // Rest on the floor when it is close, so that nobody has to climb in.
        if (std::abs(n.y) < 0.7f)
            if (const auto floor = vke::Physics::raycast(scene(), p + n * 0.06f, -up, half.y + 0.6f, player.get(scene()));
                floor && !loose(*floor.entity) && floor.distance > half.y) {
                const glm::vec3 before = p;
                p -= up * (floor.distance - half.y);
                clamp();
                if (!separate(false)) p = before;
            }
        if (!avoid(false) || !separate(false)) return false;

        const glm::mat3 pose(right, up, n);
        self->transform().position = p + n * 0.01f;
        self->transform().rotation = vke::Transform::eulerFrom(pose, {});
        self->get<vke::PortalComponent>()->open = 0.05f; // onUpdate opens it fully
        return true;
    }

    Shot shots[2];
    glm::vec3 rest{};
    float recoil = 0, speed = 0, walk = 0;
    glm::vec2 sway{};
};
