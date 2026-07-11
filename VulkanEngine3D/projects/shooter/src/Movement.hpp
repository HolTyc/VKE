#pragma once

// First-person movement against the map's AABB list: WASD acceleration,
// gravity, jumping and a step-up assist that walks stairs (rise <= kStepUp)
// without jumping. Pure logic — no engine types — so it runs in the headless
// tests. The player is an axis-aligned box around `feet` (the bottom-center
// point, which is also what the game replicates).

#include "Map.hpp"

#include <glm/glm.hpp>

#include <cmath>
#include <vector>

namespace sh {

inline constexpr glm::vec3 kHalfExt{0.4f, 0.85f, 0.4f}; // player box half-extents
inline constexpr float kHeight    = 1.7f;
inline constexpr float kEyeHeight = 1.62f;
inline constexpr float kWalkSpeed   = 7.0f;
inline constexpr float kSprintSpeed = 9.6f;
inline constexpr float kJumpVel     = 8.2f;  // apex ~1.5 — clears a 1.2 crate
inline constexpr float kGravity     = 22.0f;
inline constexpr float kMaxFall     = 30.0f;
inline constexpr float kStepUp      = 0.55f; // max rise walked without a jump

struct MoveInput {
    glm::vec2 wishDir{0.0f}; // desired direction in world XZ, length <= 1
    bool sprint = false;
    bool jump   = false; // held is fine — re-jumps on landing
};

struct MoveEvents {
    bool jumped = false;
    bool landed = false;
    float landSpeed = 0.0f; // downward speed at touchdown, for sound volume
};

struct PlayerState {
    glm::vec3 feet{0.0f};
    glm::vec3 vel{0.0f};
    bool grounded = false;
};

inline AABB playerAabb(const glm::vec3& feet) {
    // Built from feet with no round-trip arithmetic: when standing exactly on
    // a surface, box.min.y == surface top *bit-for-bit*, so the strict
    // inequality in intersects() excludes flush contact instead of producing
    // a phantom 1e-7 overlap that clamps horizontal movement.
    return {{feet.x - kHalfExt.x, feet.y, feet.z - kHalfExt.z},
            {feet.x + kHalfExt.x, feet.y + kHeight, feet.z + kHalfExt.z}};
}

inline bool freeAt(const glm::vec3& feet, const std::vector<AABB>& solids) {
    const AABB box = playerAabb(feet);
    for (const AABB& s : solids)
        if (intersects(box, s)) return false;
    return true;
}

// Slides feet by (dx, dz), clamping each axis against the solids. Returns
// true if anything clamped. Clamped axes get their velocity zeroed.
inline bool slideHorizontal(PlayerState& s, float dx, float dz,
                            const std::vector<AABB>& solids) {
    constexpr float eps = 1e-4f;
    bool clamped = false;
    const int axes[2] = {0, 2};
    const float deltas[2] = {dx, dz};
    for (int i = 0; i < 2; ++i) {
        const int axis = axes[i];
        const float delta = deltas[i];
        if (delta == 0.0f) continue;
        const float half = axis == 0 ? kHalfExt.x : kHalfExt.z;
        s.feet[axis] += delta;
        for (const AABB& sol : solids) {
            if (!intersects(playerAabb(s.feet), sol)) continue;
            if (delta > 0.0f) s.feet[axis] = sol.min[axis] - half - eps;
            else              s.feet[axis] = sol.max[axis] + half + eps;
            s.vel[axis] = 0.0f;
            clamped = true;
        }
    }
    return clamped;
}

inline MoveEvents stepPlayer(PlayerState& s, const MoveInput& in,
                             const std::vector<AABB>& solids, float dt) {
    MoveEvents ev;

    // Horizontal velocity chases the wish direction; snappy on the ground,
    // sluggish in the air.
    const float speed = in.sprint ? kSprintSpeed : kWalkSpeed;
    const glm::vec2 target = in.wishDir * speed;
    const float blend = 1.0f - std::exp(-(s.grounded ? 16.0f : 5.0f) * dt);
    s.vel.x += (target.x - s.vel.x) * blend;
    s.vel.z += (target.y - s.vel.z) * blend;

    if (s.grounded && in.jump) {
        s.vel.y = kJumpVel;
        s.grounded = false;
        ev.jumped = true;
    }
    s.vel.y = std::max(s.vel.y - kGravity * dt, -kMaxFall);

    // Horizontal: plain slide first; if that clamped and we're on the
    // ground, retry the whole move from kStepUp higher and settle onto
    // whatever is underneath (quake-style stair step). Whichever attempt
    // got further wins.
    const float dx = s.vel.x * dt, dz = s.vel.z * dt;
    const glm::vec3 start = s.feet;
    PlayerState plain = s;
    const bool clamped = slideHorizontal(plain, dx, dz, solids);

    bool stepped = false;
    if (clamped && s.grounded) {
        PlayerState up = s;
        up.feet.y += kStepUp;
        if (freeAt(up.feet, solids)) {
            slideHorizontal(up, dx, dz, solids);
            // Settle: highest surface under the lifted box, within the step.
            const AABB box = playerAabb(up.feet);
            float top = start.y;
            bool support = false;
            for (const AABB& sol : solids) {
                if (sol.min.x >= box.max.x || box.min.x >= sol.max.x ||
                    sol.min.z >= box.max.z || box.min.z >= sol.max.z)
                    continue;
                if (sol.max.y <= up.feet.y + 1e-3f && sol.max.y > top) {
                    top = sol.max.y;
                    support = true;
                }
            }
            if (support && top > start.y + 1e-4f) {
                up.feet.y = top;
                auto progress = [&start](const PlayerState& p) {
                    const glm::vec2 d{p.feet.x - start.x, p.feet.z - start.z};
                    return glm::dot(d, d);
                };
                if (progress(up) > progress(plain) + 1e-6f) {
                    s = up;
                    s.grounded = true;
                    stepped = true;
                }
            }
        }
    }
    if (!stepped) s = plain;

    // Vertical: clamp to the face we hit; landing re-grounds.
    const bool wasGrounded = s.grounded;
    const float fallSpeed = -s.vel.y;
    s.feet.y += s.vel.y * dt;
    bool onGround = false;
    for (const AABB& sol : solids) {
        if (!intersects(playerAabb(s.feet), sol)) continue;
        if (s.vel.y <= 0.0f) {
            s.feet.y = sol.max.y;
            onGround = true;
        } else {
            s.feet.y = sol.min.y - kHeight - 1e-4f;
        }
        s.vel.y = 0.0f;
    }

    if (!onGround && s.vel.y <= 0.0f) {
        // Ground probe just below the feet, so walking off a step by a hair
        // (or the settle above) doesn't flicker the grounded state.
        glm::vec3 probe = s.feet;
        probe.y -= 0.05f;
        onGround = !freeAt(probe, solids);
    }
    s.grounded = onGround;

    if (!wasGrounded && onGround) {
        ev.landed = true;
        ev.landSpeed = fallSpeed;
    }
    return ev;
}

} // namespace sh
