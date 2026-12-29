# AGENTS.md — VKE (Vulkan 3D Engine)

VKE is a lightweight C++20/Vulkan 3D engine for Linux. This file is for agents
**building games/apps on top of the engine**. Engine internals live in
`engine/src/` — you rarely need to touch them; the public API is
`engine/include/vke/` and almost everything goes through `vke::Application`,
`vke::Scene` and `vke::Renderer3D`.

There are two ways to make a game: a compiled C++ project in `projects/<name>/`
(below), or a **data-driven editor project** opened in `./build/vke-editor`
(see "The editor app" near the end) — JSON scenes + hot-reloaded C++ scripts,
no engine rebuild needed.

## Build, run, iterate

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release   # first time only (FetchContent needs network)
cmake --build build -j$(nproc)
./build/sandbox        # or ./build/backrooms — every project binary lands in build/
```

- Games live in `projects/<name>/` — one directory per game, auto-discovered by
  the root CMakeLists. To add a new game create:
  ```
  projects/mygame/CMakeLists.txt   # just: vke_add_project(mygame)  (+ extra deps if any)
  projects/mygame/src/*.cpp        # all sources, globbed recursively
  projects/mygame/shaders/*.{vert,frag}   # optional, compiled to build/assets/shaders/mygame/
  projects/mygame/assets/          # optional, copied to build/assets/mygame/
  ```
  then re-run `cmake -S . -B build` once (new project dirs need a reconfigure;
  new files inside an existing project do not). Register project shaders as
  `renderer().registerShader("foo", "shaders/mygame/foo.vert.spv", ...)`.
  See `cmake/VkeProject.cmake` for the helper, `projects/sandbox/` for a minimal
  example and `projects/backrooms/` for a full game (custom shaders, audio dep,
  entity pooling, procedural world).
- Debug build (`build-debug/`) enables Vulkan validation layers — use it whenever
  you touch rendering code, errors print to stderr prefixed `[vulkan]`.
- The app opens a window; for a smoke test run `timeout 5 ./build/sandbox` and
  check the exit code is 124 (survived) and stderr has no `[vulkan]`/exception output.
- **Rendering is verifiable without eyes**: `VKE_SCREENSHOT=/tmp/f.ppm` dumps
  one frame (HUD included) to a PPM after `VKE_SCREENSHOT_FRAME` frames
  (default 90) and logs `[vke] screenshot written`. `VKE_DEBUG=1` prints the
  skinned-draw count every 120 frames. `VKE_HEADLESS=1` runs without opening a
  window or sound device (GLFW 3.4 and a Mesa driver) — use it for both.
- Tests: `ctest --test-dir build -j4` from the repo root. `tests/EditorDriver.hpp`
  drives the real editor with synthetic input; extend `tests/EditorWorkflow.cpp`
  when you change the editor.
- Engine shaders in `assets/shaders/*.{vert,frag}` (and per-project shaders in
  `projects/<name>/shaders/`) are compiled to `build/assets/shaders/` **at build
  time** by CMake (glslangValidator).
  Adding a new shader file requires re-running the build (the glob is
  `CONFIGURE_DEPENDS`, so no manual reconfigure needed). There is no runtime
  GLSL compilation.
- Asset paths passed to the engine (`loadModel`, `registerShader`) are relative
  to `build/assets/` unless absolute. Put `.obj` files in `assets/models/` and
  note they are NOT auto-copied to the build dir — either add a CMake copy step
  or pass an absolute path.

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
scene().forEach<T>([](vke::Entity& e, T& c){ ... });   // iterate all entities with component T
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
  degrees — e.g. a flashlight), with `color` and `intensity`. **Max 8 lights
  are uploaded per frame**; extras are silently dropped.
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
  baked to follow their joint; base-color textures are baked to vertex colors
  (same as static .glb loads — flat-colored low-poly assets look right,
  detailed textures won't).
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
`projects/shooter/shaders/level.frag`. Budget: 64 textures in use at a time;
texture and uvScale are not replicated. Scenes store `texturePath` and uvScale, so
set `texturePath` along with `texture` if the scene will be saved.

## Input, physics and audio

```cpp
input().axis("move_x");            // -1..1; also held / pressed / released("jump")
input().setActions({{"dash", {"LeftShift", "PadB"}, {}}});   // Input::bindings() lists the names

auto& body = e.add<vke::RigidBodyComponent>();   // velocity, mass, gravityScale, damping, kinematic, grounded
auto& box = e.add<vke::ColliderComponent>();     // Box/Sphere, size, radius, offset, trigger, friction, bounciness

audio().play("assets/hit.wav", 0.8f);            // once
e.add<vke::AudioSourceComponent>().clip = "assets/music.mp3";  // loop, volume, pitch, spatial, range
```

- `GameRuntime` runs a frame: as many fixed steps of 1/60 s as time allows
  (`onFixedUpdate`, then `Physics::step`, then contact callbacks), then
  `onUpdate`, with bodies drawn between their last two positions. The editor's
  Play and `vke-player` both use it. Compiled games own a `GameRuntime` or call
  `physics().step(scene(), dt)` with a constant dt and read `physics().events()`.
- Set `velocity` in fixed steps. Writing a body's position teleports it.
- **Bodies translate but never rotate by themselves.** Rotated colliders
  (ramps) work. There are no mesh or capsule colliders and no joints.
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

## Conventions (get these right)

- **Y-up, right-handed, forward = −Z** (camera at +Z looking at origin has rotation {0,0,0}).
- Rotation order: yaw (Y) → pitch (X) → roll (Z); all degrees.
- Units are arbitrary but primitives are unit-sized (cube edge 1, sphere diameter 1, plane 1×1 in XZ).
- `dt` in `onUpdate` is seconds, clamped to 0.1 max.
- FIFO present mode (vsynced) — don't write frame-rate-dependent logic; always scale by `dt`.
- In `RenderMode::OnDemand`, `onUpdate` only runs when an OS event arrives —
  continuous animation requires `Continuous` mode (or call `requestRedraw()` to force frames).

## Custom shaders

1. Create `assets/shaders/foo.vert` + `foo.frag`. **Copy the UBO/push-constant
   declarations from `basic.vert` verbatim** — the engine binds exactly one
   descriptor set (set 0, binding 0: view/proj/camPos/ambient/lights[8]/lightCount)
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

## Post-processing (fullscreen filter)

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
`timeRes` (time, strength, width, height) + `params`. Gotcha: the offscreen
scene pass must stay render-pass *compatible* with the swapchain pass —
identical attachment formats/sample counts **and identical subpass
dependencies** (see the NOTE in Swapchain::createRenderPass) — because all
scene pipelines are built against the swapchain pass but recorded in it.

## Multiplayer (peer-to-peer)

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

## Editor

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
- Rendering is forward, opaque-only: no alpha blending pipeline, no shadows.
  Albedo alpha < 1 will not blend.
- Back-face culling is OFF (`Pipeline.cpp`, `VK_CULL_MODE_NONE`) so any OBJ
  renders; enable `VK_CULL_MODE_BACK_BIT` for perf on closed meshes.
- One light type quirk: a directional light's transform position is irrelevant
  but still shown in the editor.
- `Entity::name` is not unique; `findByName` returns the first match.

## The editor app (vke-editor)

`./build/vke-editor [projectDir]` is a standalone Unity-style editor. A
*project* is a folder anywhere on disk:

```
project.json        # { "name", "dimension": "2D"|"3D", "mainScene": "scenes/main.scene",
                    #   "shaders"?: [{name, vert, frag}], "postProcess"?: {vert, frag, strength, params},
                    #   "gravity"?: [x, y, z], "window"?: {width, height, fullscreen},
                    #   "input"?: { "jump": ["Space", "PadA"], "move_x": {"positive": [...], "negative": [...]} } }
scenes/*.scene      # JSON scenes (vke::SceneSerializer format, version 2; version 1 is migrated on load)
prefabs/*.prefab    # the same format with exactly one top-level entity
scripts/*.cpp       # hot-reloaded C++ scripts (compiled to .vke/scripts.so)
assets/             # models etc.; relative paths resolve here first (Renderer3D::setAssetRoot)
.vke/               # script builds and recovery copies, gitignored
build/              # packaged games, gitignored
```

- **Prefabs**: a scene stores an instance as `{"id", "prefab", "overrides",
  "removed"}`, only what differs from the file. `SceneSerializer` has
  `createPrefab`, `instantiate`, `overrides`, `revert`, `apply` and `unpack`.
  Limits: a prefab cannot contain other prefabs, the members of an instance
  cannot be reparented before **Unpack**, and **Apply all** leaves out children
  that were added in the scene.
- **References** between files are paths relative to the project. Renaming or
  moving files in the Project panel updates every scene, prefab, `project.json`
  and the undo history (`vke/Assets.hpp`). Paths inside `.cpp` files are only
  reported in the Console. A missing file never drops the reference.
- **Saving** replaces files atomically. Unsaved edits are mirrored to
  `.vke/recovery/` and offered the next time the scene opens.

- File > New Project offers **templates** — Empty, Basic 2D, Pickup Game (2D
  platformer using bodies, triggers, a prefab, input actions and sound), Basic 3D
  (spinning cube + Rotator), Portal Gun, First Person (WASD + mouse-look PlayerController), Multiplayer
  (PIN host/join + synced player cubes via NetPlayer). Each is a folder in
  `editor/templates/<t>/` holding a `template.json` manifest
  (`{"title","description","order"}`) plus the project files; scaffolding
  copies everything, substitutes `{{NAME}}` and renames `gitignore` →
  `.gitignore`. Drop in a new folder to add a template — no code changes.
- File > New/Open Project; Ctrl+S saves the scene; the editor flies its own
  `__EditorCamera` (excluded from saves, names starting `__` are hidden in the
  Hierarchy).
- **Project panel** (Unity-style asset browser docked at the bottom; toggle
  via File > Project Panel): folder tree on the left, icon grid of the current
  folder on the right, with search and an icon-size slider (small sizes switch
  to a list). Double-click opens — `.scene` files load in the editor (after a
  save/discard prompt; Ctrl+S then saves to *that* file, not `mainScene`),
  anything else opens via `xdg-open`. Right-click for Create (Folder /
  C++ Script / Scene), Rename (F2), Delete (Del), Show in File Manager, and
  "Add to Scene". Files can be dragged into the scene, onto Inspector fields and
  into other folders. Creating, renaming or deleting
  anything under `scripts/` triggers an automatic script reload. The panel
  rescans the disk every frame, so external file changes show up immediately
  (implementation: `editor/src/AssetBrowser.*`).
- **Play/Stop**: Play serializes the scene to an in-memory snapshot, hides the
  panels, enables the project post-process and runs scripts; Stop (or Esc)
  restores the snapshot exactly. Scripts never run in Edit mode and post-process
  is Play-only.
  F6 pauses and F7 advances one fixed step. Play waits for a running script build.
- **Scripts**: subclass `vke::Script` (include `<vke/Script.hpp>`, key codes in
  `<vke/Keys.hpp>`; hooks `onStart`, `onFixedUpdate`, `onUpdate`,
  `onCollisionEnter/Exit`, `onTriggerEnter/Exit`, `onTeleport`, `onDestroy`; helpers `input()`,
  `physics()`, `audio()`, `body()`, `spawn(prefab, position)`, `drawText(...)`, `keyDown`/`mouseButtonDown`/`mousePosition`
  plus `setCursorCaptured(bool)` for mouse look — Stop releases the capture
  automatically), expose inspector/serialized members with
  `VKE_SCRIPT(Class, VKE_PROPERTY(member)...)` (float/int/bool/vec3/string/EntityRef).
  Saving a file recompiles what changed in the background (Ctrl+R forces a
  check), then re-instantiates with property values preserved. If it fails, the
  last working library stays loaded and the Console lists errors that open their
  line on click (`$VKE_SCRIPT_EDITOR`, e.g. `code -g {file}:{line}`, picks the
  program). Multiple scripts per entity live in one
  `vke::ScriptComponent` (vector of slots).
- Mechanics: scripts resolve engine symbols from the editor binary
  (`ENABLE_EXPORTS` + whole-archive in `editor/CMakeLists.txt`); mesh
  serialization uses `Mesh::source` ("primitive:cube" / "model:path");
  `renderer().setCameraOverride(id)` is how the editor camera renders without
  touching scene data.
- Headless CI check: `./build/vke-editor --compile-test <projectDir>` compiles
  + dlopens the project's scripts and prints `Class: prop(type)...` (exit 1 on
  compile/load failure) — no window/Vulkan needed.
- **Packaging**: File > Package game, or `./build/vke-editor --package
  <projectDir> [outDir]`. The package is `vke-player` renamed, `lib/`, engine
  `assets/` and the project in `game/` without sources. `vke-player` defines its
  own `vke::buildPaths()` so that no path of the build machine ends up in games.
  Bump `VKE_SCRIPT_ABI` whenever `Script.hpp` changes layout.

## Extension points (in rough order of effort)

- **New shading models**: just custom shaders (above) — no C++ needed.
- ~~Textures~~ shipped: see "Materials & textures" above.
- **Custom draw code / extra passes**: between `beginFrame()` and `endFrame()`
  you're inside the main render pass with depth; `renderer().currentCommandBuffer()`,
  `.pipelineLayout()`, `.context()`, `.swapchain()` expose the raw Vulkan handles.
- **Render pass changes** (MSAA, offscreen viewport): `engine/src/vulkan/Swapchain.cpp`
  owns the render pass; pipelines and ImGui init both reference it.
