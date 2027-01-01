Bodies, colliders, characters on stairs and slopes, moving platforms and rays.

A `rigidBody` moves, a `collider` touches. A collider without a body on its entity or above it is part of the static level.

```json
{"name": "Player", "transform": {"position": [0, 1, 0]},
 "rigidBody": {"keepUpright": true},
 "collider": {"shape": "capsule", "radius": 0.4, "height": 1.8, "friction": 0},
 "character": {"stepHeight": 0.35, "maxSlope": 45},
 "scripts": [{"type": "Walker", "props": {}}]},
{"name": "Level", "transform": {},
 "meshRenderer": {"mesh": "model:assets/level.glb"}, "collider": {"shape": "mesh"}}
```

## Colliders

| `shape` | Uses | For |
| --- | --- | --- |
| `box` | `size` | walls, floors, crates |
| `sphere` | `radius` | balls. A circle in 2D |
| `capsule` | `radius`, `height` with its round ends, along Y | people |
| `cylinder` | `radius`, full `height` along Y, flat ends | cans and barrels in 3D |
| `mesh` | `mesh`, or the model of `meshRenderer` when empty | levels from a `.glb` or `.obj` file, 3D only |

- All sizes are multiplied by the entity's scale. `offset` moves the collider.
- `trigger: true` reports who enters and blocks nobody.
- A mesh collider is a two-sided surface. Two meshes never collide with each other.
- `primitive:plane` has no thickness and cannot be a mesh collider. Use a flat box.
- Events and triggers need a body on at least one side. `vke shot --debug` draws every collider.

## Moving
Set `velocity` in `onFixedUpdate` (60 Hz). Writing a position teleports from any callback. By default rotation belongs to scripts.

For a loose 3D prop use `"rigidBody": {"tumble": true, "angularVelocity": [0, 0, 3]}`.
Impacts and friction change angular velocity in world radians per second. Dynamic bodies without a character rotate about the combined center of their solid boxes, spheres, cylinders and capsules, weighted by volume.
A slow prop that settles on a level, grippy floor sleeps after half a second. Read `body.sleeping`. Velocity edits, impacts and losing support wake it.
For scripted carrying, disable tumble and clear angular velocity until release. Rotation advances in fixed steps. Avoid very fast spins near thin walls.

```cpp
#include <vke/Script.hpp>
class Walker : public vke::Script {
public:
    float speed = 5, jump = 5;
    void onFixedUpdate(float) override {
        auto* body = this->body();
        const float yaw = glm::radians(transform().rotation.y);
        const glm::vec3 forward(-std::sin(yaw), 0, -std::cos(yaw)), right(-forward.z, 0, forward.x);
        const glm::vec3 way = forward * input().axis("move_y") + right * input().axis("move_x");
        if (body->grounded) body->velocity = way * speed;
        if (body->grounded && input().pressed("jump")) body->velocity.y = jump;
    }
    VKE_SCRIPT(Walker, VKE_PROPERTY(speed), VKE_PROPERTY(jump))
};
```

`character` makes a body with a capsule (or box) walk like a person:

- It climbs steps up to `stepHeight`, at most half the collider's height, and follows the ground down.
- It stands on slopes up to `maxSlope`, slides down steeper ones and rides moving platforms.
- While `grounded`, `velocity` is relative to the ground and stays horizontal. After a jump it is the velocity in the world, with that of the platform added.
- There is no friction with the level. Set the velocity in every step, also to zero.
- Its collider stays upright. With portals, set `rigidBody.keepUpright`.

Check `grounded`, `ground` (a UUID for `scene().findByUuid`), `groundNormal` and `groundVelocity` on any body.

A moving platform uses `kinematic: true` and `velocity`. Setting its position leaves riders behind.

## Collision layers and rays

Each collider has a `layer` index (0–15, default 0) and a `mask` (default 65535, all layers). Bit N selects layer N. Both masks must include the other collider's layer for blocking or trigger events. Solid tiles use layer 0.

For example, `"collider": {"layer": 2, "mask": 3}` accepts layers 0 and 1. The Portal template puts loose cubes on layer 1 so the gun can select only walls and doors on layer 0.

```cpp
const int walls = vke::ColliderComponent::layerBit(0);
const auto hit = vke::Physics::raycast(scene(), from, direction, 20, &entity(), walls);
if (hit) vke::log(hit.entity->name + " at " + std::to_string(hit.distance));
```

Rays hit solids including meshes, skip triggers and ignore the fifth argument and its children (`nullptr` skips none). The optional sixth argument selects layers independently of contact masks. Omit it for all layers, pass zero for none.
