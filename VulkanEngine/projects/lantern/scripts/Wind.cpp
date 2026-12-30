#include "Shared.hpp"

#include <glm/geometric.hpp>
#include <vector>

// A rectangle in which the moth is pushed. Streaks and leaves drift through it and show where and how strongly.
class Wind : public vke::Script {
public:
    glm::vec3 size{8, 2, 0};
    glm::vec3 push{3, 0, 0};    // units per second, added to the flight of the moth

    void onStart() override {
        length_ = std::max(0.1f, glm::length(push));
        along_ = push / length_;
        across_ = {-along_.y, along_.x, 0};
        reach_ = std::abs(along_.x) > 0.5f ? size.x : size.y;
        width_ = std::abs(along_.x) > 0.5f ? size.y : size.x;
        const int count = std::max(4, static_cast<int>(size.x * size.y * 0.42f));
        for (int i = 0; i < count; ++i) {
            const bool leaf = i % 4 == 3;
            Mote m;
            m.leaf = leaf;
            m.at = vke::random();
            m.side = (vke::random() - 0.5f) * 0.86f;
            m.pace = (leaf ? 0.8f : 1.5f) + 0.6f * vke::random();
            m.turn = vke::random() * 360;
            if (auto* e = spawn(leaf ? "prefabs/Leaf.prefab" : "prefabs/Streak.prefab", transform().position)) m.id = e->id();
            motes_.push_back(m);
        }
    }

    void onFixedUpdate(float) override {
        auto* moth = scene().findByName("Moth");
        if (!moth) return;
        const glm::vec3 d = moth->worldPosition() - transform().position;
        if (std::abs(d.x) > size.x / 2 || std::abs(d.y) > size.y / 2) return;
        session().set("wind", session().get("wind", glm::vec3(0)) + push);
    }

    void onUpdate(float dt) override {
        time_ += dt;
        for (Mote& m : motes_) {
            m.at += m.pace * length_ * dt / reach_;
            if (m.at > 1) m.at -= 1, m.side = (vke::random() - 0.5f) * 0.86f;
            auto* e = scene().find(m.id);
            if (!e) continue;
            const float sway = std::sin(time_ * 2 + m.turn) * 0.12f;
            glm::vec3 p = transform().position + along_ * ((m.at - 0.5f) * reach_) + across_ * (m.side * width_ + sway);
            p.z = 0;
            e->transform().position = p;
            e->transform().rotation.z = m.leaf ? m.turn + time_ * 200 * m.pace : glm::degrees(std::atan2(along_.y, along_.x));
            if (auto* s = e->get<vke::SpriteComponent>()) {
                const float edge = std::min(1.f, std::min(m.at, 1 - m.at) * reach_ / 1.6f);
                s->color.a = edge * (m.leaf ? 0.8f : 0.5f);
            }
        }
    }

private:
    struct Mote { uint32_t id = 0; float at = 0, side = 0, pace = 1, turn = 0; bool leaf = false; };
    std::vector<Mote> motes_;
    glm::vec3 along_{1, 0, 0}, across_{0, 1, 0};
    float length_ = 1, reach_ = 1, width_ = 1, time_ = 0;

    VKE_SCRIPT(Wind, VKE_PROPERTY(size), VKE_PROPERTY(push))
};
