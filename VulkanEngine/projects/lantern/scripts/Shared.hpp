#pragma once
#include <vke/Script.hpp>

#include <algorithm>
#include <cmath>
#include <string>

// What the scripts of one garden have to know about each other. It lives in session(), because scripts cannot
// reach each other directly:
//   "glow"   float  0 to 1, written by the moth
//   "wind"   vec3   added up by the wind zones, used and cleared by the moth in every step
//   "phase"  int    one of the values below, written by the garden, the gate and the moth
//   "time"   float  seconds of all gardens together, with failed attempts
namespace phase {
inline constexpr int Flying = 0;   // the player is in control
inline constexpr int Faded = 1;    // the glow is gone, the garden starts again
inline constexpr int Leaving = 2;  // through the gate
}

inline constexpr float LanternCost = 0.35f;   // the mark on the bar in assets/bar_frame.png shows the same value

inline bool isLantern(const vke::Entity& e) { return e.name.rfind("Lantern ", 0) == 0 && e.name.size() < 11 && std::isdigit(static_cast<unsigned char>(e.name[8])); }

inline float approach(float value, float target, float rate, float dt) {
    return target + (value - target) * std::exp(-rate * dt);
}

inline float smooth(float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

// The short way from one angle to another, in degrees.
inline float turnTowards(float angle, float target, float rate, float dt) {
    const float difference = std::remainder(target - angle, 360.f);
    return angle + difference * (1 - std::exp(-rate * dt));
}
