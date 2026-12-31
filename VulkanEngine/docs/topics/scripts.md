C++ classes in `scripts/*.cpp` that give entities their behaviour.

```cpp
#include <vke/Script.hpp>

class Patrol : public vke::Script {
public:
    float speed = 2;
    vke::EntityRef target;

    void onStart() override { home_ = transform().position; }
    void onFixedUpdate(float dt) override {              // 60 times per second: move things here
        if (auto* b = body()) b->velocity.x = speed;
    }
    void onUpdate(float dt) override {}                  // once per picture: visuals and UI
    void onTriggerEnter(vke::Entity& other) override {
        if (other.name != "Player") return;
        vke::log("caught");
        scene().destroyEntity(entity().id());
    }

private:
    glm::vec3 home_{0};
    VKE_SCRIPT(Patrol, VKE_PROPERTY(speed), VKE_PROPERTY(target))
};
```

Attach it with `"scripts": [{"type": "Patrol", "props": {"speed": 3}}]`. `VKE_SCRIPT` comes last in the class. Properties can be `float`, `int`, `bool`, `glm::vec3`, `std::string` and `vke::EntityRef`. Shared code goes into `scripts/*.hpp`.

| Call | Use |
| --- | --- |
| `entity()`, `transform()`, `body()` | This entity, its transform, the rigid body that moves it (or null) |
| `entity().get<vke::SpriteComponent>()` | A component or null. Also `add`, `has`, `remove` |
| `entity().worldPosition()`, `setWorldPosition(p)` | For entities with a parent |
| `scene().findByName("Door")`, `target.get(scene())` | Another entity or null |
| `scene().forEach<vke::LightComponent>([](vke::Entity& e, vke::LightComponent& l) {})` | Everything with a component that is switched on |
| `spawn(prefab, position)`, `scene().destroyEntity(id)` | Create and destroy |
| `input()`, `audio()`, `physics()`, `network()` | See the topics input, audio, physics, multiplayer. All signatures are in the topic api |
| `loadScene(path)`, `session()` | See the topic levels |
| `entity.setActive(false)`, `setPaused(true)`, `setTimeScale(0.5f)` | See the topic pause |
| `drawText("Score 3", {0.5f, 0.05f}, 32)` | Text for one frame, positions from 0 to 1 |
| `vke::log(text)`, `vke::warn(text)` | Shown in the Console and in the report of `vke play` |
| `vke::random()` | From 0 to 1. The same in every test run, unlike `rand()` |

Other hooks: `onCollisionEnter(const vke::Collision&)`, `onCollisionExit`, `onTriggerExit`, `onTeleport`, `onDestroy`.

## Sharing values

Put the script class in a header such as `scripts/Moth.hpp` and include it in at least one script `.cpp`. Include the same header wherever you need the class.

```cpp
if (auto* player = scene().findByName("Player")) {
    if (auto* moth = player->script<Moth>()) drawText(std::to_string(moth->glow), {.5f, .1f});
}
```

`script<T>()` returns the first live script of that class or null. It also works on a newly spawned prefab and its children. The first lookup applies saved properties without calling `onStart`. Set initial values before returning from the spawning hook. See the topic api and the Firefly Pond template.

For values shared across scenes use the session.

```cpp
session().set("glow", 0.8f);                    // in the moth's onUpdate
const float glow = session().get("glow", 1.f);  // in the HUD, the gate, or a playtest
```

Clear values that belong to one level in `onStart`, because `session()` survives a scene change. For more than a few values use a struct in `scripts/Game.hpp`, for example `inline State state;` in a namespace. Playtests are a separate library and cannot see that struct, but they can read `session()`.

## Good to know

- Keep the `id()` or an `EntityRef`, never a pointer, from one frame to the next. Entities can be destroyed.
- Multiply by `dt` whatever changes in `onUpdate`.
- `vke build` reports errors with file and line. A crash in `vke play` or `vke test` names the script, hook, entity and line.
- Scripts are native code and run with the user's rights.
