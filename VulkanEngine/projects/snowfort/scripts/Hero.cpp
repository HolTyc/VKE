// One child with snowballs. Its player decides everything about it, also whether a hit counts.
#include "Game.hpp"
#include <cstdio>

using namespace game;

class Hero : public vke::Script {
public:
    int slot = -1, hits = 0, snow = kStartSnow, round = -1, anim = Idle, dir = 0; // dir: 0 down, 1 up, 2 right, 3 left
    float speed = 4.7f, aimSpeed = 2.f, chargeTime = .9f, nearest = 2.2f, farthest = 10.f, scoopTime = .8f, buildTime = .5f;

    void onStart() override {
        for (auto* c : entity().children()) {
            if (c->name == "Body") look_ = c->id();
            if (c->name == "Ring") ring_ = c->id();
            if (c->name == "Arrow") arrow_ = c->id();
            if (c->name == "Target") target_ = c->id();
            if (c->name == "ChargeBack") back_ = c->id();
            if (c->name == "ChargeFill") fill_ = c->id();
        }
        shownHits_ = -1;
        update();
    }
    void onDestroy() override { heroes.erase(entity().id()); }

    void onFixedUpdate(float dt) override {
        if (mine()) play(dt);
        update();
    }

    void onRequest(uint8_t, const std::string& what) override {
        if (what == "refund") {
            snow = std::min(kMaxSnow, snow + kWallCost);
            say("No room for a wall here");
            return;
        }
        float x = 0, y = 0;
        if (std::sscanf(what.c_str(), "hit %f %f", &x, &y) != 2) return;
        if (hits >= kLives || safe_ > 0 || (match.phase != Fight && match.phase != Waiting)) return;
        knock_ = glm::vec2(x, y) * 5.f;
        safe_ = .9f;
        act(Hurt, .35f);
        if (match.phase != Fight) return; // practice does not count
        hits = match.cold ? kLives : hits + 1;
        if (hits >= kLives) act(Frozen, 0);
    }

    void onUpdate(float dt) override {
        time_ += dt;
        const float y = transform().position.y;
        const int who = std::clamp(slot, 0, kSlots - 1);
        const bool frozen = hits >= kLives;
        if (auto* e = scene().find(look_)) {
            auto* s = e->get<vke::SpriteComponent>();
            auto* a = e->get<vke::SpriteAnimationComponent>();
            static const char* const names[] = {"idle", "run", "charge", "throw", "scoop", "hurt", "frozen", "cheer"};
            std::string clip = std::string(kNames[who]) + "_" + names[frozen ? int(Frozen) : anim];
            if (!frozen && anim < Hurt + 1) clip += dir == 0 ? "_down" : dir == 1 ? "_up" : "_side";
            a->play(clip);
            const float size = std::abs(e->transform().scale.y);
            e->transform().scale.x = !frozen && dir == 3 && anim != Cheer ? -size : size;
            s->layer = layerOf(y);
            const bool blink = mine() && safe_ > 0 && !frozen && std::fmod(time_, .16f) < .07f;
            s->color = {1, 1, 1, slot < 0 ? 0.f : blink ? .45f : 1.f};
            shake_ = std::max(0.f, shake_ - dt);
            e->transform().position.x = shake_ > 0 ? std::sin(time_ * 70) * shake_ * .22f : 0;
        }
        if (auto* e = scene().find(ring_)) {
            glm::vec4 c = kColors[who];
            c.a = slot < 0 ? 0 : mine() && !frozen ? 1.f : .8f;
            e->get<vke::SpriteComponent>()->color = c;
        }
        ownMarks();
        sounds(dt);
    }

private:
    unsigned look_ = 0, ring_ = 0, arrow_ = 0, target_ = 0, back_ = 0, fill_ = 0;
    glm::vec2 aim_{0, -1}, wish_{0}, knock_{0};
    float left_ = 0, charge_ = 0, safe_ = 0, wishTime_ = 0, time_ = 0, step_ = 0, shake_ = 0, rest_ = 0;
    bool charging_ = false, building_ = false, wallTall_ = false;
    glm::vec2 wallAt_{0};
    int shownHits_ = 0, shownAnim_ = Idle;

    void act(int what, float seconds) {
        anim = what, left_ = seconds;
        charging_ = false;
        if (what != Scoop) building_ = false;
    }

    void face(glm::vec2 d) {
        if (std::abs(d.x) > std::abs(d.y) * .95f) dir = d.x > 0 ? 2 : 3;
        else dir = d.y > 0 ? 1 : 0;
    }

    void play(float dt) {
        auto* b = body();
        slot = match.slotOf(network().peerId());
        if (slot < 0) return;
        if (round != match.round) { // a new round: warm again and back at the start
            round = match.round;
            hits = 0, snow = kStartSnow, charge_ = 0, safe_ = 0, rest_ = 0;
            knock_ = {};
            act(Idle, 0);
            transform().position = {kSpawns[slot].x, kSpawns[slot].y, 0};
            aim_ = slot == 0 ? glm::vec2(1, 0) : slot == 1 ? glm::vec2(-1, 0) : slot == 2 ? glm::vec2(0, -1) : glm::vec2(0, 1);
            face(aim_);
        }
        safe_ = std::max(0.f, safe_ - dt), rest_ = std::max(0.f, rest_ - dt);
        knock_ *= std::exp(-7 * dt);
        b->kinematic = hits >= kLives; // ice does not slide away
        if (hits >= kLives) {
            anim = Frozen;
            b->velocity = {0, 0, 0};
            return;
        }
        const bool free = match.phase == Fight || match.phase == Waiting;
        glm::vec2 move{input().axis("move_x"), input().axis("move_y")};
        if (glm::length(move) > 1) move = glm::normalize(move);
        if (glm::length(move) < .15f || !free) move = {0, 0};
        turn(move, dt);

        if (!free) {
            charging_ = building_ = false;
            left_ = 0;
            anim = match.phase >= RoundOver && match.winner == slot ? Cheer : Idle;
        } else if (left_ > 0) { // throwing, scooping, building or hurt
            left_ -= dt;
            if (left_ <= 0) {
                if (anim == Scoop && building_) finishWall();
                else if (anim == Scoop) snow = std::min(kMaxSnow, snow + kScoop);
                building_ = false;
                anim = Idle;
            }
        } else if (charging_) {
            charge_ = std::min(1.f, charge_ + dt / chargeTime);
            anim = Charge;
            if (!input().held("throw")) release();
        } else {
            anim = glm::length(move) > 0 ? Run : Idle;
            if (input().held("throw") && rest_ <= 0) {
                if (snow > 0) charging_ = true, charge_ = 0, anim = Charge;
                else if (input().pressed("throw")) audio().play("assets/sounds/empty.wav", .7f, 1), say("No snow left: scoop some up");
            } else if (input().pressed("scoop")) {
                if (snow < kMaxSnow) act(Scoop, scoopTime);
                else say("Your pockets are full");
            } else if (input().pressed("build")) startWall();
        }
        const float pace = left_ > 0 ? (anim == Throw ? aimSpeed : 0) : charging_ ? aimSpeed : speed;
        const glm::vec2 v{b->velocity.x - 0, b->velocity.y - 0};
        const glm::vec2 want = move * pace + knock_;
        const glm::vec2 next = v + (want - v) * std::min(1.f, 16 * dt);
        b->velocity = {next.x, next.y, 0};
    }

    // Two keys are never released in the same instant. A direction counts after a moment, so that diagonal aim stays.
    void turn(glm::vec2 move, float dt) {
        if (glm::length(move) == 0) {
            wishTime_ = 0;
            return;
        }
        const glm::vec2 d = glm::normalize(move);
        if (glm::dot(d, wish_) > .99f) wishTime_ += dt;
        else wish_ = d, wishTime_ = 0;
        const bool diagonal = std::abs(d.x) > .3f && std::abs(d.y) > .3f;
        if (left_ > 0 && anim != Throw) return;
        if (diagonal || wishTime_ > .07f) aim_ = d, face(d);
    }

    float range() const { return nearest + (farthest - nearest) * charge_; }

    glm::vec2 assisted() const { // bends a throw by up to 13 degrees towards somebody who is almost in line
        glm::vec2 best = aim_;
        float close = std::cos(glm::radians(13.f));
        for (auto& [id, h] : heroes) {
            if (h.mine || h.frozen || h.slot < 0) continue;
            const glm::vec2 to = h.pos - glm::vec2(transform().position);
            const float d = glm::length(to);
            if (d < .1f || d > range() + 1.5f) continue;
            if (const float c = glm::dot(to / d, aim_); c > close) close = c, best = to / d;
        }
        return best;
    }

    void release() {
        const glm::vec2 d = assisted(), at = glm::vec2(transform().position);
        newBalls.push_back({at, d, range(), 7.5f + 5 * charge_, slot});
        spawn("prefabs/Snowball.prefab", {at.x + d.x * .3f, at.y + d.y * .3f, 0});
        --snow;
        rest_ = .4f;
        face(d);
        act(Throw, .25f);
    }

    void startWall() {
        if (snow < kWallCost) {
            audio().play("assets/sounds/empty.wav", .7f, 1);
            say("A wall takes " + std::to_string(kWallCost) + " snowballs");
            return;
        }
        const glm::vec2 ahead = dir == 0 ? glm::vec2(0, -.95f) : dir == 1 ? glm::vec2(0, .95f) : dir == 2 ? glm::vec2(1, 0) : glm::vec2(-1, 0);
        wallTall_ = dir >= 2;
        wallAt_ = glm::vec2(transform().position) + ahead;
        if (!roomFor(scene(), wallAt_, wallTall_)) {
            audio().play("assets/sounds/empty.wav", .7f, 1);
            say("No room for a wall here");
            return;
        }
        act(Scoop, buildTime);
        building_ = true;
    }
    void finishWall() {
        snow -= kWallCost;
        if (auto* m = scene().findByName("Match"))
            request(*m, "wall " + std::to_string(wallAt_.x) + " " + std::to_string(wallAt_.y) + " " + std::to_string(int(wallTall_)));
    }

    void update() {
        auto* n = entity().get<vke::NetworkComponent>();
        heroes[entity().id()] = {slot, n ? n->owner : 0, hits, snow, round, mine(), hits >= kLives, glm::vec2(transform().position)};
    }

    void ownMarks() { // only its own player sees the arrow and the aim
        const bool me = mine() && slot >= 0;
        auto show = [&](unsigned id, glm::vec4 color) {
            if (auto* e = scene().find(id)) e->get<vke::SpriteComponent>()->color = color;
        };
        const glm::vec4 none{0, 0, 0, 0}, color = me ? kColors[slot] : none;
        show(arrow_, me && hits < kLives ? color : none);
        if (auto* e = scene().find(arrow_)) e->transform().position.y = 2.42f + std::sin(time_ * 5) * .06f;
        const bool aiming = me && charging_;
        show(target_, aiming ? glm::vec4(1, 1, 1, .95f) : none);
        show(back_, aiming ? glm::vec4(.16f, .14f, .28f, .9f) : none);
        show(fill_, aiming ? glm::mix(glm::vec4(1, .95f, .7f, 1), glm::vec4(1, .55f, .25f, 1), charge_) : none);
        if (!aiming) return;
        const glm::vec2 to = assisted() * range();
        if (auto* e = scene().find(target_)) e->transform().position = {to.x, to.y, 0};
        if (auto* e = scene().find(fill_)) {
            e->transform().scale.x = 1.1f * std::max(.02f, charge_);
            e->transform().position.x = -.55f + .55f * charge_;
        }
    }

    void sounds(float dt) { // every computer hears what it sees
        if (hits != shownHits_) {
            if (shownHits_ >= 0 && hits > shownHits_) {
                audio().play(hits >= kLives ? "assets/sounds/freeze.wav" : "assets/sounds/hit.wav", .9f, 1);
                shake_ = .3f;
                if (hits >= kLives) puffs.push_back({glm::vec2(transform().position) + glm::vec2(0, .7f), layerOf(transform().position.y) + 3, 2.2f});
            }
            shownHits_ = hits;
        }
        const float gain = mine() ? .8f : .5f;
        if (anim != shownAnim_) {
            if (anim == Throw) audio().play("assets/sounds/throw.wav", gain, 1);
            if (anim == Scoop) audio().play("assets/sounds/scoop.wav", gain, 1);
            shownAnim_ = anim;
            step_ = .1f;
        }
        if (anim == Run && (step_ -= dt) <= 0) {
            step_ = .26f;
            audio().play("assets/sounds/step.wav", gain * .4f, .9f + .2f * vke::random());
        }
    }

    VKE_SCRIPT(Hero, VKE_SYNC(slot), VKE_SYNC(hits), VKE_SYNC(snow), VKE_SYNC(round), VKE_SYNC(anim), VKE_SYNC(dir), VKE_PROPERTY(speed),
               VKE_PROPERTY(aimSpeed), VKE_PROPERTY(chargeTime), VKE_PROPERTY(nearest), VKE_PROPERTY(farthest), VKE_PROPERTY(scoopTime),
               VKE_PROPERTY(buildTime))
};
