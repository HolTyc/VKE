#pragma once

namespace vke {

struct TilemapComponent;
struct SpriteAnimationComponent;

// Editors for the two fields that are more than scalar properties. Each
// returns true only for data changes, so a change of brush creates no undo.
bool drawTilemapInspector(TilemapComponent& map);
bool drawAnimationInspector(SpriteAnimationComponent& animation);

} // namespace vke
