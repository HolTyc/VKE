#pragma once

#include <functional>
#include <string>

namespace vke {

struct Tile;
struct TilemapComponent;
struct SpriteAnimationComponent;
class Texture;

// What the editor for tile pictures needs from its host. Without them it
// works on the numbers only.
struct TilePictures {
    std::function<bool(Tile&)> choose; // a list of images, true when another one was loaded
    std::function<const Texture*(const std::string& path)> preview; // for ImGui
};

// Editors for the two fields that are more than scalar properties. Each
// returns true only for data changes, so a change of brush creates no undo.
bool drawTilemapInspector(TilemapComponent& map, const TilePictures& pictures = {});
bool drawAnimationInspector(SpriteAnimationComponent& animation);

} // namespace vke
