// What the scripts of the crypt share with each other. Playtests read session() instead.
#pragma once
#include <vke/Renderer3D.hpp>
#include <vke/Script.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace candle {

struct State {
    bool paused = false;
    bool caught = false;          // a skeleton has grabbed the player, the level starts again soon
    glm::vec3 grabbedBy{0};
    glm::vec3 feet{0}, eye{0}, look{0, 0, -1};
    bool lit = true;              // the candle burns
    float still = 0;              // seconds without a step
    float heard = 0;              // how far the steps can be heard
    bool wet = false;             // in the water
    uint64_t ground = 0;          // what the player stands on
    bool riding = false;          // on the barge or the lift
    bool heavy = false;           // carries the counterweight
    float danger = 0;             // 0 to 1, how close the hunt is
    int hunters = 0;
    std::string item;             // what the player carries, for the HUD
    std::string prompt; float promptUntil = 0;
    std::string message; float messageUntil = 0;
    float clock = 0;              // seconds in this level
    float leaving = -1;           // counts up while the picture fades to the next scene
    std::string next;
    glm::vec3 fadeColor{0};

    // A candle that nobody moves burns with a flame that the dead cannot come near.
    bool steady() const { return lit && !wet && still > .7f; }
    // The dead do not go into water or onto things that float in it.
    bool outOfReach() const { return wet || riding; }
};

inline State state;

inline void say(const std::string& text, float seconds = 4) {
    state.message = text;
    state.messageUntil = state.clock + seconds;
}

inline void leaveTo(const std::string& scene, glm::vec3 color = glm::vec3(0)) {
    if (state.leaving >= 0) return;
    state.leaving = 0; state.next = scene; state.fadeColor = color;
}

/// Is the player close to this place and looks at it? Shows what the use button would do.
inline bool offered(glm::vec3 place, const std::string& what, float reach = 2.6f) {
    if (state.caught || state.paused || state.leaving >= 0) return false;
    const glm::vec3 way = place - state.eye;
    const float d = glm::length(way);
    if (d > reach || (d > .8f && glm::dot(way / d, state.look) < .55f)) return false;
    state.prompt = what;
    state.promptUntil = state.clock + .1f;
    return true;
}

inline float approach(float from, float to, float step) { return from < to ? std::min(to, from + step) : std::max(to, from - step); }

} // namespace candle
