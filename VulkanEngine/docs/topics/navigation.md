Finding ways through a 3D level, and characters that walk them.

Finds ways through a 3D level and walks them. The ground comes from the static
colliders: there is nothing to bake and nothing to place by hand.

```json
{"name": "Guard", "transform": {"position": [-10, 1, 5]},
 "rigidBody": {}, "character": {},
 "collider": {"shape": "capsule", "radius": 0.4, "height": 1.8},
 "navAgent": {"speed": 3.5, "stopDistance": 1.2, "target": {"entity": "0000000000000002"}}}
```

This guard follows entity 2 from the start. Scripts can send it anywhere:

```cpp
#include <vke/Script.hpp>

// Goes after the player as long as it sees them, and back to its post.
class Guard : public vke::Script {
public:
    float sight = 12;
    vke::EntityRef player;

    void onStart() override { post = transform().position; }
    void onFixedUpdate(float) override {
        auto* agent = entity().get<vke::NavAgentComponent>();
        auto* target = player.get(scene());
        if (!agent || !target) return;
        const glm::vec3 eye = transform().position + glm::vec3(0, .7f, 0), way = target->worldPosition() - eye;
        const bool seen = vke::Physics::raycast(scene(), eye, way, sight, &entity()).entity == target;
        if (seen && !chasing) agent->follow(target->uuid());
        if (!seen && chasing) agent->go(post);
        chasing = seen;
        if (agent->state == vke::NavAgentComponent::State::NoPath) vke::log(agent->problem);
    }
    VKE_SCRIPT(Guard, VKE_PROPERTY(sight), VKE_PROPERTY(player))

private:
    glm::vec3 post{0};
    bool chasing = false;
};
```

## NavAgentComponent

- `go(place)`, `follow(uuid)`, `stop()`.
- `state`: `Idle`, `Moving`, `Arrived` or `NoPath`. With `NoPath` it stands still,
  `problem` says why, and it tries again when the goal or the level changes.
- It sets the horizontal velocity of its body while that stands on something, and turns
  the entity so that -Z faces the way. `turnSpeed: 0` leaves the rotation alone.
- `vke play` lists the state of every agent, and `nav` events when it changes.

Its size is that of its collider. `character` gives the height of steps and the
steepest slope. Without one, an agent only walks over nearly flat ground.

## Asking for a path

```cpp
vke::NavShape size;                       // radius .4, height 1.8, stepHeight .35, maxSlope 45
const auto path = navigation().find(scene(), transform().position, goal, size);
if (path) vke::log("Way of " + std::to_string(path.length) + " units");
else vke::log(path.problem);              // path.nearest is as close as one can get
```

`points` are the corners on the ground. The same question always gets the same answer.

## Limits

- Paths walk: over slopes and steps, never over jumps, drops, ladders or portals.
- Only colliders without a body count as level. Lifts, doors with a body and crates are
  not avoided, and agents do not avoid each other. A door that is a static collider and
  gets moved or destroyed is noticed within half a second.
- An opening should be about half a radius wider than the agent.
- The first path in a level of 40 x 32 units takes some 20 milliseconds, later ones a few.
  Every change of a static collider starts over, so do not move one every frame.
