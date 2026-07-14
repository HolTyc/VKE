#pragma once

// The arena, as pure data: axis-aligned boxes (one unit-cube entity each),
// their collision volumes and the spawn points. No engine types in here so
// the layout and collision can be unit-tested headlessly; main.cpp turns
// each Box into an entity.
//
// Layout (44x44, walled, Y-up), three levels deep:
//   * Ground: an open midfield with chest-high L-walls on the diagonals,
//     crates and pillars for cover, a walled-in room under the central deck
//     ("the vault" — lantern-lit, a doorway and a window band per side), and
//     a hallway ring around the whole perimeter: the space under the wall
//     bridges, enclosed by an inner wall with central doorways and
//     shoot-through window parapets, opening into the under-platform corner
//     rooms at the intersections.
//   * y=2.2: four corner platforms joined by the wall-side bridges (the
//     hallway roofs) into a full elevated ring.
//   * y=3: the central 12x12 deck with a staircase on each side.
// All steps rise <= 0.5 so the movement controller's step-up assist walks
// them without jumping; crates are jumpable (1.2 < jump apex ~1.5). Window
// bands are shoot-through only: eye height 1.62 clears the 1.15 sill, but
// the gap under the 1.9 ceiling is too short to climb through.

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace sh {

struct AABB {
    glm::vec3 min{0.0f};
    glm::vec3 max{0.0f};
};

inline bool intersects(const AABB& a, const AABB& b) {
    return a.min.x < b.max.x && b.min.x < a.max.x &&
           a.min.y < b.max.y && b.min.y < a.max.y &&
           a.min.z < b.max.z && b.min.z < a.max.z;
}

inline bool containsPoint(const AABB& a, const glm::vec3& p, float inflate = 0.0f) {
    return p.x > a.min.x - inflate && p.x < a.max.x + inflate &&
           p.y > a.min.y - inflate && p.y < a.max.y + inflate &&
           p.z > a.min.z - inflate && p.z < a.max.z + inflate;
}

inline AABB boxAabb(const glm::vec3& pos, const glm::vec3& scale) {
    return {pos - scale * 0.5f, pos + scale * 0.5f};
}

// Slab test: does the segment a->b pass through the box?
inline bool segmentHits(const AABB& box, const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 d = b - a;
    float tmin = 0.0f, tmax = 1.0f;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(d[i]) < 1e-8f) {
            if (a[i] < box.min[i] || a[i] > box.max[i]) return false;
        } else {
            float t1 = (box.min[i] - a[i]) / d[i];
            float t2 = (box.max[i] - a[i]) / d[i];
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return false;
        }
    }
    return true;
}

// Line-of-sight helper (nameplate occlusion): anything solid between a and b?
inline bool segmentBlocked(const glm::vec3& a, const glm::vec3& b,
                           const std::vector<AABB>& solids) {
    for (const AABB& s : solids)
        if (segmentHits(s, a, b)) return true;
    return false;
}

// Texture/material class of a box — main.cpp maps these to textures and
// world-space UV scales on the "level" shader (Plain = untextured "basic").
enum Mat : uint8_t { MatPlain = 0, MatGround, MatWall, MatWood, MatMetal };

struct Box {
    glm::vec3 pos{0.0f};
    glm::vec3 scale{1.0f};
    glm::vec4 color{1.0f};
    float shininess = 24.0f;
    float specular  = 0.20f;
    bool  solid     = true; // false = visual trim only (no collider)
    Mat   mat       = MatPlain;
    glm::vec3 emissive{0.0f};      // self-glow color (deck trim strips)
    float emissivePower = 1.0f;
};

// A decorative model with a box collider: cover props (barrels, crates,
// pillars...). `pos` is the ground point (KayKit props keep their origin at
// y = 0); the collider extends `collider` upward/outward from it.
struct Prop {
    const char* model;      // path under assets, e.g. "shooter/models/kaykit/props/pillar.glb"
    glm::vec3 pos{0.0f};
    float yawDeg = 0.0f;    // keep to multiples of 90 — colliders stay AABBs
    float scale  = 1.0f;
    glm::vec3 collider{0.0f}; // full extents (x, height, z); zero = no collider
};

struct SpawnPoint {
    glm::vec3 feet{0.0f};
    float yawDeg = 0.0f; // facing, degrees (0 = looking down -Z)
};

struct MapData {
    std::vector<Box> boxes;
    std::vector<Prop> props;
    std::vector<AABB> solids;
    std::vector<SpawnPoint> spawns;
};

// Yaw (degrees) that makes Transform::forward() point from `from` toward the
// arena center, ignoring height.
inline float yawTowardCenter(const glm::vec3& from) {
    // forward = (-cos(pitch)sin(yaw), ..., -cos(pitch)cos(yaw))
    return glm::degrees(std::atan2(from.x, from.z));
}

inline MapData buildMap() {
    MapData m;
    auto add = [&m](const Box& b) {
        m.boxes.push_back(b);
        if (b.solid) m.solids.push_back(boxAabb(b.pos, b.scale));
    };
    // Props: ground-origin models; collider is an AABB rising from pos.
    auto prop = [&m](const Prop& p) {
        m.props.push_back(p);
        if (p.collider.x > 0.0f)
            m.solids.push_back({{p.pos.x - p.collider.x * 0.5f, p.pos.y,
                                 p.pos.z - p.collider.z * 0.5f},
                                {p.pos.x + p.collider.x * 0.5f, p.pos.y + p.collider.y,
                                 p.pos.z + p.collider.z * 0.5f}});
    };
    const char* kPillar  = "shooter/models/kaykit/props/pillar.glb";
    const char* kBoxL    = "shooter/models/kaykit/props/box_large.glb";
    const char* kBoxes   = "shooter/models/kaykit/props/box_stacked.glb";
    const char* kCrates  = "shooter/models/kaykit/props/crates_stacked.glb";
    const char* kBarrier = "shooter/models/kaykit/props/barrier_column.glb";
    const char* kBarrel  = "shooter/models/kaykit/props/barrel_large.glb";
    const char* kBarrels = "shooter/models/kaykit/props/barrel_small_stack.glb";
    const char* kTable   = "shooter/models/kaykit/props/table_long.glb";

    // Textured surfaces get near-white tints (the texture carries the color);
    // legs/pillars keep a cool concrete tint so they read as structure.
    const glm::vec4 cFloor {0.90f, 0.92f, 0.98f, 1.0f};
    const glm::vec4 cWall  {0.85f, 0.88f, 0.95f, 1.0f};
    const glm::vec4 cDeck  {1.00f, 0.97f, 0.92f, 1.0f};
    const glm::vec4 cStair {1.00f, 0.90f, 0.76f, 1.0f};
    const glm::vec4 cPlat  {0.88f, 0.90f, 0.98f, 1.0f};
    const glm::vec4 cPillar{0.62f, 0.65f, 0.75f, 1.0f};
    const glm::vec4 cTrim  {1.00f, 0.62f, 0.22f, 1.0f};

    // Floor slab, top face at y = 0.
    add({{0, -0.5f, 0}, {44, 1, 44}, cFloor, 8, 0.08f, true, MatGround});

    // Perimeter walls, 6 high, inner faces at +-22.
    add({{0, 3, -22.4f}, {45.6f, 6, 0.8f}, cWall, 24, 0.20f, true, MatWall});
    add({{0, 3,  22.4f}, {45.6f, 6, 0.8f}, cWall, 24, 0.20f, true, MatWall});
    add({{-22.4f, 3, 0}, {0.8f, 6, 44.8f}, cWall, 24, 0.20f, true, MatWall});
    add({{ 22.4f, 3, 0}, {0.8f, 6, 44.8f}, cWall, 24, 0.20f, true, MatWall});

    // Central deck: 12x12 slab, top at y = 3, on four legs. The underside
    // (y = 2.7) clears the 1.7-tall player, so the space below is playable.
    add({{0, 2.85f, 0}, {12, 0.3f, 12}, cDeck, 32, 0.35f, true, MatWood});
    for (int sx : {-1, 1})
        for (int sz : {-1, 1})
            add({{4.9f * sx, 1.35f, 4.9f * sz}, {0.9f, 2.7f, 0.9f}, cPillar, 24, 0.2f,
                 true, MatWall});
    // Glowing edge trim (visual only) — actually emissive, reads at any light.
    const glm::vec3 eTrim{1.0f, 0.45f, 0.12f};
    add({{0, 3.06f, -6.02f}, {12.3f, 0.12f, 0.14f}, cTrim, 8, 0.05f, false,
         MatPlain, eTrim, 1.6f});
    add({{0, 3.06f,  6.02f}, {12.3f, 0.12f, 0.14f}, cTrim, 8, 0.05f, false,
         MatPlain, eTrim, 1.6f});
    add({{-6.02f, 3.06f, 0}, {0.14f, 0.12f, 12.3f}, cTrim, 8, 0.05f, false,
         MatPlain, eTrim, 1.6f});
    add({{ 6.02f, 3.06f, 0}, {0.14f, 0.12f, 12.3f}, cTrim, 8, 0.05f, false,
         MatPlain, eTrim, 1.6f});

    // One staircase to the deck per side: 6 solid steps, each rising 0.5,
    // 0.9 deep, flush with the deck edge (|z| or |x| = 6).
    for (int i = 0; i < 6; ++i) {
        const float top  = 0.5f * float(i + 1);          // 0.5 .. 3.0
        const float dist = 6.0f + 0.45f + 0.9f * float(5 - i); // center distance from origin
        add({{0, top * 0.5f, -dist}, {2.6f, top, 0.9f}, cStair, 16, 0.12f, true, MatWood}); // north
        add({{0, top * 0.5f,  dist}, {2.6f, top, 0.9f}, cStair, 16, 0.12f, true, MatWood}); // south
        add({{-dist, top * 0.5f, 0}, {0.9f, top, 2.6f}, cStair, 16, 0.12f, true, MatWood}); // west
        add({{ dist, top * 0.5f, 0}, {0.9f, top, 2.6f}, cStair, 16, 0.12f, true, MatWood}); // east
    }

    // Corner platforms: 7x7 slabs, top at y = 2.2 (underside 1.9 — walkable
    // under), each on four slim legs with a 5-step staircase (rise 0.44)
    // facing the arena center.
    for (int sx : {-1, 1}) {
        for (int sz : {-1, 1}) {
            const glm::vec3 c{15.0f * sx, 0.0f, 15.0f * sz};
            add({{c.x, 2.05f, c.z}, {7, 0.3f, 7}, cPlat, 28, 0.30f, true, MatMetal});
            for (int lx : {-1, 1})
                for (int lz : {-1, 1})
                    add({{c.x + 2.6f * lx, 0.95f, c.z + 2.6f * lz},
                         {0.5f, 1.9f, 0.5f}, cPillar, 24, 0.2f, true, MatWall});
            // Stairs run along X for the (+,+)/(-,-) corners, along Z for the
            // others, always descending toward the arena center.
            const bool alongX = (sx == sz);
            for (int i = 0; i < 5; ++i) {
                const float top  = 0.44f * float(i + 1);         // 0.44 .. 2.2
                const float dist = 11.5f - 0.4f - 0.8f * float(4 - i); // from origin, on the stair axis
                if (alongX)
                    add({{dist * sx, top * 0.5f, c.z}, {0.8f, top, 2.2f}, cStair, 16,
                         0.12f, true, MatWood});
                else
                    add({{c.x, top * 0.5f, dist * sz}, {2.2f, top, 0.8f}, cStair, 16,
                         0.12f, true, MatWood});
            }
        }
    }

    // Perimeter ring: a wall-side bridge along each wall at platform height
    // (top y = 2.2, underside 1.9 — walkable under, same as the platforms),
    // butted flush against the outer edges of the two corner platforms it
    // joins, with 3x3 squares filling the outermost map corners. Together
    // with the platforms this is a complete elevated ring around the arena.
    // The open spans between platforms get a low rail (0.32 — the step-up
    // assist walks over it, so you can drop off anywhere) topped with a cool
    // emissive strip: the blue counterpart to the deck's orange trim.
    const glm::vec4 cRail{0.55f, 0.60f, 0.72f, 1.0f};
    const glm::vec3 eRail{0.40f, 0.62f, 1.00f};
    for (int s : {-1, 1}) {
        const float w = 20.0f * s;   // bridge centerline (spans 18.5..21.5)
        const float r = 18.56f * s;  // rail centerline, on the inner edge
        add({{0, 2.05f, w}, {37, 0.3f, 3}, cPlat, 28, 0.30f, true, MatMetal});   // N/S
        add({{w, 2.05f, 0}, {3, 0.3f, 37}, cPlat, 28, 0.30f, true, MatMetal});   // E/W
        add({{0, 2.36f, r}, {23, 0.32f, 0.12f}, cRail, 24, 0.15f});
        add({{r, 2.36f, 0}, {0.12f, 0.32f, 23}, cRail, 24, 0.15f});
        add({{0, 2.565f, r}, {23, 0.09f, 0.10f}, cTrim, 8, 0.05f, false,
             MatPlain, eRail, 1.5f});
        add({{r, 2.565f, 0}, {0.10f, 0.09f, 23}, cTrim, 8, 0.05f, false,
             MatPlain, eRail, 1.5f});
        for (float leg : {-7.6f, 7.6f}) { // slim legs under the open spans
            add({{leg, 0.95f, w}, {0.5f, 1.9f, 0.5f}, cPillar, 24, 0.2f, true, MatWall});
            add({{w, 0.95f, leg}, {0.5f, 1.9f, 0.5f}, cPillar, 24, 0.2f, true, MatWall});
        }
    }
    for (int sx : {-1, 1}) // corner squares between adjacent bridges + a leg
        for (int sz : {-1, 1}) {
            add({{20.0f * sx, 2.05f, 20.0f * sz}, {3, 0.3f, 3}, cPlat, 28, 0.30f,
                 true, MatMetal});
            add({{20.0f * sx, 0.95f, 20.0f * sz}, {0.5f, 1.9f, 0.5f}, cPillar, 24,
                 0.2f, true, MatWall});
        }

    // Hallway ring: the space under each bridge (floor 0, ceiling 1.9 = the
    // bridge underside, outer side = the perimeter wall) gets an inner wall
    // and becomes a corridor. Each wall is a central 1.8 doorway between
    // full-height piers, with window parapets in the open stretches — 1.15
    // sills you shoot over from either side but cannot climb through (the
    // 0.75 gap below the ceiling is shorter than the 1.7 player). The
    // corridors open into the under-platform spaces at both ends, so the
    // ground floor is a full lap of hallways with corner rooms — bridge legs
    // and the old wall-lane barriers land inside as obstacles. A warm
    // emissive strip runs along each ceiling (visual only).
    auto corridorWall = [&add, &cWall, &cTrim, &eTrim](bool alongX, int s) {
        const float d = 18.65f * s; // wall centerline; inner face at 18.5
        auto seg = [&](float c, float len, float h) {
            const glm::vec3 pos = alongX ? glm::vec3{c, h * 0.5f, d}
                                         : glm::vec3{d, h * 0.5f, c};
            const glm::vec3 scl = alongX ? glm::vec3{len, h, 0.3f}
                                         : glm::vec3{0.3f, h, len};
            add({pos, scl, cWall, 24, 0.20f, true, MatWall});
        };
        for (float m : {-1.0f, 1.0f}) {
            seg(1.8f * m, 1.8f, 1.9f);  // door jambs (door spans +-0.9)
            seg(4.2f * m, 3.0f, 1.15f); // window parapet
            seg(6.6f * m, 1.8f, 1.9f);  // mid piers
            seg(9.0f * m, 3.0f, 1.15f); // window parapet
            seg(11.0f * m, 1.0f, 1.9f); // end piers, flush with the mouths
        }
        const glm::vec3 p = alongX ? glm::vec3{0, 1.83f, 20.0f * s}
                                   : glm::vec3{20.0f * s, 1.83f, 0};
        const glm::vec3 sc = alongX ? glm::vec3{23, 0.07f, 0.16f}
                                    : glm::vec3{0.16f, 0.07f, 23};
        add({p, sc, cTrim, 8, 0.05f, false, MatPlain, eTrim, 1.4f});
    };
    for (int s : {-1, 1}) {
        corridorWall(true, s);
        corridorWall(false, s);
    }

    // The vault: the under-deck space walled into a room (ceiling 2.7 = the
    // deck underside, already lantern-lit). Per side: a 1.6 doorway and a
    // 2.2 window band (open 1.15..1.9), rotationally placed so every door
    // sits beside its side's staircase instead of behind it. The z-walls
    // span the full 11.3 width; the x-walls butt against them inside.
    auto roomWall = [&add, &cWall](bool alongX, float at, float halfLen,
                                   float dc, float wc) {
        auto seg = [&](float a, float b, float y0, float y1) {
            if (b - a < 0.05f) return;
            const glm::vec3 pos = alongX
                ? glm::vec3{(a + b) * 0.5f, (y0 + y1) * 0.5f, at}
                : glm::vec3{at, (y0 + y1) * 0.5f, (a + b) * 0.5f};
            const glm::vec3 scl = alongX ? glm::vec3{b - a, y1 - y0, 0.3f}
                                         : glm::vec3{0.3f, y1 - y0, b - a};
            add({pos, scl, cWall, 24, 0.20f, true, MatWall});
        };
        const float d0 = dc - 0.8f, d1 = dc + 0.8f;   // doorway
        const float w0 = wc - 1.1f, w1 = wc + 1.1f;   // window band
        seg(-halfLen, std::min(d0, w0), 0.0f, 2.7f);
        seg(std::min(d1, w1), std::max(d0, w0), 0.0f, 2.7f);
        seg(std::max(d1, w1), halfLen, 0.0f, 2.7f);
        seg(w0, w1, 0.0f, 1.15f); // sill under the window
        seg(w0, w1, 1.9f, 2.7f);  // lintel above it
    };
    roomWall(true, -5.5f, 5.65f, 3.3f, -3.0f);  // north wall
    roomWall(true, 5.5f, 5.65f, -3.3f, 3.0f);   // south
    roomWall(false, 5.5f, 5.35f, 3.3f, -3.0f);  // east
    roomWall(false, -5.5f, 5.35f, -3.3f, 3.0f); // west

    // Chest-high L-walls on the four diagonals between deck and corner
    // platforms: hard corners to fight around in the otherwise open
    // midfield. 1.3 high — shoot over standing (eye 1.62), hop on top
    // (apex ~1.5). The arms butt at x = 9.75 (flush, no overlap).
    for (int sx : {-1, 1})
        for (int sz : {-1, 1}) {
            add({{11.35f * sx, 0.65f, 9.5f * sz}, {3.2f, 1.3f, 0.5f}, cWall, 24,
                 0.20f, true, MatWall});
            add({{9.5f * sx, 0.65f, 11.1f * sz}, {0.5f, 1.3f, 3.2f}, cWall, 24,
                 0.20f, true, MatWall});
        }

    // Ground cover, all KayKit props (rotationally symmetric so no side is
    // favored). Everything low is jumpable (< 1.5 apex); barriers are 1.26
    // high — shoot over them, hide behind them.

    // Four dungeon pillars replace the old box pillars, same footprint.
    prop({kPillar, { 10, 0,  4}, 0,   0.85f, {1.30f, 3.4f, 1.30f}});
    prop({kPillar, {-10, 0, -4}, 90,  0.85f, {1.30f, 3.4f, 1.30f}});
    prop({kPillar, { -4, 0, 10}, 180, 0.85f, {1.30f, 3.4f, 1.30f}});
    prop({kPillar, {  4, 0,-10}, 270, 0.85f, {1.30f, 3.4f, 1.30f}});

    // Single crates at the old spots (1.2 cubes — jumpable).
    prop({kBoxL, { 8.5f, 0, -2.5f}, 0,   0.8f, {1.25f, 1.2f, 1.25f}});
    prop({kBoxL, {-8.5f, 0,  2.5f}, 90,  0.8f, {1.25f, 1.2f, 1.25f}});
    prop({kBoxL, { 2.5f, 0,  8.5f}, 180, 0.8f, {1.25f, 1.2f, 1.25f}});
    prop({kBoxL, {-2.5f, 0, -8.5f}, 270, 0.8f, {1.25f, 1.2f, 1.25f}});
    prop({kBoxL, { 12.0f, 0, 0}, 90,  0.8f, {1.25f, 1.2f, 1.25f}});
    prop({kBoxL, {-12.0f, 0, 0}, 270, 0.8f, {1.25f, 1.2f, 1.25f}});

    // Big stacked-box piles beside the east/west bridges (tucked inside the
    // ring so they don't clip its 1.9 underside). Their 2.1 top is a jump
    // away from the 2.2 bridge — a mid-wall shortcut onto the ring.
    prop({kBoxes, { 17.0f, 0, -5.0f}, 0,   0.62f, {2.2f, 2.1f, 2.3f}});
    prop({kBoxes, {-17.0f, 0,  5.0f}, 180, 0.62f, {2.2f, 2.1f, 2.3f}});

    // Mid crates flanking the north/south stair lanes.
    prop({kCrates, { 3.6f, 0, -13.5f}, 0,  0.75f, {1.60f, 1.6f, 1.70f}});
    prop({kCrates, {-3.6f, 0,  13.5f}, 180, 0.75f, {1.60f, 1.6f, 1.70f}});

    // Low barriers on the wall lanes: cover between mid-edge spawns and the
    // corners. 1.26 high — heads stay exposed.
    prop({kBarrier, { 11.0f, 0,  19.2f}, 0,  0.9f, {3.65f, 1.26f, 0.70f}});
    prop({kBarrier, {-11.0f, 0, -19.2f}, 0,  0.9f, {3.65f, 1.26f, 0.70f}});
    prop({kBarrier, { 19.2f, 0, -11.0f}, 90, 0.9f, {0.70f, 1.26f, 3.65f}});
    prop({kBarrier, {-19.2f, 0,  11.0f}, 90, 0.9f, {0.70f, 1.26f, 3.65f}});

    // Barrel clutter under each corner platform (fights under there now have
    // something to dodge around).
    for (int sx : {-1, 1})
        for (int sz : {-1, 1}) {
            prop({kBarrel, {12.9f * sx, 0, 12.9f * sz}, 0, 0.6f,
                  {1.15f, 1.2f, 1.15f}});
            prop({kBarrels, {16.6f * sx, 0, 12.1f * sz}, sx == sz ? 90.0f : 0.0f, 0.65f,
                  {1.25f, 1.15f, 1.25f}});
        }

    // Two long tables under the deck — vault in, duck out.
    prop({kTable, { 2.8f, 0, 0}, 0, 0.9f, {1.85f, 0.9f, 3.65f}});
    prop({kTable, {-2.8f, 0, 0}, 0, 0.9f, {1.85f, 0.9f, 3.65f}});

    // Spawn points: the four corner platform tops plus four inside the
    // hallway ring (behind each central doorway — protected, one step from
    // the arena), all facing the center.
    for (int sx : {-1, 1})
        for (int sz : {-1, 1}) {
            const glm::vec3 p{15.0f * sx, 2.2f, 15.0f * sz};
            m.spawns.push_back({p, yawTowardCenter(p)});
        }
    for (const glm::vec3 p : {glm::vec3{0, 0, -20.1f}, glm::vec3{0, 0, 20.1f},
                              glm::vec3{-20.1f, 0, 0}, glm::vec3{20.1f, 0, 0}})
        m.spawns.push_back({p, yawTowardCenter(p)});

    return m;
}

} // namespace sh
