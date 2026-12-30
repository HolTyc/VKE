#pragma once

#include <glm/glm.hpp>

inline constexpr int kSeats = 4; // whoever joins later only watches

struct Player {
    const char* name;
    glm::vec4 color;
    glm::vec3 seat;
};
inline constexpr Player kPlayers[kSeats] = {
    {"GREEN", {.56f, .92f, .42f, 1}, {-3.5f, 1.2f, 0}},
    {"ORANGE", {1, .64f, .28f, 1}, {3.5f, 1.2f, 0}},
    {"BLUE", {.46f, .78f, 1, 1}, {-3.5f, -1.8f, 0}},
    {"PINK", {1, .6f, .82f, 1}, {3.5f, -1.8f, 0}},
};
