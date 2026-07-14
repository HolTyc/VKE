# CLAUDE.md — VKE (Vulkan 3D Engine)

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
./scripts/build.sh
./build/vke-editor projects/first_game
# Compiled project binaries such as ./build/backrooms also land in build/.
```

- Every application lives in one `projects/<name>/` directory. Compiled games
  are auto-discovered by the root CMakeLists; editor projects are opened by
  `vke-editor`. See `projects/README.md`. To add a compiled game create:
  ```
  projects/mygame/CMakeLists.txt   # just: vke_add_project(mygame)  (+ extra deps if any)
  projects/mygame/src/*.cpp        # all sources, globbed recursively
  projects/mygame/shaders/*.{vert,frag}   # optional, compiled to build/assets/shaders/mygame/
  projects/mygame/assets/          # optional, copied to build/assets/mygame/
  ```
  then re-run `cmake -S . -B build` once (new project dirs need a reconfigure;
  new files inside an existing project do not). Register project shaders as
  `renderer().registerShader("foo", "shaders/mygame/foo.vert.spv", ...)`.
  See `cmake/VkeProject.cmake` for the helper, `projects/netdemo/` for a
  compact engine example, and `projects/backrooms/` for a full game (custom
  shaders, audio dependency, entity pooling, procedural world).
- A Debug build enables Vulkan validation layers. Use
  `VKE_BUILD_DIR=build-debug VKE_BUILD_TYPE=Debug ./scripts/build.sh` whenever
  rendering code changes; errors print to stderr prefixed `[vulkan]`.
- For a compiled-project smoke test run `timeout 5 ./build/netdemo` and check
  that stderr has no `[vulkan]` or exception output.
- **Rendering is verifiable without eyes**: `VKE_SCREENSHOT=/tmp/f.ppm` dumps
  one frame (HUD included) to a PPM after `VKE_SCREENSHOT_FRAME` frames
  (default 90) and logs `[vke] screenshot written`. `VKE_DEBUG=1` prints the
  skinned-draw count every 120 frames.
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

`Scene` is a flat list of `Entity` (no parent/child hierarchy — compose
transforms yourself if you need attachment). Entities are identified by
`uint32_t id()`; **store ids, not pointers**, across frames if entities can be
deleted (`scene().find(id)` returns nullptr after deletion).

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

The five built-in components (`Components.hpp`):
- `Transform` — position/rotation/scale, plus `matrix()`, `forward()`, `right()`, `up()`.
- `MeshRendererComponent` — `shared_ptr<Mesh>` + `Material`, plus
  `castsShadows`/`receivesShadows`. No mesh ⇒ skipped silently.
- `CameraComponent` — `fov` (vertical, degrees), `nearClip`, `farClip`, `primary`.
  The renderer uses the **first entity whose camera has `primary == true`**;
  with no camera you get a fallback view from (4,4,8). Keep camera scale at {1,1,1}.
- `LightComponent` — `Directional` (direction = transform's `forward()`,
  position ignored), `Point` (position used, `range` = falloff radius) or
  `Spot` (position + direction + `range`, cone via `innerAngle`/`outerAngle`
  degrees — e.g. a flashlight), with `color` and `intensity`. **Max 8 lights
  are uploaded per frame**; extras are silently dropped. The first directional
  or spot light with `castsShadows` owns the shadow map; tune
  `shadowDistance`, `shadowBias`, and `shadowNormalBias` on that light.
- `SkinnedMeshRendererComponent` — rigged glTF model + animation playback
  (below). Not replicated by NetworkComponent and not scene-serialized.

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

`renderer().loadTexture(path, settings = {})` (stb_image formats; cached by
path + settings; anisotropic filtering automatic where the GPU has it)
returns a `shared_ptr<Texture>` for the four `Material` texture slots;
`renderer().createTexture(rgba, w, h, settings)` builds one from raw RGBA8
pixels (procedural noise, generated normal maps — not cached, not
serializable). `TextureSettings` is `{srgb, mipmaps, nearest, clamp}` with
color-map defaults; **data maps must be loaded linear**:

```cpp
mr.material.texture     = renderer().loadTexture("t/rock.jpg");                  // albedo (sRGB)
mr.material.normalMap   = renderer().loadTexture("t/rock_n.png", {.srgb=false}); // tangent-space
mr.material.specularMap = renderer().loadTexture("t/rock_s.png", {.srgb=false}); // r scales specular
mr.material.emissiveMap = renderer().loadTexture("t/panel_glow.png");            // x emissive color
mr.material.emissive          = {1, 1, 1};  // REQUIRED for a map to show (default black = off)
mr.material.emissiveIntensity = 2.0f;       // emission ignores lights entirely
mr.material.normalStrength    = 1.0f;       // 0 = flat, >1 exaggerates
mr.material.uvScale           = 4.0f;       // tiles all maps (push params.z)
```

The `"basic"` and `"skinned"` shaders apply all four maps; `"toon"` applies
the emissive color only. Normal mapping needs **no vertex tangents** (the
tangent frame comes from screen-space derivatives) — it works on any mesh
with UVs and safely does nothing on meshes without them. Unset slots bind
neutral 1x1 built-ins, so untextured materials render exactly as before.
Custom shaders opt in per map by declaring any subset of
`layout(set = 2, binding = 0..3) uniform sampler2D` (0 albedo, 1 normal,
2 specular, 3 emissive). For world-space tiling on scaled cube maps see the
box-mapped `projects/shooter/shaders/level.frag`. Texture paths, uvScale and
the emissive/normal parameters are scene-serialized and replicated by
NetworkComponent (paths must exist on every peer, like meshes). Budgets: 128
textures, 256 distinct per-material texture combinations.

## Lighting & shadows

Lighting is forward Blinn-Phong in the core `"basic"`/`"skinned"` shaders:
directional, point, and spot lights share the eight-light UBO; point/spot range
falloff is smooth and spots also fade between their inner and outer cones.
Ambient and emissive terms are not shadowed.

The renderer owns one 2048x2048 comparison depth map per frame in flight. The
first shadow-enabled directional or spot light is rendered into it before the
main pass, with static and skinned depth pipelines, stable camera-fitted
directional projection, depth/normal bias, and 3x3 PCF. Point lights do not
cast shadows (an omnidirectional point shadow needs six depth views).
`MeshRendererComponent` and `SkinnedMeshRendererComponent` expose
`castsShadows`/`receivesShadows`; `renderer().shadowsEnabled` is the
global switch. These settings are in the Inspector, and static mesh/light
settings are scene-serialized.

`Application::run` uses `renderer.beginFrame(scene)`, which prepares the
shadow map and then opens the normal scene pass before returning. Manual
renderer users should use that overload too. The legacy no-argument
`beginFrame()` still opens the main pass immediately and therefore renders
current lighting without preparing shadows.

Custom fragment shaders opt into the result by mirroring the trailing
`shadowViewProj`/`shadowParams` members in `GlobalUBO`, declaring
`layout(set=0,binding=1) uniform sampler2DShadow`, and applying the comparison
to direct light only. Copy `shadowVisibility()` from `basic.frag`. Shaders
that do not declare binding 1 continue to work and simply remain unshadowed.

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
   declarations from `basic.*` verbatim** — set 0 binding 0 contains
   view/proj/camPos/ambient/lights[8]/lightCount plus shadowViewProj/shadowParams;
   set 0 binding 1 is the comparison shadow sampler. The engine also pushes
   112 bytes (model mat4, albedo vec4, params vec4 where x = shininess,
   y = specular, z = uv scale, w = receive shadows, and emissive vec4 where
   rgb = emissive color x intensity, w = normal strength). Declaring only a prefix
   of the push block (e.g. stopping after `params`, as pre-emissive shaders
   do) is valid. Vertex inputs: location 0 pos, 1 normal, 2 color, 3 uv.
   Declare any subset of `set = 2, binding = 0..3` sampler2Ds to read the
   material maps (0 albedo, 1 normal, 2 specular, 3 emissive — always bound;
   neutral 1x1s when unset).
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
- The spawn message carries name + `Mesh::source` + the full material
  (including texture paths — but not procedural `createTexture` textures), so
  replicas load the same primitive/model/maps — asset paths must exist on
  every peer (same build). Set mesh & material *before*
  `add<NetworkComponent>()`.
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
built-in component, add/remove components, switch material shader, assign
material texture maps by asset path — Enter loads, `x` clears), Stats
overlay. **RMB-hold + WASD/QE** (Shift = fast) flies the primary camera. Editor
panels and your `onGui()` windows coexist. The editor edits live state only —
there is no save/load; "authoring" a scene means writing `onStart()` code.

## Gotchas

- Call `renderer().waitIdle()` before destroying entities/meshes that may have
  been drawn in the last 2 frames (the editor's delete button already does this).
- `Mesh` is non-copyable and GPU-owned; share via the `shared_ptr` you got from
  `primitive()`/`loadModel()`. Meshes must be destroyed before the Renderer3D
  (automatic if they only live in the Scene).
- Push-constant range is exactly `sizeof(PushData)` = 112 bytes. A shader may
  declare a *prefix* of the block (old 96-byte shaders still work), but never
  more than `PushData`; if you grow `PushData` (Renderer3D.hpp) keep it ≤ 128
  bytes (the guaranteed Vulkan minimum) and update `basic.*`/`skinned.vert`.
- The GLSL `Light` struct (4 vec4s: position/color/direction/cone) must match
  `GpuLight` (Renderer3D.hpp) in **every** shader, same as `GlobalUBO`.
- Same for `GlobalUBO` — it is std140; vec4-align any new fields and mirror the
  GLSL struct in all shaders (`basic.*` and `toon.*` included).
- Rendering is forward and opaque-only: albedo alpha < 1 will not blend.
  One directional or spot light casts shadows; point-light cubemap shadows
  and cascaded directional shadows are not implemented.
- Back-face culling is OFF (`Pipeline.cpp`, `VK_CULL_MODE_NONE`) so any OBJ
  renders; enable `VK_CULL_MODE_BACK_BIT` for perf on closed meshes.
- One light type quirk: a directional light's transform position is irrelevant
  but still shown in the editor.
- `Entity::name` is not unique; `findByName` returns the first match.

## The editor app (vke-editor)

`./build/vke-editor [projectDir]` is a standalone Unity-style editor. A
*project* is a folder anywhere on disk:

```
project.json        # { "name", "mainScene": "scenes/main.scene",
                    #   "shaders"?: [{name, vert, frag}], "postProcess"?: {vert, frag, strength, params} }
scenes/*.scene      # JSON scenes (vke::SceneSerializer format)
scripts/*.cpp       # hot-reloaded C++ scripts (compiled to .vke/scripts.so)
assets/             # models etc.; relative paths resolve here first (Renderer3D::setAssetRoot)
.vke/               # build artifacts, gitignored
```

- File > New Project offers **templates** — Empty, Basic 3D (spinning cube +
  Rotator), First Person (WASD + mouse-look PlayerController), Multiplayer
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
  "Add to Scene" on `.obj`/`.glb` models. Creating, renaming or deleting
  anything under `scripts/` triggers an automatic script reload. The panel
  rescans the disk every frame, so external file changes show up immediately
  (implementation: `editor/src/AssetBrowser.*`).
- **Play/Stop**: Play serializes the scene to an in-memory snapshot, hides the
  panels, enables the project post-process and runs scripts; Stop (or Esc)
  restores the snapshot exactly. Scripts never run in Edit mode and post-process
  is Play-only.
- **Scripts**: subclass `vke::Script` (include `<vke/Script.hpp>`, key codes in
  `<vke/Keys.hpp>`; input helpers `keyDown`/`mouseButtonDown`/`mousePosition`
  plus `setCursorCaptured(bool)` for mouse look — Stop releases the capture
  automatically), expose inspector/serialized members with
  `VKE_SCRIPT(Class, VKE_PROPERTY(member)...)` (float/int/bool/vec3/string).
  "Reload Scripts" (Ctrl+R) recompiles `scripts/*.cpp` with g++, dlopens the
  result and re-instantiates with property values preserved; compile errors go
  to the Console panel. Multiple scripts per entity live in one
  `vke::ScriptComponent` (vector of slots).
- Mechanics: scripts resolve engine symbols from the editor binary
  (`ENABLE_EXPORTS` + whole-archive in `editor/CMakeLists.txt`); mesh
  serialization uses `Mesh::source` ("primitive:cube" / "model:path");
  `renderer().setCameraOverride(id)` is how the editor camera renders without
  touching scene data.
- Headless CI check: `./build/vke-editor --compile-test <projectDir>` compiles
  + dlopens the project's scripts and prints `Class: prop(type)...` (exit 1 on
  compile/load failure) — no window/Vulkan needed.

## Extension points (in rough order of effort)

- **New shading models**: just custom shaders (above) — no C++ needed.
- ~~Textures~~ shipped: see "Materials & textures" above.
- **Custom draw code / extra passes**: between `beginFrame()` and `endFrame()`
  you're inside the main render pass with depth; `renderer().currentCommandBuffer()`,
  `.pipelineLayout()`, `.context()`, `.swapchain()` expose the raw Vulkan handles.
- **Render pass changes** (MSAA, offscreen viewport): `engine/src/vulkan/Swapchain.cpp`
  owns the render pass; pipelines and ImGui init both reference it.
