#include <vke/Script.hpp>

#include <set>

// Moves a kinematic body while something heavy stands on this trigger.
class Button : public vke::Script {
public:
    vke::EntityRef door, plate;
    glm::vec3 travel{0, 3, 0};
    float seconds = 0.8f;

    void onStart() override {
        if (auto* e = door.get(scene())) closed = e->transform().position;
        if (auto* e = plate.get(scene())) raised = e->transform().position;
    }
    void onTriggerEnter(vke::Entity& other) override { press(other, true); }
    void onTriggerExit(vke::Entity& other) override { press(other, false); }

    void onFixedUpdate(float dt) override {
        std::erase_if(load, [this](uint64_t id) { return !scene().findByUuid(id); });
        const bool down = !load.empty();
        if (auto* e = plate.get(scene())) e->transform().position = raised - glm::vec3(0, down ? 0.06f : 0.0f, 0);
        auto* e = door.get(scene());
        auto* body = e ? e->get<vke::RigidBodyComponent>() : nullptr;
        if (!body) return;
        const glm::vec3 way = closed + (down ? travel : glm::vec3(0)) - e->transform().position;
        const float most = glm::length(travel) / seconds * dt, length = glm::length(way);
        body->velocity = (length > most ? way / length * most : way) / dt;
    }

    VKE_SCRIPT(Button, VKE_PROPERTY(door), VKE_PROPERTY(plate), VKE_PROPERTY(travel), VKE_PROPERTY(seconds))

private:
    void press(vke::Entity& other, bool on) {
        const bool before = !load.empty();
        if (on) load.insert(other.uuid());
        else load.erase(other.uuid());
        if (before != !load.empty())
            audio().playAt("assets/button.wav", entity().worldPosition(), 0.6f, load.empty() ? 0.8f : 1.0f);
    }

    std::set<uint64_t> load;
    glm::vec3 closed{}, raised{};
};
