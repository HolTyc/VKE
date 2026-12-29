#include <vke/Script.hpp>

#include <utility>

// Returns to where it started when it falls into the goo.
class Cube : public vke::Script {
public:
    void onStart() override { start = transform().position; }

    void onTriggerEnter(vke::Entity& other) override {
        lost |= other.name == "Goo"; // bodies can only be moved from onFixedUpdate
    }

    void onFixedUpdate(float) override {
        if (!std::exchange(lost, false)) return;
        transform().position = start;
        transform().rotation = {};
        if (auto* body = this->body()) body->velocity = {};
    }

    VKE_SCRIPT(Cube)

private:
    glm::vec3 start{};
    bool lost = false;
};
