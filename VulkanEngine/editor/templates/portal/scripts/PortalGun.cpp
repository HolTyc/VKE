#include <vke/Script.hpp>

#include <algorithm>
#include <cmath>

// Left button: blue portal, right button: orange portal. Portals only stick to
// box colliders with the PortalSurface script. They slide along the wall until
// they fit, and fizzle when there is no room.
class PortalGun : public vke::Script {
public:
    vke::EntityRef player, blue, orange, blueShot, orangeShot;
    float shotSpeed = 70;

    void onStart() override {
        rest = transform().position;
        for (int i = 0; i < 2; ++i) {
            if (auto* p = portal(i)) p->get<vke::PortalComponent>()->open = 0;
            if (auto* shot = shotEntity(i)) shot->transform().scale = glm::vec3(0);
        }
    }

    void onFixedUpdate(float dt) override {
        if (input().pressed("fire_blue")) fire(0);
        if (input().pressed("fire_orange")) fire(1);
        for (int i = 0; i < 2; ++i) fly(i, dt);
    }

    void onUpdate(float dt) override {
        recoil *= std::exp(-10 * dt);
        transform().position = rest + glm::vec3(0, 0, recoil);
        for (int i = 0; i < 2; ++i) {
            auto* p = portal(i);
            auto* component = p ? p->get<vke::PortalComponent>() : nullptr;
            if (!component) continue;
            if (component->open > 0) component->open = std::min(component->open + dt * 5, 1.0f);
            for (auto* glow : p->children())
                if (auto* light = glow->get<vke::LightComponent>()) light->intensity = component->open * 0.9f;
            // A crosshair of two halves that fill in as portals open.
            const glm::vec4 color(component->color, component->open > 0 ? 1.0f : 0.4f);
            drawText(i == 0 ? "(" : ")", {i == 0 ? 0.4925f : 0.5075f, 0.5f}, 40, color);
        }
    }

    VKE_SCRIPT(PortalGun, VKE_PROPERTY(player), VKE_PROPERTY(blue), VKE_PROPERTY(orange), VKE_PROPERTY(blueShot),
               VKE_PROPERTY(orangeShot), VKE_PROPERTY(shotSpeed))

private:
    struct Shot {
        bool flying = false;
        glm::vec3 position{}, direction{}, up{};
        vke::RayHit hit;
        uint64_t wall = 0;
    };

    vke::Entity* portal(int i) const { return (i == 0 ? blue : orange).get(scene()); }
    vke::Entity* shotEntity(int i) const { return (i == 0 ? blueShot : orangeShot).get(scene()); }

    void fire(int i) {
        const auto* eye = entity().parent();
        if (!eye) return;
        audio().play(i == 0 ? "assets/blue.wav" : "assets/orange.wav", 0.5f);
        recoil = 0.09f;
        Shot& shot = shots[i];
        shot.direction = -glm::normalize(glm::vec3(eye->worldPose()[2]));
        shot.up = glm::vec3(eye->worldPose()[1]);
        shot.position = eye->worldPosition();
        // Loose things do not stop a portal.
        const auto* own = player.get(scene());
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
        if (shot.wall && place(i, shot)) audio().play("assets/open.wav", 0.6f);
        else audio().play("assets/fizzle.wav", 0.5f);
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
    float recoil = 0;
};
