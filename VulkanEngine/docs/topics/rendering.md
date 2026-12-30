# Rendering in 3D

Fields of `scenes/*.scene`. `vke schema meshRenderer` (or `light`, `particles`)
lists them all. Check the result with `vke shot`, or `--view all`.

## Models and materials

```json
{ "id": "b1", "name": "Barrel", "transform": { "position": [2, 0, -3] },
  "meshRenderer": { "mesh": "model:assets/barrel.glb", "material": { "shader": "basic" } } }
```

- A `.glb` brings its own base color and normal textures and any number of
  materials. Keep `albedo` white to see them as they are; other values tint them.
- `material.texture` replaces the textures of the whole model.
- Alpha modes of the file work: MASK cuts holes (also into shadows), BLEND is
  see-through. Metal, roughness, glow and occlusion are ignored. `shininess`
  (1 to 256) and `specular` (0 to 1) set the highlight.
- PNG and JPEG only, no KTX or WebP. Textures always repeat.
- The shader `tiled` lays textures out in world space, for stretched walls.
  `uvScale` is then repeats per unit.

## Light and shadows

```json
{ "id": "a1", "name": "Sun", "transform": { "rotation": [-50, 30, 0] },
  "light": { "type": "directional", "intensity": 1, "shadows": true } }
```

- Shadows are **off** unless a light has `"shadows": true`. They work for the
  first such directional light and for the four nearest such spot lights. Point
  lights cast none.
- Lights shine along the entity's -Z: pitch -90 is straight down.
- An indoor level with a sun needs `"castShadows": false` on its ceiling, or
  everything inside is dark. The same goes for sky domes.
- The gun of a first-person view (`"visibility": "mainView"`) casts no shadow.
  The player's body (`"portalViews"`) does.
- Any number of lights may exist, and each object is lit by the 8 that matter
  most to it. Split a floor under more than 8 lamps into several pieces.
- Ambient light is set from scripts that include `<vke/Renderer3D.hpp>`:
  `renderer().ambientLight = {.2f, .2f, .25f};`

## Transparency and particles

```json
"material": { "albedo": [0.4, 0.8, 1, 0.35], "transparent": true }
```

Alpha counts only with `"transparent": true`. Such objects are drawn from far
to near by their centers, so split long glass walls that cross each other. They
cast no shadow. `particles` are soft dots that face the camera, in world space.
They are emitted while the game plays, and `layer` matters in 2D only.

## Speed

What is out of view is skipped. Copies of a mesh that differ only in pose and
tint are drawn together, so build levels from repeated pieces. `renderer().stats()`
has the `objects` and `draws` of the last frame. For measuring, `VKE_VSYNC=0`
stops waiting for the screen.

## Your own shaders

Put this into `shaders/glow.frag` and list it in `project.json`. `vke build`
compiles it. Materials then use `"shader": "glow"`.

```json
"shaders": [{ "name": "glow", "vert": "shaders/instanced.vert.spv", "frag": "shaders/glow.frag.spv" }]
```

```glsl
#version 450
#extension GL_GOOGLE_include_directive : require
#include "lighting.glsl"
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor; // tint times vertex color
layout(location = 3) in vec2 fragUV;
layout(location = 0) out vec4 outColor;
void main() {
    vec3 N = normalize(fragNormal);
    vec3 albedo = fragColor * texture(albedoTex, fragUV * push.params.z).rgb;
    outColor = vec4(display(shade(albedo, fragWorldPos, N, N) + albedo * 0.3), 1.0);
}
```

- `shade()` applies all lights and shadows, `shadow(light, position, N)` is for
  lighting of your own. Shaders without `lighting.glsl` cast shadows but do not
  receive them.
- With a vertex shader of your own (include `vke.glsl`, use `push.model`), meshes
  are drawn one by one and never skipped, as it may move them anywhere.
- A missing or broken shader file is reported, and `basic` is used instead.
