The C++ names: every function a script can call, and the class behind each component.

Everything is in the namespace `vke` and comes with `#include <vke/Script.hpp>`, unless another header is named. `glm::vec2`, `vec3`, `vec4` are vectors.

## Components

`entity().get<vke::UIComponent>()` returns a pointer, or null. Members have the names from `vke schema`, apart from those listed.

| In scenes | Class | Members with another name or type in C++ |
| --- | --- | --- |
| `transform` | `Transform` | also `forward()`, `right()`, `up()` |
| `camera` | `CameraComponent` | `nearClip`, `farClip` |
| `light` | `LightComponent` | `type` is `LightComponent::Type::Point`, `Directional` or `Spot` |
| `sprite` | `SpriteComponent` | `texturePath`, and `texture`, see below |
| `animation` | `SpriteAnimationComponent` | `play("run")`, `clip` |
| `tilemap` | `TilemapComponent` | `rows`, `legend`, `tile('#')` |
| `ui` | `UIComponent` | `clicked`, `focused`, `hovered`, `texturePath`, `texture` |
| `follow` | `CameraFollowComponent` | `target` is a `uint64_t`: `other.uuid()` |
| `particles` | `ParticleEmitterComponent` | |
| `collider` | `ColliderComponent` | `shape` is `ColliderComponent::Shape::Box` ... |
| `rigidBody` | `RigidBodyComponent` | `grounded`, `ground`, `groundNormal`, `groundVelocity` |
| `character` | `CharacterComponent` | |
| `navAgent` | `NavAgentComponent` | `go(place)`, `follow(uuid)`, `stop()`, `state` |
| `meshRenderer` | `MeshRendererComponent` | `material.albedo`, `material.texture` |
| `skinnedMesh` | `SkinnedMeshRendererComponent` | `setState("run")`, `play("Wave", 0.3f)`, `current` |
| `audio` | `AudioSourceComponent` | `play()`, `stop()`, `playing()` |
| `portal` | `PortalComponent` | |
| `network` | `NetworkComponent` | `owner`, `remote`. In `<vke/Network.hpp>` |

Pictures: with `<vke/Renderer3D.hpp>` a script can call `sprite->texture = renderer().loadTexture("assets/b.png")`. For `ui` use `loadUITexture`. The result is cached.

## Entity and Scene

```text
std::string name;  uint32_t id();  uint64_t uuid();             // uuid is the 16-digit id of the file
T* get<T>();  bool has<T>();  T& add<T>();  void remove<T>();
Transform& transform();  glm::vec3 worldPosition();  void setWorldPosition(p);  glm::mat4 worldMatrix();
Entity* parent();  const std::vector<Entity*>& children();

Entity& createEntity(name);  void destroyEntity(id);            // id(), not the pointer
Entity* find(id);  Entity* findByUuid(uuid);  Entity* findByName(name);  Entity* primaryCamera();
bool setParent(Entity& child, Entity* parent);                  // null = top level. Keeps the place
void forEach<T>([](Entity&, T&) {});  entities();               // a list of unique_ptr<Entity>
```

## What a script has

```text
entity() transform() scene() body() input() physics() audio() session() network() navigation() renderer() window() app()
Entity* spawn("prefabs/Ball.prefab", position);                 // null if it cannot be read
bool loadScene("scenes/end.scene");
void drawText(text, glm::vec2 at, float size, glm::vec4 color);
glm::vec2 mousePosition();  bool mouseButtonDown(Mouse::Left);  bool keyDown(Key::W);   // <vke/Keys.hpp>
void setCursorCaptured(bool);  bool cursorCaptured();
bool mine();  void request(Entity& target, text);               // multiplayer

float input().axis(action);  bool input().held(action);  pressed(action);  released(action);
void audio().play(file, volume = 1, pitch = 1);
RayHit Physics::raycast(scene(), from, direction, distance, &entity());  // entity, point, normal, distance
NavPath navigation().find(scene(), from, to);                   // found, points, length, problem
float random();  void log(text);  void warn(text);
```

`app().close()` in `<vke/Application.hpp>` ends the game, for a Quit button. In the editor it stops Play.

A ray hits solid colliders in 2D and 3D, tilemaps too, but no triggers. `physics().gravity` can be changed while playing.

`network()` in `<vke/Network.hpp>`: `bool host()`, `void join(text)`, `void disconnect()`, `std::string pin()`, `NetState state()` (`Idle`, `Hosting`, `Searching`, `Connecting`, `Connected`, `Failed`), `std::string failReason()`, `bool inSession()`, `bool isHost()`, `uint8_t peerId()`, `std::vector<uint8_t> peers()`, `float rttMs(peer)`.

## Values for something just spawned

`onStart` of a spawned entity runs after your hook has returned. Until then its properties can still be set:

```cpp
#include <vke/Script.hpp>

class Thrower : public vke::Script {
public:
    void onFixedUpdate(float) override {
        if (!input().pressed("fire")) return;
        vke::Entity* ball = spawn("prefabs/Ball.prefab", transform().position);
        if (!ball) return;
        ball->get<vke::ScriptComponent>()->slots[0].props.emplace_back("range", 4.f); // the type must match
        ball->get<vke::RigidBodyComponent>()->velocity = {8, 0, 0};
    }
    VKE_SCRIPT(Thrower)
};
```
