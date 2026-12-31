# C++ API for compiled games

For games in `projects/<name>/`, which link the engine and have a `main()` of their own, and for work on the engine itself. New games are better made as editor projects: see `vke docs` and the files in [topics](topics/).

## Anatomy of a game

```cpp
#include <vke/vke.hpp>

class MyGame : public vke::Application {
    using vke::Application::Application;

    void onStart() override   { /* build the scene: entities + components */ }
    void onUpdate(float dt) override { /* game logic, runs every frame before rendering */ }
    void onGui() override     { /* optional extra ImGui windows (only if config.editor) */ }
};

int main() {
    vke::AppConfig cfg;
    cfg.title  = "My Game";
    cfg.width  = 1600; cfg.height = 900;
    cfg.fullscreen = false;                    // true = borderless fullscreen on the primary
                                               // monitor at desktop resolution (width/height ignored)
    cfg.mode   = vke::RenderMode::Continuous;  // game loop; OnDemand = render only on input (CAD-style)
    cfg.editor = true;                         // editor panels + fly cam (implies ImGui)
    cfg.gui    = false;                        // ImGui *without* editor panels — set this
                                               // (with editor=false) for game menus/HUDs via onGui()
    MyGame app(cfg);
    app.run();   // blocking; calls onStart once, then the loop
}
```

Inside `Application` you have `scene()`, `renderer()`, `window()`, `close()`,
`setRenderMode()`, `requestRedraw()`, and `setFullscreen(bool)` /
`isFullscreen()` for runtime fullscreen↔windowed switching (the swapchain
rebuild is automatic). `setEditorVisible(bool)` / `editorVisible()` show/hide
the editor panels + fly cam at runtime (needs `cfg.editor = true`; `onGui()`
keeps running either way) — the pattern for an in-game "edit mode" is
`cfg.editor = true`, `setEditorVisible(false)` in `onStart()`, then toggle on a
key, pausing your own camera/input controller while the editor is visible (see
`projects/backrooms/`, F1).

## Scene & components

`Scene` owns every `Entity`. Entities are identified by `uint32_t id()`;
**store ids, not pointers**, across frames if entities can be deleted
(`scene().find(id)` returns nullptr after deletion). `id()` is only valid while
the program runs. `uuid()` (`uint64_t`, `findByUuid`) is saved with the scene;
`vke::EntityRef` stores one.

Entities can have a parent. `transform()` is relative to it:

```cpp
scene().setParent(sword, &hand);          // keeps the world pose; false if it would make a cycle
scene().setParent(sword, nullptr);        // back to the top level
sword.worldPosition(); sword.worldMatrix(); sword.setWorldPosition(p);
sword.parent(); sword.children();         // destroying an entity destroys its children
```

A non-uniformly scaled parent with a rotated child would need shear, which
`Transform` cannot hold: `setParent` keeps the closest pose. Entities may be
created and destroyed inside `forEach`; destruction takes effect after the loop.

```cpp
auto& e = scene().createEntity("Player");      // every entity gets a Transform automatically
e.transform().position = {0, 1, 0};            // glm::vec3; rotation is Euler DEGREES (pitch X, yaw Y, roll Z)
auto& mr = e.add<vke::MeshRendererComponent>();
mr.mesh = renderer().primitive(vke::Primitive::Cube);   // Cube | Sphere | Plane (unit-sized, cached)
mr.mesh = renderer().loadModel("models/ship.obj");      // or Wavefront OBJ (triangulated on load)
mr.material.albedo    = {1.0f, 0.4f, 0.1f, 1.0f};
mr.material.shininess = 64.0f;    // Blinn-Phong exponent (1–256)
mr.material.specular  = 0.5f;     // specular strength (0–1)
mr.material.shader    = "basic";  // any name registered via registerShader

scene().destroyEntity(id);        // call renderer().waitIdle() first if the entity owned a mesh
e.get<T>() / e.has<T>() / e.remove<T>();   // component access; get returns T* or nullptr
scene().forEach<T>([](vke::Entity& e, T& c){ ... });   // entities with component T that are switched on
scene().forAll<T>([](vke::Entity& e, T& c){ ... });    // and those that are not, too
e.setActive(false);               // not drawn, lit, heard, touched or updated, nor what is below it
```

The built-in components (`Components.hpp`):
- `Transform` — position/rotation/scale, plus `matrix()`, `forward()`, `right()`, `up()`.
- `MeshRendererComponent` — `shared_ptr<Mesh>` + `Material`. No mesh ⇒ skipped silently.
- `CameraComponent` — `fov` (vertical, degrees), `nearClip`, `farClip`, `primary`.
  The renderer uses the **first entity whose camera has `primary == true`**;
  with no camera you get a fallback view from (4,4,8). Keep camera scale at {1,1,1}.
- `LightComponent` — `Directional` (direction = transform's `forward()`,
  position ignored), `Point` (position used, `range` = falloff radius) or
  `Spot` (position + direction + `range`, cone via `innerAngle`/`outerAngle`
  degrees — e.g. a flashlight), with `color` and `intensity`. Each object is
  lit by the 8 lights that matter most to it. `shadows` turns on shadow maps for
  the first directional and the four nearest spot lights. 2D scenes follow
  [other rules](topics/lights.md).
- `SkinnedMeshRendererComponent` — rigged glTF model + animation playback
  (below). Not replicated by NetworkComponent. Scenes store `modelPath` and the
  clip's name.
- `ColliderComponent` / `RigidBodyComponent` / `AudioSourceComponent` — see
  "Input, physics and audio".

## Skinned models & animation

`renderer().loadSkinnedModel("models/hero.glb")` loads a rigged .glb (skin +
all its animation clips; cached by path like `loadModel`) and returns a
`shared_ptr<SkinnedModel>`; drop it in a `SkinnedMeshRendererComponent` and
the entity renders GPU-skinned (bone palettes go up per draw in a dynamic
UBO — set 1 — under the `"skinned"` shader; register variants with
`registerSkinnedShader`, same push-constant/material contract as static
shaders plus `set=1 binding=0 uniform Bones { mat4 joints[64]; }` and vertex
locations 4/5 = joints/weights — copy `skinned.vert`).

```cpp
auto& smr = e.add<vke::SkinnedMeshRendererComponent>();
smr.model = renderer().loadSkinnedModel("models/hero.glb",
    [](const std::string& node) { return node.find("Sword") == std::string::npos; });
smr.material.albedo = {1, 1, 1, 1};          // tints the baked texture colors
smr.play(smr.model->clipIndex("Run"));       // switch clips (restarts on change)
smr.speed = 1.3f; smr.loop = true;           // time auto-advances each frame
```

- Clips: `model->clipIndex(name)` / `clips()`; `clip = -1` renders the bind
  pose. LINEAR/STEP keys supported (CUBICSPLINE read as linear).
- The optional `nodeFilter` drops mesh nodes by name at load (bundled weapon
  variants etc.). Rigid child meshes parented to bones (helmets, props) are
  baked to follow their joint; textures and materials of the file are used
  as they are.
- Rig limit: 63 joints (`MAX_JOINTS` = 64 palette slots, one reserved).
  `boundsMin()/boundsMax()` give the bind-pose AABB (scale characters by
  height). `jointGlobal(clip, t, jointIndex(name))` returns a joint's
  model-space matrix for attaching props.
- Up to 256 skinned draws per frame; extras are dropped silently.
- Networking: the component is **not** replicated — replicate an invisible
  anchor entity and attach the skinned visual locally on every peer (see
  `projects/shooter/src/Characters.hpp` for the pattern).

New component types: subclass `vke::Component`, then `e.add<MyComponent>()` just
works (storage is a per-entity type-indexed map). The renderer only knows the
built-ins; drive custom behavior from `onUpdate` via `scene().forEach<MyComponent>`.

## Materials & textures

`renderer().loadTexture("textures/floor.jpg")` (stb_image formats; sRGB,
mipmapped, cached by path) returns a `shared_ptr<Texture>` for
`Material::texture`; `material.uvScale` tiles the UVs (it rides push
`params.z`). The `"basic"` and `"skinned"` shaders sample it multiplied with
albedo x vertex color; materials without a texture bind a 1x1 white, so
untextured content renders exactly as before. Custom shaders opt in by
declaring `layout(set = 2, binding = 0) uniform sampler2D albedoTex;`. For
world-space tiling on scaled cube maps see the box-mapped
`projects/shooter/shaders/level.frag`. Budget: 1024 textures in use at a time;
texture and uvScale are not replicated. Scenes store `texturePath` and uvScale, so
set `texturePath` along with `texture` if the scene will be saved.

## Input, physics and audio

```cpp
input().axis("move_x");            // -1..1; also held / pressed / released("jump")
input().setActions({{"dash", {"LeftShift", "PadB"}, {}}});   // Input::bindings() lists the names

auto& body = e.add<vke::RigidBodyComponent>();   // velocity, mass, gravityScale, damping, kinematic, grounded
auto& box = e.add<vke::ColliderComponent>();     // Box/Sphere/Capsule/Mesh, size, radius, height, offset, trigger, friction, bounciness

audio().play("assets/hit.wav", 0.8f);            // once
audio().playAt("assets/hit.wav", e.worldPosition()); // once at a fixed world position
e.add<vke::AudioSourceComponent>().clip = "assets/music.mp3";  // loop, volume, pitch, spatial, range
```

- `GameRuntime` updates the audio listener from the primary camera. If you run
  your own loop, call `audio().updateListener(scene())` before the first sound
  and `audio().update(scene())` once per frame.
- `GameRuntime` runs a frame: as many fixed steps of 1/60 s as time allows
  (`onFixedUpdate`, then `Physics::step`, then contact callbacks), then
  `onUpdate`, with bodies drawn between their last two positions. The editor's
  Play and `vke-player` both use it. Compiled games own a `GameRuntime` or call
  `physics().step(scene(), dt)` with a constant dt and read `physics().events()`.
- Set `velocity` in fixed steps. Writing a body's position teleports it.
- **Bodies translate but never rotate by themselves.** Rotated colliders
  (ramps) work. There are no joints. Characters and pathfinding:
  see [physics](topics/physics.md) and [navigation](topics/navigation.md).
- A collider without a body on itself or above it is static. Colliders on
  children belong to the parent's body, e.g. a trigger as a ground sensor.
- Triggers and collisions need a body on at least one side.
- Friction applies to surfaces that carry weight, not to walls.
- `pressed()` inside a fixed step reports each press exactly once.
- `Physics::raycast(scene, origin, dir, distance, ignore)` hits solid colliders.

### Portals (3D)

`PortalComponent` (`target` uuid, `size`, `color`, `open` 0..1) on an entity
whose +Z faces out of a wall, ~0.01 in front of it. Helpers are in `Portal.hpp`,
the reference use is `editor/templates/portal/`.

- Rendering: `Renderer3D::drawPortalViews` renders each visible portal's view
  into a texture first (scissored to its screen area, near plane clipped to the
  exit), up to `renderer().portalDepth` portals deep and 16 views per frame.
  Custom shaders work in these views without changes.
- Physics: a body reaching into an open portal ignores the wall and everything
  behind it and collides with the edges of the opening instead. It teleports
  when its entity's *position* crosses the plane, then scripts get `onTeleport`.
  `RigidBodyComponent::keepUpright` stops portals from turning the entity.
- Bodies halfway through are drawn on both sides, but only collide on theirs.
- `MeshRendererComponent::visibility`: `MainView` for view models, `PortalViews`
  for the player's own body.
- The `"tiled"` shader is `"basic"` with world-space UVs, for stretched walls.

## Conventions

- **Y-up, right-handed, forward = −Z** (camera at +Z looking at origin has rotation {0,0,0}).
- Rotation order: yaw (Y) → pitch (X) → roll (Z); all degrees.
- Units are arbitrary but primitives are unit-sized (cube edge 1, sphere diameter 1, plane 1×1 in XZ).
- `dt` in `onUpdate` is seconds, clamped to 0.1 max.
- FIFO present mode (vsynced) — don't write frame-rate-dependent logic; always scale by `dt`.
- In `RenderMode::OnDemand`, `onUpdate` only runs when an OS event arrives —
  continuous animation requires `Continuous` mode (or call `requestRedraw()` to force frames).

## Custom shaders

1. Create `assets/shaders/foo.vert` + `foo.frag`. **Copy the UBO/push-constant
   declarations from `basic.vert` verbatim** — the engine binds
   set 0 (binding 0: view/proj/camPos/ambient/lights[8]/lightCount)
   plus 96 bytes of push constants (model mat4, albedo vec4, params vec4 where
   x = shininess, y = specular, z = uv scale). Vertex inputs: location 0 pos,
   1 normal, 2 color, 3 uv. Declare `set = 2, binding = 0` as a sampler2D to
   read the material texture (bound for every draw; 1x1 white when unset).
2. Rebuild (generates the `.spv` files).
3. In `onStart()`:
   ```cpp
   renderer().registerShader("foo", "shaders/foo.vert.spv", "shaders/foo.frag.spv");
   mr.material.shader = "foo";
   ```
   Unknown shader names silently fall back to `"basic"`.
4. Apply gamma manually in fragment shaders (`pow(c, vec3(1.0/2.2))`) — the
   swapchain is UNORM, not sRGB (chosen so ImGui colors render exactly).

## Post-processing

One optional fullscreen post-process pass (e.g. the backrooms VHS filter):

```cpp
renderer().setPostProcessShader("shaders/mygame/fx.vert.spv", "shaders/mygame/fx.frag.spv"); // enables it
renderer().setPostProcessEnabled(false / true);   // runtime toggle
renderer().postProcessTime     = t;               // seconds — feed from onUpdate
renderer().postProcessStrength = 0.5f;            // shader convention: 0 = clean
renderer().postProcessParams   = {...};           // free vec4 for the shader
```

While enabled the scene renders into an offscreen texture (PostProcess.hpp:
one color+depth target per frame in flight) and the shader composites it onto
the swapchain; ImGui draws on top, unfiltered. The vertex shader must emit a
fullscreen triangle from `gl_VertexIndex` (no vertex buffers — copy
`projects/backrooms/shaders/vhs.vert`); the fragment shader gets
`sampler2D set 0 binding 0` (the scene) and a push block of two vec4s:
`timeRes` (time, strength, width, height) + `params`. All scene passes come from
`createScenePass`, so that their pipelines are interchangeable.

## Multiplayer

`app.network()` (or `network()` inside a Script) is a `vke::Network`
(Network.hpp). One player hosts — their PC is the server — and others join
with a 6-digit PIN; up to 8 players, star topology (clients talk to the host,
the host relays).

```cpp
network().host();                 // -> network().pin() is the 6-digit PIN
network().join("123456");         // PIN: LAN broadcast first, then rendezvous
network().join("1.2.3.4:47777");  // direct (host port-forwarded), no PIN
network().disconnect();
// replicate an entity: set up mesh/material FIRST, then
entity.add<vke::NetworkComponent>();   // spawns + syncs on every peer
// game events:
network().send(channel, bytes /*, reliable = true, toPeer = kAllPeers*/);
network().onMessage = [](uint8_t from, uint8_t ch, const std::string& d) { ... };
// also: onPeerJoined/onPeerLeft/onConnected/onDisconnected, state(), peers(),
// rttMs(peer), isHost(), peerId()  — join() is non-blocking, poll state().
```

How a PIN finds the host: (1) **LAN** — UDP broadcast, zero config, same
network only; (2) **internet** — a *rendezvous server* (`build/vke-rendezvous`,
engine-free single binary; run it on any public VPS, UDP port 47800) that maps
PIN -> host address and introduces the peers with UDP hole punching — set
`$VKE_RENDEZVOUS=host[:port]` or `network().setRendezvous()` on **both** ends;
game traffic stays peer-to-peer, the server only introduces. (3) direct
`ip:port`, no server, host must port-forward (UDP 47777).
`projects/netdemo/` is the reference use (host/join UI + one synced cube per
player, ~200 lines).

Replication rules & gotchas:
- **Owner-authoritative**: whoever added the NetworkComponent owns the entity;
  only the owner moves it (transforms go out at 20 Hz, remotes smooth with
  `NetworkComponent::lerpRate`, >8 units snaps). Replicas arrive with
  `remote = true` — never move or destroy a replica; destroying your *own*
  networked entity despawns it everywhere.
- The spawn message carries name + `Mesh::source` + material, so replicas load
  the same primitive/model — asset paths must exist on every peer (same build).
  Set mesh & material *before* `add<NetworkComponent>()`.
- Late joiners receive everything that already exists. On disconnect, replicas
  despawn and your own entities' `netId` resets so a new session re-announces
  them.
- Reliable messages are ordered per sender; unreliable ones can drop. Keep
  messages under ~1 KB. All peers must be the same engine build (protocol
  version-checked, little-endian assumed).
- Use `RenderMode::Continuous` — OnDemand blocks on window events and starves
  the socket pump. Security is hobby-grade: the PIN gates joining, traffic is
  unencrypted UDP.
- Editor: scripts may call `network()` during Play; Stop disconnects
  automatically. Wire protocol lives in `engine/src/net/Protocol.hpp` (shared
  with the rendezvous tool); transport is a single non-blocking UDP socket
  pumped from `Application::run` before `onUpdate` each frame.

## In-game editor overlay

When `cfg.editor = true`: main menu bar (render-mode switch, quit), Hierarchy
(spawn primitives/lights/cameras, right-click → Delete), Inspector (edit any
built-in component, add/remove components, switch material shader), Stats
overlay. **RMB-hold + WASD/QE** (Shift = fast) flies the primary camera. Editor
panels and your `onGui()` windows coexist. This overlay edits live state only;
use `vke::SceneSerializer` to save or load a scene yourself.

## Gotchas

- Call `renderer().waitIdle()` before destroying entities/meshes that may have
  been drawn in the last 2 frames (the editor's delete button already does this).
- `Mesh` is non-copyable and GPU-owned; share via the `shared_ptr` you got from
  `primitive()`/`loadModel()`. Meshes must be destroyed before the Renderer3D
  (automatic if they only live in the Scene).
- Push-constant block is exactly `sizeof(PushData)` = 96 bytes; if you change
  `PushData` (Renderer3D.hpp) you must update **every** shader's push block and vice versa.
- The GLSL `Light` struct (4 vec4s: position/color/direction/cone) must match
  `GpuLight` (Renderer3D.hpp) in **every** shader, same as `GlobalUBO`.
- Same for `GlobalUBO` — it is std140; vec4-align any new fields and mirror the
  GLSL struct in all shaders (`basic.*` and `toon.*` included).
- Alpha only counts with `material.transparent`. Transparent objects are drawn
  from far to near by their centers.
- Back-face culling is OFF (`Pipeline.cpp`, `VK_CULL_MODE_NONE`) so any OBJ
  renders; enable `VK_CULL_MODE_BACK_BIT` for perf on closed meshes.
- One light type quirk: a directional light's transform position is irrelevant
  but still shown in the editor.
- `Entity::name` is not unique; `findByName` returns the first match.
