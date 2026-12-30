Openings in walls that lead somewhere else, in 3D.

```json
{"id": "000000000000d001", "name": "Blue", "transform": {"position": [0, 1.2, -4.99]},
 "portal": {"target": {"entity": "000000000000d002"}, "size": [1.4, 2.3], "color": [0.1, 0.5, 1], "open": 1}}
```

- A portal faces along its +Z axis. Place it about 0.01 in front of a wall. The wall needs no hole.
- `target` is the other portal, which usually targets this one. `open` 0 is closed and invisible.
- Rigid bodies pass through and keep their speed. `keepUpright` on a player's `rigidBody` stops the turn, and `onTeleport` is the place to turn the view.
- Put a player's position at the eye with the collider `offset` below, so that the view changes sides at the right moment.
- `visibility` on a `meshRenderer`: `"mainView"` for a gun in the player's hand, `"portalViews"` for the player's own body.

```cpp
#include <vke/Script.hpp>
#include <glm/gtc/matrix_transform.hpp>

class Traveller : public vke::Script {
public:
    void onTeleport(vke::Entity& entry, vke::Entity& exit) override {
        const glm::mat4 passage = vke::portalPassage(entry, exit);   // turns positions and directions
        look_ = glm::vec3(passage * glm::vec4(look_, 0));
    }
private:
    glm::vec3 look_{0, 0, -1};
    VKE_SCRIPT(Traveller)
};
```

`vke::portalBetween(scene(), a, b)` returns the portal a line goes into. The Portal Gun template (`vke new game --template portal`) has complete player and gun scripts.
