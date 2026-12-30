// Snowballs, walls, and what is left of them.
#include "Game.hpp"
#include <cstdio>

using namespace game;

// The thrower's computer moves it and decides what it hits.
class Snowball : public vke::Script {
public:
    glm::vec3 from{0};
    float range = 0;
    int slot = 0;

    void onStart() override {
        if (mine() && !newBalls.empty()) {
            const NewBall n = newBalls.front();
            newBalls.pop_front();
            from = {n.from.x, n.from.y, 0};
            range = n.range, slot = n.slot;
            if (auto* b = body()) b->velocity = {n.dir.x * n.speed, n.dir.y * n.speed, 0};
        }
        for (auto* c : entity().children()) {
            if (c->name == "Ball") ball_ = c->id();
            if (c->name == "Shadow") shadow_ = c->id();
        }
        onUpdate(0);
    }
    void onFixedUpdate(float) override {
        if (mine() && !done_ && gone() >= range) finish();
    }
    void onTriggerEnter(vke::Entity& other) override {
        if (!mine() || done_) return;
        if (other.name == "Hero") {
            const auto h = heroes.find(other.id());
            if (h == heroes.end() || h->second.mine) return;
            if (const auto* b = body(); b && !h->second.frozen) {
                const glm::vec3 d = glm::normalize(b->velocity);
                char text[64];
                std::snprintf(text, sizeof text, "hit %.3f %.3f", d.x, d.y);
                request(other, text);
            }
            finish();
        } else if (other.name == "SnowWall") {
            if (gone() < 1.05f) return; // over the wall right in front of the thrower
            request(other, "hit");
            finish();
        } else if (other.name.rfind("Solid", 0) == 0) {
            finish();
        }
    }
    void onUpdate(float dt) override {
        spin_ += dt * 500;
        const glm::vec3 p = transform().position;
        height_ = 0.9f;
        if (range > 0) {
            const float t = std::clamp(gone() / range, 0.f, 1.f);
            height_ = .95f * (1 - t) + (.3f + range * .1f) * 4 * t * (1 - t);
        }
        if (auto* e = scene().find(ball_)) {
            e->transform().position.y = height_ + .1f;
            e->transform().rotation.z = spin_;
            e->get<vke::SpriteComponent>()->layer = layerOf(p.y) + 2;
        }
        if (auto* e = scene().find(shadow_)) e->get<vke::SpriteComponent>()->layer = 510;
        at_ = {p.x, p.y};
    }
    void onDestroy() override { puffs.push_back({at_ + glm::vec2(0, height_ * .8f), layerOf(at_.y) + 4, 1}); }

private:
    unsigned ball_ = 0, shadow_ = 0;
    float spin_ = 0, height_ = .9f;
    bool done_ = false;
    glm::vec2 at_{0};

    float gone() { return glm::length(glm::vec2(transform().position) - glm::vec2(from)); }
    void finish() {
        done_ = true;
        scene().destroyEntity(entity().id());
    }
    VKE_SCRIPT(Snowball, VKE_SYNC(from), VKE_SYNC(range), VKE_SYNC(slot))
};

// Belongs to the host, so that it stays when its builder leaves.
class SnowWall : public vke::Script {
public:
    int hits = 0, builder = -1;
    // The picture at rest. Not read from the child: a copy starts with what the host's child looks like at that moment.
    glm::vec3 full{1}, home{0};

    void onStart() override {
        if (mine() && !newWalls.empty()) builder = newWalls.front(), newWalls.pop_front();
        for (auto* c : entity().children())
            if (c->name == "Look") look_ = c->id();
        walls[entity().id()] = {glm::vec2(transform().position), builder};
        audio().play("assets/sounds/build.wav", .8f, 1);
        onUpdate(0);
    }
    void onRequest(uint8_t, const std::string& what) override {
        if (what == "hit" && ++hits >= kWallHits) scene().destroyEntity(entity().id());
    }
    void onUpdate(float dt) override {
        walls[entity().id()].builder = builder;
        age_ += dt;
        if (hits != shown_) shown_ = hits, shake_ = .25f;
        shake_ = std::max(0.f, shake_ - dt);
        auto* e = scene().find(look_);
        if (!e) return;
        const float t = std::min(1.f, age_ / .18f), grow = t * (1.25f - .25f * t);
        e->transform().scale = {full.x, full.y * grow, 1};
        e->transform().position = {home.x + std::sin(age_ * 60) * shake_ * .2f, home.y * grow, 0};
        e->get<vke::SpriteAnimationComponent>()->play("hit" + std::to_string(std::clamp(hits, 0, kWallHits - 1)));
        e->get<vke::SpriteComponent>()->layer = layerOf(transform().position.y);
    }
    void onDestroy() override {
        walls.erase(entity().id());
        const glm::vec2 p = transform().position;
        const bool tall = std::abs(full.y) > std::abs(full.x);
        for (int k = -1; k <= 1; ++k)
            puffs.push_back({p + (tall ? glm::vec2(0, k * .55f + .3f) : glm::vec2(k * .6f, .3f)), layerOf(p.y) + 4, 1.4f});
        if (match.phase == Fight || match.phase == Waiting) audio().play("assets/sounds/crumble.wav", .9f, 1);
    }

private:
    unsigned look_ = 0;
    int shown_ = 0;
    float age_ = 0, shake_ = 0;
    VKE_SCRIPT(SnowWall, VKE_SYNC(hits), VKE_SYNC(builder), VKE_PROPERTY(full), VKE_PROPERTY(home))
};

class Splat : public vke::Script {
public:
    float life = .42f;
    void onUpdate(float dt) override {
        if ((life -= dt) <= 0) scene().destroyEntity(entity().id());
    }
    VKE_SCRIPT(Splat, VKE_PROPERTY(life))
};

// Falling snow, flickering lamps and splashes. Every computer has its own.
class Weather : public vke::Script {
public:
    void onStart() override { puffs.clear(); }
    void onUpdate(float dt) override {
        time_ += dt;
        int n = 0;
        scene().forEach<vke::SpriteComponent>([&](vke::Entity& e, vke::SpriteComponent& s) {
            if (e.name == "Glow") ++n, s.color.a = .42f + .05f * std::sin(time_ * 2.1f + n * 1.7f) + .03f * std::sin(time_ * 7.3f + n * 4.1f);
        });
        scene().forEach<vke::ParticleEmitterComponent>([&](vke::Entity& e, vke::ParticleEmitterComponent&) {
            if (e.name == "Flakes") e.transform().position = {(vke::random() - .5f) * 28, (vke::random() - .4f) * 17, 0};
        });
        const std::vector<Puff> now = std::move(puffs);
        puffs.clear();
        for (const Puff& p : now) {
            if (auto* e = spawn("prefabs/Splat.prefab", {p.pos.x, p.pos.y, 0})) {
                e->transform().scale = {1.7f * p.size, 1.7f * p.size, 1};
                e->get<vke::SpriteComponent>()->layer = p.layer;
            }
        }
        if (!now.empty()) audio().play("assets/sounds/splat.wav", .55f, .92f + .16f * vke::random());
    }

private:
    float time_ = 0;
    VKE_SCRIPT(Weather)
};
