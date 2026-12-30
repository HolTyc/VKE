Bodies, colliders, characters on stairs and slopes, moving platforms and rays.

A `rigidBody` moves, a `collider` touches. A collider without a body on its entity
or above it is part of the level and never moves by itself.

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
| `mesh` | `mesh`, or the model of `meshRenderer` when empty | levels from a `.glb` or `.obj` file, 3D only |

- All sizes are multiplied by the entity's scale. `offset` moves the collider.
- `trigger: true` reports who enters and blocks nobody.
- A mesh collider is a surface with two sides, not a solid. Two meshes never collide
  with each other, so give moving things a simple shape.
- `primitive:plane` has no thickness and cannot be a mesh collider. Use a flat box.
- Events and triggers need a body on at least one side.
- `vke shot --debug` draws every collider.

## Moving

Set `velocity` in `onFixedUpdate`, which runs 60 times per second. Writing a position
teleports, from any callback. Bodies never tumble: rotation belongs to scripts.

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

- It climbs steps up to `stepHeight`, at most half the collider's height, and follows
  the ground down them. It stands still on slopes up to `maxSlope` and slides down
  steeper ones. It rides moving platforms.
- While `grounded`, `velocity` is relative to the ground and stays horizontal. After a
  jump it is the velocity in the world, with that of the platform added.
- There is no friction with the level. Set the velocity in every step, also to zero.
- Its collider stays upright. With portals, set `rigidBody.keepUpright`.

Every body knows what it stands on: `grounded`, `ground` (a uuid for
`scene().findByUuid`), `groundNormal`, `groundVelocity`.

A moving platform is a body with `kinematic: true` whose script sets `velocity`.
Setting its position instead leaves riders behind.

## Rays

```cpp
const auto hit = vke::Physics::raycast(scene(), from, direction, 20, &entity());
if (hit) vke::log(hit.entity->name + " at " + std::to_string(hit.distance));
```

They hit solid colliders, also meshes, and ignore the last argument with its children.
