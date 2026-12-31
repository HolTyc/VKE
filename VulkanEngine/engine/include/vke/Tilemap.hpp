#pragma once

#include "Components.hpp"

#include <algorithm>
#include <cstdint>

namespace vke {

// Columns and rows of a map, from the first to the one after the last.
struct TileRange {
    size_t left = 0, top = 0, right = SIZE_MAX, bottom = SIZE_MAX;
};

// Draw a uniform run as one quad. Physics can use the same local box so a
// tilemap needs neither hidden child entities nor a second collision layer.
template <class Visit>
void forEachTileRun(const TilemapComponent& map, Visit visit, const TileRange& range = {}) {
    if (!(map.tileSize > 0)) return;
    for (size_t y = range.top; y < std::min(map.rows.size(), range.bottom); ++y) {
        const auto& row = map.rows[y];
        const size_t last = std::min(row.size(), range.right);
        for (size_t start = range.left; start < last;) {
            size_t end = start + 1;
            while (end < last && row[end] == row[start]) ++end;
            if (const Tile* tile = map.tile(row[start])) {
                const glm::vec2 center{(float(start) + float(end) - 1) * .5f, -float(y)};
                visit(*tile, center * map.tileSize, glm::vec2(float(end - start), 1) * map.tileSize);
            }
            start = end;
        }
    }
}

} // namespace vke
