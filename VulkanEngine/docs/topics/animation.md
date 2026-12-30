Animated 3D characters: blending between clips, and states such as idle, run and jump.

For a rigged `.glb` (up to 63 joints). `vke schema skinnedMesh` lists all fields.

## A state table in the scene

```json
{ "id": "c1", "name": "Hero",
  "skinnedMesh": {
    "model": "assets/hero.glb",
    "state": "idle",
    "states": {
      "idle": { "clip": "Idle" },
      "run":  { "clip": "Running", "speed": 1.2 },
      "jump": { "clip": "Jump", "loop": false, "fade": 0.1, "next": "idle" }
    },
    "material": { "shader": "skinned" }
  },
  "scripts": [{ "type": "Hero" }] }
```

- `clip` is the animation's name in the model. Loading the scene warns about
  names the model does not have.
- `fade` is the time to blend into the state, 0.2 seconds unless set.
- `next` names the state that follows when a clip with `"loop": false` has
  ended. Without it, the last pose stays.
- `state` is the one to start in. `speed` of the component multiplies `speed`
  of the state.

## Switching from a script

```cpp
#include <vke/Script.hpp>

class Hero : public vke::Script {
public:
    void onUpdate(float) override {
        auto* look = entity().get<vke::SkinnedMeshRendererComponent>();
        const auto* b = body();
        if (!b->grounded) look->setState("jump");
        else look->setState(glm::length(b->velocity) > 0.5f ? "run" : "idle");
    }
    VKE_SCRIPT(Hero)
};
```

- Call `setState` as often as you like: a state that is already playing goes on.
  It returns false for a name that is not in `states`. `look->current` is the
  state being played.
- To match steps to movement, set `look->speed` from the velocity.

Without a table, blend into any clip by name:

```cpp
look->play("Wave", 0.3f);   // seconds to blend, false if there is no such clip
```

`play(index)` with a clip index switches at once. Both leave the state table
until the next `setState`.

## Things in a hand

`joint` gives a bone of the blended pose in the model's space. Do this in
`onUpdate`, after switching states:

```cpp
sword->setWorldMatrix(entity().worldMatrix() * look->joint("hand.R"));
```

## Limits

- One skin per file. A clip moves bones only, not separate nodes.
- Fades blend whole poses: there are no layers for the upper body alone and no
  events in clips. Keys of type STEP jump, CUBICSPLINE is read as linear.
- Up to 256 animated models are drawn per frame.
- Multiplayer does not replicate `skinnedMesh`. Send the state's name instead,
  or derive it from movement on every computer.
