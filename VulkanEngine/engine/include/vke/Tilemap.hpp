#pragma once

#include "Components.hpp"

namespace vke {

// Draw a uniform run as one quad. Physics can use the same local box so a
// tilemap needs neither hidden child entities nor a second collision layer.
template <class Visit>
void forEachTileRun(const TilemapComponent& map, Visit visit) {
    if (!(map.tileSize > 0)) return;
    for (size_t y = 0; y < map.rows.size(); ++y) {
        const auto& row = map.rows[y];
        for (size_t start = 0; start < row.size();) {
            size_t end = start + 1;
            while (end < row.size() && row[end] == row[start]) ++end;
            if (const Tile* tile = map.tile(row[start])) {
                const glm::vec2 center{(float(start) + float(end) - 1) * .5f, -float(y)};
                visit(*tile, center * map.tileSize, glm::vec2(float(end - start), 1) * map.tileSize);
            }
            start = end;
        }
    }
}

} // namespace vke
