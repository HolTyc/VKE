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
- For animated models register it with `"vert": "shaders/skinned.vert", "skinned": true` and the same fragment shader, then use its name in `skinnedMesh`. The tint is in `push.albedo` there.
- With a vertex shader of your own, include `vke.glsl`, start from the engine's `assets/shaders/basic.vert` and place vertices with `push.model`. The tint is then in `push.albedo`. Its meshes are drawn one by one and never skipped, as it may move them anywhere.
- Shaders without the includes can declare set 0, 2 and the push constants themselves as in `basic.vert`. They cast shadows but do not receive them.

## A filter for the whole picture

`shaders/screen.vert`:

```glsl
#version 450
layout(location = 0) out vec2 uv;
void main() { // one triangle that covers the screen
    uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
```

`shaders/screen.frag`:

```glsl
#version 450
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(push_constant) uniform Push {
    vec4 timeRes; // seconds, strength, width, height
    vec4 params;  // as in project.json
    vec4 camera;  // 3D near, far, vertical FOV in degrees, reversed depth (1 or 0)
} push;
void main() {
    vec3 color = texture(scene, uv).rgb;
    float edge = length(uv - 0.5);
    outColor = vec4(color * (1.0 - push.timeRes.y * edge * edge), 1.0);
}
```

Text and UI are drawn on top, without the filter. Scripts that include `<vke/Renderer3D.hpp>` can change `renderer().postProcessStrength` and `postProcessParams` while playing. In 2D and 3D, use **View → Post-process** to preview a loaded filter in the editor. Play uses its own clock and Stop restores the preview.

## Depth and per-face data in 3D

Set `"data": true` inside `postProcess`. In an opaque fragment shader declare
`layout(location = 1) out vec4 outData;` and write, for example, `outData = vec4(normalize(fragNormal), faceID);`.
The four RGBA16F values are yours. Integer IDs through 2048 are exact. Use 0 for background and untagged surfaces.

In the filter enable `GL_GOOGLE_include_directive` and add `#include "surface.glsl"`.
Use `float z;` and `vec4 data = surfaceAt(ivec2(gl_FragCoord.xy), z, push.camera.w > 0.5);` for matching nearest data and depth.
`viewDepth(z, push.camera)` gives forward distance. For eye distance multiply by `length(vec3((2.0*uv-1.0)*vec2(push.timeRes.z/push.timeRes.w,1.0)*tan(radians(push.camera.z)*0.5),1.0))`.
Set 0 bindings 1 and 2 are `sampler2DMS` depth and material data. Binding 0 remains resolved color.
Glass and particles leave the opaque samples alone. Portal openings have no tag.
Try `shaders/tagged.frag` with `shaders/instanced.vert`, then `shaders/surface.vert` and `shaders/surface.frag` as a diagnostic filter. Red shows the material's rounded shininess as an ID, green shows proximity.
