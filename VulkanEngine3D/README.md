# VKE — Lightweight Vulkan 3D Engine

A minimal, high-performance 3D engine and application framework for Linux:
C++20, Vulkan, GLFW, GLM, Dear ImGui, tinyobjloader. Designed as a clean
foundation — no visual scripting, no shader graphs, no timelines.

This repo contains the engine (`engine/`) plus a set of games/apps built on
top of it (`projects/`).

## Setup (Debian/Ubuntu)

```bash
./scripts/setup.sh
```

or manually:

```bash
sudo apt update
sudo apt install -y build-essential cmake git pkg-config \
    libvulkan-dev vulkan-tools vulkan-validationlayers \
    glslang-tools spirv-tools libglfw3-dev libglm-dev
```

Dear ImGui, tinyobjloader and (for the Backrooms) miniaudio are fetched
automatically by CMake (`FetchContent`) — the first configure needs network
access.

## Build & run

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

Every compiled project binary lands directly in `build/`:

```bash
./build/backrooms    # The Backrooms — Level 0
./build/coven        # networked action game
./build/netdemo      # peer-to-peer networking example
./build/shooter      # networked arena shooter
./build/vke-editor projects/first_game
```

Use `-DCMAKE_BUILD_TYPE=Debug` (e.g. configure a separate `build-debug/`
directory) to enable Vulkan validation layers — recommended whenever you're
working on rendering code; validation errors print to stderr prefixed
`[vulkan]`.

```bash
cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug -j$(nproc)
```

`./scripts/build.sh` is the maintained configure/build shortcut. Override
`VKE_BUILD_DIR`, `VKE_BUILD_TYPE`, or `VKE_JOBS` when needed.

## Multiplayer (peer-to-peer)

One player hosts the game on their PC and friends join with a **6-digit PIN**
— on the same network it just works (UDP broadcast discovery, no setup). For
internet play, run the bundled introduction server (`./build/vke-rendezvous`)
on any publicly reachable machine and start the game with
`VKE_RENDEZVOUS=your.server` on both PCs; game traffic still flows directly
between the players. Joining by `ip:port` (port-forwarded host) works with no
server at all. Attach a `vke::NetworkComponent` to an entity and it spawns and
moves on every peer automatically. Try it: `./build/netdemo` on two machines.
Details in `CLAUDE.md`.

## Scripting

VKE editor projects support hot-reloaded C++ scripts in each project's
`scripts/` folder. Scripts attach to entities, expose Inspector properties, read
input, and run in Play mode.

See [docs/Scripting.md](docs/Scripting.md) for the full scripting guide with
examples.

## Lighting and shadows

VKE's core forward renderer supports up to eight directional, point, and spot
lights with range/cone attenuation, Blinn-Phong specular lighting, normal,
specular, albedo, and emissive maps. A double-buffered 2048x2048 depth pass
adds filtered shadows for the first shadow-enabled directional or spot light.
Static and skinned meshes cast and receive shadows by default; all controls,
including distance and bias, are available on the components and in the
Inspector. Point lights remain unshadowed because omnidirectional shadows
require six depth views.

## Projects

Every application is self-contained under `projects/<name>/`; see
[projects/README.md](projects/README.md) for the compiled and editor project
index.

### backrooms — The Backrooms, Level 0

An endless first-person walk through the Backrooms (`projects/backrooms/`),
with procedurally generated levels, flickering lights, a flashlight and
synthesized ambient audio. See `projects/backrooms/README.md` for details.

```bash
./build/backrooms
```

**Controls:** mouse — look · WASD — walk · Shift — hurry · F — flashlight ·
Esc — pause menu (resume / fullscreen toggle / quit) ·
F1 — edit mode (engine editor over the live game; F1 or Esc returns to play)

## Adding a new project

```
projects/mygame/CMakeLists.txt   # just: vke_add_project(mygame)  (+ extra deps if any)
projects/mygame/src/*.cpp        # all sources, globbed recursively
projects/mygame/shaders/*.{vert,frag}   # optional, compiled to build/assets/shaders/mygame/
projects/mygame/assets/          # optional, copied to build/assets/mygame/
```

Then re-run `cmake -S . -B build` once (new project directories need a
reconfigure; new files inside an existing project do not).

## Directory structure

```
.
├── CMakeLists.txt           # repository build entry point
├── assets/shaders/         # engine-owned GLSL
├── cmake/                  # reusable CMake helpers
├── docs/                   # user and scripting guides
├── engine/                 # VKE public headers, implementation, and tests
├── editor/                 # standalone editor and project templates
├── projects/               # one self-contained directory per application
│   ├── README.md           # project index and conventions
│   ├── backrooms/
│   ├── coven/
│   ├── first_game/
│   ├── netdemo/
│   └── shooter/
├── scripts/                # maintained setup/build automation
└── tools/                  # standalone support tools
```

## Quick start (writing a new app)

```cpp
#include <vke/vke.hpp>

class MyApp : public vke::Application {
    using vke::Application::Application;

    void onStart() override {
        auto& cam = scene().createEntity("Camera");
        cam.transform().position = {0, 2, 6};
        cam.add<vke::CameraComponent>();

        auto& sun = scene().createEntity("Sun");
        sun.transform().rotation = {-50, 30, 0};
        sun.add<vke::LightComponent>().type = vke::LightComponent::Type::Directional;

        auto& cube = scene().createEntity("Cube");
        auto& mr = cube.add<vke::MeshRendererComponent>();
        mr.mesh = renderer().primitive(vke::Primitive::Cube);   // or loadModel("models/x.obj")
        mr.material.albedo = {1, 0.4, 0.1, 1};
    }

    void onUpdate(float dt) override { /* game logic */ }
};

int main() {
    vke::AppConfig cfg{.title = "My App", .mode = vke::RenderMode::Continuous};
    MyApp app(cfg);
    app.run();
}
```

For the full engine API, conventions and gotchas (component reference, custom
shaders, post-processing, editor controls, etc.), see `CLAUDE.md`.
