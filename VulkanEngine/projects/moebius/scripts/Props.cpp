#include "Game.hpp"

#include <algorithm>
#include <set>
#include <utility>

using namespace game;

namespace {
void glow(vke::Entity* e, const glm::vec3& color, float brightness) {
    if (!e) return;
    forEachMesh(*e, [&](const vke::Entity&, vke::MeshRendererComponent& mesh) {
        if (mesh.material.shader != "glow") return;
        mesh.material.albedo = glm::vec4(color, 1);
        mesh.material.specular = brightness;
    });
}
} // namespace

// A pressure pad that slides two door halves apart while something is on it.
class Pad : public vke::Script {
public:
    vke::EntityRef leftDoor, rightDoor, plate;
    float slide = 0.96f, seconds = 0.7f;

    void onStart() override {
        const vke::EntityRef doors[] = {leftDoor, rightDoor};
        for (int i = 0; i < 2; ++i)
            if (auto* e = doors[i].get(scene())) closed[i] = e->transform().position;
        if (auto* e = plate.get(scene())) raised = e->transform().position;
        show();
    }
    void onTriggerEnter(vke::Entity& other) override { press(other, true); }
    void onTriggerExit(vke::Entity& other) override { press(other, false); }

    void onFixedUpdate(float dt) override {
        if (std::erase_if(load, [this](uint64_t id) { return !scene().findByUuid(id); })) show();
        const bool down = !load.empty();
        if (auto* e = plate.get(scene())) {
            const float target = raised.y - (down ? 0.05f : 0.0f);
            e->transform().position.y += (target - e->transform().position.y) * toward(dt, 18);
        }
        const vke::EntityRef doors[] = {leftDoor, rightDoor};
        for (int i = 0; i < 2; ++i) {
            auto* e = doors[i].get(scene());
            auto* body = e ? e->get<vke::RigidBodyComponent>() : nullptr;
            if (!body) continue;
            const glm::vec3 way = closed[i] + glm::vec3(down ? (i ? slide : -slide) : 0, 0, 0) - e->transform().position;
            const float most = slide / seconds * dt, length = glm::length(way);
            body->velocity = (length > most ? way / length * most : way) / dt;
        }
    }

    VKE_SCRIPT(Pad, VKE_PROPERTY(leftDoor), VKE_PROPERTY(rightDoor), VKE_PROPERTY(plate), VKE_PROPERTY(slide), VKE_PROPERTY(seconds))

private:
    void press(vke::Entity& other, bool on) {
        const bool before = !load.empty();
        if (on) load.insert(other.uuid());
        else load.erase(other.uuid());
        if (before == !load.empty()) return;
        audio().play(load.empty() ? "assets/sound/pad_up.wav" : "assets/sound/pad_down.wav", 0.6f);
        audio().play("assets/sound/door.wav", 0.4f);
        show();
    }
    void show() {
        const glm::vec3 color = load.empty() ? pink : mint;
        for (vke::EntityRef ref : {leftDoor, rightDoor, plate}) glow(ref.get(scene()), color, load.empty() ? 0.8f : 1.1f);
    }

    std::set<uint64_t> load;
    glm::vec3 closed[2]{}, raised{};
};

// Sleeps until somebody picks it up, and comes back when it falls into slime.
class PowerCell : public vke::Script {
public:
    void onStart() override { start = transform().position; }
    void onUpdate(float dt) override {
        time += dt;
        const auto* body = this->body();
        const bool awake = body && body->gravityScale == 0;
        wake += ((awake ? 1.0f : 0.0f) - wake) * toward(dt, 6);
        glow(&entity(), glm::mix(glm::vec3(.95f, .62f, .16f), mint, wake), 0.45f + 0.65f * wake + 0.12f * std::sin(time * 2));
    }
    void onTriggerEnter(vke::Entity& other) override {
        lost |= other.name == "Slime"; // moving a body inside a callback has no effect
    }
    void onFixedUpdate(float) override {
        if (!std::exchange(lost, false)) return;
        transform().position = start;
        transform().rotation = {};
        if (auto* body = this->body()) body->velocity = {};
    }
    VKE_SCRIPT(PowerCell)

private:
    glm::vec3 start{};
    bool lost = false;
    float time = 0, wake = 0;
};

// Goes back and forth between its place and `travel` away.
class Platform : public vke::Script {
public:
    glm::vec3 travel{0, 0, -6};
    float seconds = 3.2f, wait = 0.9f;

    void onStart() override { start = transform().position; }
    void onFixedUpdate(float dt) override {
        time += dt;
        const float period = 2 * (seconds + wait), t = std::fmod(time, period);
        const float k = t < wait ? 0 : t < wait + seconds ? (t - wait) / seconds : t < 2 * wait + seconds ? 1 : 1 - (t - 2 * wait - seconds) / seconds;
        const glm::vec3 target = start + travel * (k * k * (3 - 2 * k));
        if (auto* body = this->body()) body->velocity = (target - transform().position) / dt;
    }
    VKE_SCRIPT(Platform, VKE_PROPERTY(travel), VKE_PROPERTY(seconds), VKE_PROPERTY(wait))

private:
    glm::vec3 start{};
    float time = 0;
};

// Shows text on screen while the player is inside this trigger.
class Hint : public vke::Script {
public:
    std::string text = "Hello", withGun;
    float size = 22, height = 0.91f;

    void onTriggerEnter(vke::Entity& other) override { inside |= other.name == "Player"; }
    void onTriggerExit(vke::Entity& other) override { inside &= other.name != "Player"; }
    void onUpdate(float) override {
        const std::string& now = state.hasGun && !withGun.empty() ? withGun : text;
        if (!inside || state.dancing) return;
        // drawText centers a block of lines but not each line in it.
        size_t from = 0;
        for (float y = height; from <= now.size(); y += 0.04f) {
            const size_t to = std::min(now.find('|', from), now.size());
            drawText(now.substr(from, to - from), {0.5f, y}, size);
            from = to + 1;
        }
    }
    VKE_SCRIPT(Hint, VKE_PROPERTY(text), VKE_PROPERTY(withGun), VKE_PROPERTY(size), VKE_PROPERTY(height))

private:
    bool inside = false;
};

// The gun on its stand, waiting to be taken.
class GunPickup : public vke::Script {
public:
    vke::EntityRef display, strip;
    void onUpdate(float dt) override {
        time += dt;
        auto* e = display.get(scene());
        if (!e) return;
        if (state.hasGun) {
            e->transform().scale = glm::vec3(0);
            return;
        }
        e->transform().rotation = {18, time * 50, 0};
        e->transform().position.y = 0.06f * std::sin(time * 2);
        if (auto* s = strip.get(scene()))
            if (auto* mesh = s->get<vke::MeshRendererComponent>()) mesh->material.shininess = time * 1.4f, mesh->material.specular = 0.1f;
    }
    void onTriggerEnter(vke::Entity& other) override {
        if (other.name != "Player" || state.hasGun) return;
        state.hasGun = true;
        state.sinceShot = 0;
        audio().play("assets/sound/pickup.wav", 0.6f);
    }
    VKE_SCRIPT(GunPickup, VKE_PROPERTY(display), VKE_PROPERTY(strip))

private:
    float time = 0;
};

// A round shadow on the ground below the parent: the engine casts none.
class BlobShadow : public vke::Script {
public:
    float radius = 0.34f, reach = 5;
    void onUpdate(float) override {
        const auto* owner = entity().parent();
        auto* mesh = entity().get<vke::MeshRendererComponent>();
        if (!owner || !mesh) return;
        const auto hit = vke::Physics::raycast(scene(), owner->worldPosition(), {0, -1, 0}, reach, owner);
        const float k = hit && hit.normal.y > 0.7f ? 1 - hit.distance / reach : 0;
        const float r = radius * (1.6f - 0.6f * k);
        vke::Transform t;
        t.position = hit ? hit.point + glm::vec3(0, 0.012f, 0) : owner->worldPosition();
        t.scale = k > 0 ? glm::vec3(r * 2, 1, r * 2) : glm::vec3(0.001f);
        entity().setWorldMatrix(t.matrix());
        mesh->material.specular = k * 0.75f;
    }
    VKE_SCRIPT(BlobShadow, VKE_PROPERTY(radius), VKE_PROPERTY(reach))
};

// The engine uploads eight lights. Four of them move to the lamps that matter:
// the nearest children of this entity called "Lamp".
class LampPool : public vke::Script {
public:
    float intensity = 1.0f, range = 11;
    vke::EntityRef player;
    void onUpdate(float dt) override {
        const auto* who = player.get(scene());
        if (!who) return;
        std::vector<std::pair<float, glm::vec3>> lamps;
        std::vector<vke::Entity*> lights;
        for (auto* child : entity().children()) {
            if (child->has<vke::LightComponent>()) lights.push_back(child);
            else lamps.push_back({glm::length(child->worldPosition() - who->worldPosition()), child->worldPosition()});
        }
        std::sort(lamps.begin(), lamps.end(), [](auto& a, auto& b) { return a.first < b.first; });
        lamps.resize(std::min(lamps.size(), lights.size()));
        std::vector<bool> taken(lamps.size(), false);
        std::vector<vke::Entity*> free;
        for (auto* light : lights) { // a light that is right already stays
            bool found = false;
            for (size_t i = 0; i < lamps.size() && !found; ++i)
                if (!taken[i] && glm::length(light->transform().position - lamps[i].second) < 0.01f) taken[i] = found = true;
            auto& c = *light->get<vke::LightComponent>();
            c.range = range;
            if (found) c.intensity += (intensity - c.intensity) * toward(dt, 4);
            else free.push_back(light);
        }
        for (size_t i = 0; i < lamps.size(); ++i) {
            if (taken[i] || free.empty()) continue;
            auto& c = *free.back()->get<vke::LightComponent>();
            c.intensity *= 1 - toward(dt, 12);
            if (c.intensity < 0.02f) free.back()->transform().position = lamps[i].second;
            free.pop_back();
        }
    }
    VKE_SCRIPT(LampPool, VKE_PROPERTY(intensity), VKE_PROPERTY(range), VKE_PROPERTY(player))
};

class Slime : public vke::Script {
public:
    void onUpdate(float dt) override {
        time += dt;
        if (auto* mesh = entity().get<vke::MeshRendererComponent>()) mesh->material.shininess = time;
    }
    VKE_SCRIPT(Slime)

private:
    float time = 0;
};

// Music, a mirror ball and changing colors for whoever dances here.
class Stage : public vke::Script {
public:
    vke::EntityRef ball, edge, light;
    void onUpdate(float dt) override {
        time += dt;
        auto* music = entity().get<vke::AudioSourceComponent>();
        if (music && state.dancing != on) state.dancing ? music->play() : music->stop();
        on = state.dancing;
        const float beat = std::fmod(time / 0.46875f, 1.0f), h = time * (on ? 1.4f : 0.25f);
        const glm::vec3 color = glm::vec3(0.55f) + 0.45f * glm::vec3(std::cos(h), std::cos(h + 2.1f), std::cos(h + 4.2f));
        glow(edge.get(scene()), color, on ? 1.25f - 0.6f * beat : 0.7f);
        if (auto* e = ball.get(scene())) e->transform().rotation.y += dt * (on ? 120 : 15);
        if (auto* e = light.get(scene()))
            if (auto* l = e->get<vke::LightComponent>()) l->color = color, l->intensity = on ? 1.8f - beat : 0.4f;
    }
    VKE_SCRIPT(Stage, VKE_PROPERTY(ball), VKE_PROPERTY(edge), VKE_PROPERTY(light))

private:
    float time = 0;
    bool on = false;
};
