#pragma once
// Rules, and what the scripts of one computer tell each other.
#include <vke/Network.hpp>
#include <vke/Script.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace game {

constexpr int kSlots = 4, kLives = 3, kMaxSnow = 6, kStartSnow = 3, kScoop = 3, kWallCost = 2, kWallHits = 3,
              kWallsEach = 5, kRoundsToWin = 3;
constexpr float kLeft = -12.f, kRight = 12.f, kBottom = -6.f, kTop = 3.2f;

enum Phase { Waiting, Countdown, Fight, RoundOver, MatchOver };
enum Anim { Idle, Run, Charge, Throw, Scoop, Hurt, Frozen, Cheer };

inline const char* const kNames[kSlots] = {"Red", "Blue", "Green", "Gold"};
inline const glm::vec4 kColors[kSlots] = {
    {.94f, .33f, .29f, 1}, {.27f, .60f, .98f, 1}, {.32f, .78f, .42f, 1}, {.98f, .75f, .24f, 1}};
inline const glm::vec2 kSpawns[kSlots] = {{-9, -1.4f}, {9, -1.4f}, {0, 2.3f}, {0, -4.9f}};

inline int layerOf(float y) { return 1000 - int(std::lround(y * 20)); } // lower on the screen is in front

// Four small numbers in one synced int.
constexpr int kNobody = 15;
inline int nibble(int packed, int slot) { return (packed >> (slot * 4)) & 15; }
inline int withNibble(int packed, int slot, int v) { return (packed & ~(15 << (slot * 4))) | (v << (slot * 4)); }

// Everybody who is connected gets a color and keeps it.
inline int seat(int slots, const std::vector<uint8_t>& present) {
    for (int s = 0; s < kSlots; ++s) {
        const int who = nibble(slots, s);
        if (who != kNobody && std::find(present.begin(), present.end(), uint8_t(who)) == present.end())
            slots = withNibble(slots, s, kNobody);
    }
    for (uint8_t p : present) {
        int own = -1, free = -1;
        for (int s = kSlots - 1; s >= 0; --s) {
            if (nibble(slots, s) == p) own = s;
            if (nibble(slots, s) == kNobody) free = s;
        }
        if (own < 0 && free >= 0) slots = withNibble(slots, free, p);
    }
    return slots;
}

inline std::vector<uint8_t> present(vke::Network& net) {
    std::vector<uint8_t> all = net.peers();
    all.push_back(net.peerId());
    std::sort(all.begin(), all.end());
    return all;
}

struct HeroInfo {
    int slot = -1, owner = 0, hits = 0, snow = 0, round = -1;
    bool mine = false, frozen = false;
    glm::vec2 pos{0};
};
struct WallInfo {
    glm::vec2 pos{0};
    int builder = -1;
};
struct MatchInfo {
    int phase = Waiting, round = 0, slots = 0xffff, playing = 0, wins = 0, winner = -1, seconds = 0;
    bool cold = false;
    int slotOf(int peer) const {
        for (int s = 0; s < kSlots; ++s)
            if (nibble(slots, s) == peer) return s;
        return -1;
    }
    bool plays(int slot) const { return slot >= 0 && (playing >> slot & 1); }
};
struct Puff {
    glm::vec2 pos{0};
    int layer = 0;
    float size = 1;
};
struct NewBall { // read by the ball that spawn() has just made
    glm::vec2 from{0}, dir{1, 0};
    float range = 3, speed = 9;
    int slot = 0;
};

inline std::map<unsigned, HeroInfo> heroes; // by entity id, written by each Hero on this computer
inline std::map<unsigned, WallInfo> walls;
inline MatchInfo match;
inline std::vector<Puff> puffs;
inline std::deque<NewBall> newBalls;
inline std::deque<int> newWalls;
inline std::string hint; // a short remark for the player of this computer
inline float hintTime = 0;

inline void say(const std::string& text) { hint = text, hintTime = 2; }

inline const HeroInfo* heroOf(int slot, unsigned* id = nullptr) {
    for (auto& [key, h] : heroes)
        if (h.slot == slot) {
            if (id) *id = key;
            return &h;
        }
    return nullptr;
}

// Is there room for a low wall?
inline bool roomFor(vke::Scene& scene, glm::vec2 at, bool tall) {
    const glm::vec2 half = tall ? glm::vec2(.32f, .82f) : glm::vec2(.85f, .32f);
    if (at.x - half.x < kLeft || at.x + half.x > kRight || at.y - half.y < kBottom || at.y + half.y > kTop) return false;
    bool free = true;
    scene.forEach<vke::ColliderComponent>([&](vke::Entity& e, vke::ColliderComponent& c) {
        if (c.trigger || !free) return;
        const glm::vec3 p = e.worldPosition() + c.offset;
        const bool sphere = c.shape == vke::ColliderComponent::Shape::Sphere;
        const glm::vec2 h = sphere ? glm::vec2(c.radius) : glm::vec2(c.size.x, c.size.y) * .5f;
        if (std::abs(p.x - at.x) < half.x + h.x - .04f && std::abs(p.y - at.y) < half.y + h.y - .04f) free = false;
    });
    return free;
}

} // namespace game
