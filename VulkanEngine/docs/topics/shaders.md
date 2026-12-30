Your own GLSL shaders for 3D materials, and one filter for the whole picture.

```json
"shaders": [{"name": "glow", "vert": "shaders/instanced.vert", "frag": "shaders/glow.frag"}],
"postProcess": {"vert": "shaders/screen.vert", "frag": "shaders/screen.frag", "strength": 0.5, "params": [0, 0, 0, 0]}
```

Use it with `"material": {"shader": "glow"}`. `vke build` compiles `.vert` and `.frag` files and reports errors with line numbers. The editor reloads them when they change. A missing or broken shader is reported, and `basic` is used instead.

`shaders/glow.frag`, with all lights and shadows:

```glsl
#version 450
#extension GL_GOOGLE_include_directive : require
#include "lighting.glsl"
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor; // the material's tint times the vertex color
layout(location = 3) in vec2 fragUV;
layout(location = 0) out vec4 outColor;
void main() {
    vec3 N = normalize(fragNormal);
    vec3 albedo = fragColor * texture(albedoTex, fragUV * push.params.z).rgb;
    outColor = vec4(display(shade(albedo, fragWorldPos, N, N) + albedo * 0.3), push.albedo.a);
}
```

- `lighting.glsl` has `albedoTex`, `shade()`, `shadow(light, position, N)` for lighting of your own, and `display()`, which every final color needs.
- `push.params` is shininess, specular, texture scale and the alpha below which pixels are cut out. `ubo` has `view`, `proj`, `camPos`, `ambient`, `lights` and `lightCount`.
- `shaders/instanced.vert` is the engine's vertex shader, which draws copies of a mesh together.
- With a vertex shader of your own, include `vke.glsl`, start from the engine's `assets/shaders/basic.vert` and place vertices with `push.model`. The tint is then in `push.albedo`. Its meshes are drawn one by one and never skipped, as it may move them anywhere.
- Shaders without the includes can declare set 0, 2 and the push constants themselves as in `basic.vert`. They cast shadows but do not receive them.

A post-process shader draws one triangle without vertex data and reads the finished picture from set 0, binding 0.
