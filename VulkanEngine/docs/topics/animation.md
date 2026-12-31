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

- `clip` names an animation in the model. Loading warns about unknown names.
- `fade` is the time to blend into the state, 0.2 seconds unless set.
- `next` follows a non-looping clip. Without it, the last pose stays.
- `state` selects the initial state. Component and state speeds multiply.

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

- Repeating `setState` keeps the clip running. Unknown states return false. Read `look->current` for the active state.
- To match steps to movement, set `look->speed` from the velocity.
- Without a table, `look->play("Wave", 0.3f)` blends into any clip in 0.3 seconds. It returns false if there is none. `play(index)` switches at once. Both leave the state table until the next `setState`.

## Turning a bone

`look->setBoneRotation("Head", {10, 25, 0});` adds local pitch, yaw and roll in degrees after blending. Each call replaces the previous offset. It persists across clips and affects descendants. Pass `{}` to clear it. A missing model or bone returns false.

Choose **Bone offsets** in the Inspector or add `"bones": {"Head": {"rotation": [10, 25, 0]}}` inside `skinnedMesh`. Names match the model exactly. See `Scout.cpp` in First Person for a walking character that watches the player.

## Things in a hand

Make the thing a child of the animated entity and name the bone. Its `transform` is then the offset from the bone, and it follows through every clip, transition and turned bone.

```json
{"id": "c2", "name": "Sword", "parent": "c1", "attach": {"bone": "hand.R"},
 "transform": {"position": [0, 0.1, 0], "rotation": [90, 0, 0]}, "meshRenderer": {"mesh": "model:assets/sword.glb"}}
```

- The thing keeps its size, because the scale of the bone is ignored. `vke play` warns about unknown bones.
- `scene().setParent(*sword, nullptr);` drops it where it is. To pick it up, use `setParent(*sword, hero, false)`, add a `vke::BoneAttachmentComponent` with the `bone`, and set the `transform()`.
- It is in place once all scripts have run. `look->joint("hand.R")` gives a bone at once, in the space of the model.

The scout of First Person carries its lantern this way.

## Limits

- One skin per file. A clip moves bones only, not separate nodes.
- Fades blend whole poses: there are no layers for the upper body alone and no
  events in clips. Keys of type STEP jump, CUBICSPLINE is read as linear.
- Up to 256 animated models are drawn per frame.
- Multiplayer does not replicate `skinnedMesh`. Send the state's name instead,
  or derive it from movement on every computer.
