Your own GLSL shaders for 3D materials, and one filter for the whole picture.

```json
"shaders": [{"name": "glow", "vert": "shaders/glow.vert", "frag": "shaders/glow.frag"}],
"postProcess": {"vert": "shaders/screen.vert", "frag": "shaders/screen.frag", "strength": 0.5, "params": [0, 0, 0, 0]}
```

Use it with `"material": {"shader": "glow"}`. `vke build` compiles `.vert` and `.frag` files and reports errors with line numbers. The editor reloads them when they change.

Start from the engine's `assets/shaders/basic.vert` and `basic.frag` and keep their `layout` declarations exactly:

- set 0, binding 0: camera, ambient light and lights. set 2, binding 0: `sampler2D` with the material's texture, white without one.
- Push constants: `mat4 model`, `vec4 albedo`, `vec4 params` (x shininess, y specular, z texture scale).
- Vertex inputs: 0 position, 1 normal, 2 color, 3 texture coordinates.
- Write the final color with `pow(color, vec3(1.0 / 2.2))`.

A post-process shader draws one triangle without vertex data and reads the finished picture from set 0, binding 0.
