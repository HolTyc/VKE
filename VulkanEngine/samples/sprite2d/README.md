# VulkanEngine standalone 2D sample

For the unified editor and its 2D/3D startup screen, use the
[repository root build](../../../README.md). This sample keeps the original
2D API and builds on its own. Its sprite batch, pipeline, vertex layout and
shaders are shared with the editor and live in the engine tree:
[`engine/src/render/`](../../engine/src/render/) and
[`assets/shaders/`](../../assets/shaders/).

A lightweight 2D game engine / graphical application framework in C++20 on Vulkan,
with a minimal Unity/GameMaker-inspired editor (Dear ImGui, docking).

## Dependencies (Debian/Ubuntu)

```bash
sudo apt update
sudo apt install -y build-essential cmake git \
    libvulkan-dev vulkan-tools vulkan-validationlayers spirv-tools glslang-tools \
    libglfw3-dev libglm-dev
```

(Dear ImGui and stb_image are fetched automatically by CMake.)

## Build & Run

Run these from this folder (`VulkanEngine/samples/sprite2d/`):

```bash
cmake -B build
cmake --build build -j$(nproc)
cd build && ./VulkanEngine        # run from build/ so shaders/ resolves
```

## Layout

```
src/
  core/         Application (engine facade), Window, Input, common utils
  vk/           Vulkan backend: context/device, swapchain, pipeline, texture
  render/       Batched 2D quad renderer + camera (sprite batch and
                pipeline come from ../../engine/src/render/)
  ecs/          Scene registry, Entity handle, components, script base class
  editor/       ImGui layer + editor panels (hierarchy, inspector, engine)
  main.cpp      Demo application
```

## Quick API tour

```cpp
Application app({ .Name = "My Game" });
Entity e = app.GetScene().CreateEntity("Player");
e.Add<SpriteComponent>().Tex = Texture::Create("player.png");
e.Add<NativeScriptComponent>().Bind<MyScript>();   // MyScript : ScriptableEntity
app.Run();
```

- **F1** toggles the editor. The Engine panel switches between a continuous
  game loop and event-driven rendering (redraw only on input — for tools/apps).
- Custom shaders: compile GLSL to SPIR-V, then
  `renderer.SetCustomPipeline(std::make_shared<Pipeline>("my.vert.spv", "my.frag.spv", renderer.GetRenderPass()))`.
  Vertex inputs and the push-constant view-projection matrix must match
  `engine/src/render/SpriteVertex.h`.
- Full control: `app.SetCustomRenderCallback([](VkCommandBuffer cmd){ ... })`
  records raw Vulkan inside the active render pass, after the sprite pass.
