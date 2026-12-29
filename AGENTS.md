# AGENTS.md — VKE

Read the file for the part you work on before changing anything there:

- [`VulkanEngine/AGENTS.md`](VulkanEngine/AGENTS.md): engine, editor and games. Covers the API, conventions, builds and known traps.
- [`VulkanEngine/samples/sprite2d/AGENTS.md`](VulkanEngine/samples/sprite2d/AGENTS.md): the standalone 2D sample.
- [`VulkanEngine/docs/Scripting.md`](VulkanEngine/docs/Scripting.md): scripts of editor projects.

Build and test from this folder:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build -j4 --output-on-failure
```

Each `CLAUDE.md` only imports the `AGENTS.md` beside it. Edit `AGENTS.md`.
