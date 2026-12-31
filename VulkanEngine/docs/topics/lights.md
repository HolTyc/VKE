Light, darkness and shadows in 2D scenes. For 3D see the topic rendering.

A 2D scene without a light looks as it was painted. With one, it is dark wherever no light shines.

```json
{"name": "Moonlight", "light": {"type": "directional", "color": [0.5, 0.6, 1], "intensity": 0.1}},
{"name": "Lantern", "transform": {"position": [2, 1, 0]},
 "light": {"color": [1, 0.8, 0.5], "intensity": 1.3, "range": 6, "shadows": true}}
```

| `type` | In 2D |
| --- | --- |
| `directional` | Shines evenly on the whole scene, from anywhere: the light of the night |
| `point` (default) | All around. Full at its position, 56% half way, nothing at `range` |
| `spot` | A cone along the entity's X axis, from `innerAngle` to `outerAngle`. Turn it with `rotation` around Z. A parent mirrored with a negative `scale.x` mirrors it as well |

- Colors are multiplied with the light. Several lights add up, and more than 1 makes things brighter than painted.
- Keep a directional light in the scene, even a very weak one. When scripts destroy the last light, the scene is no longer dark. One that is switched off or has `intensity` 0 still counts.
- Scripts with `<vke/Renderer3D.hpp>` can also set `renderer().ambientLight`, which is {.06, .06, .08} at the start.

## Shadows

A light with `"shadows": true` is blocked by

- solid tiles, unless the tile has `"castShadows": false`, for water and pits
- sprites with `"castShadows": true`, in the shape of their collider or else as a rectangle.

What blocks the light is lit itself, and everything behind it is dark. So hedges and walls stay visible. A light inside a solid tile or such a sprite shines out of it, so a character can cast a shadow and carry a lantern.

Shadows are worked out in every frame. Move the light, open a door with `setActive(false)` or repaint the map, and they follow.

## What glows

`"lit": false` on a `sprite` or `tilemap` keeps its colors in the dark: flames, signs, windows, the sky. Particles always glow. The UI and the background color of the window are not lit either.

```cpp
#include <vke/Script.hpp>
#include <cmath>

class Flicker : public vke::Script {
public:
    void onUpdate(float dt) override {
        time_ += dt;
        if (auto* light = entity().get<vke::LightComponent>()) light->intensity = 1.2f + 0.1f * std::sin(time_ * 9);
    }
    VKE_SCRIPT(Flicker)

private:
    float time_ = 0;
};
```

Check the picture with `vke shot`. In the editor **Create → Light** adds one, and the scene view shows its light and shadows at once. The Firefly Pond template has moonlight, a light on each firefly and rocks that cast shadows.
