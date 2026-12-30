#pragma once

#include "vke/Renderer3D.hpp"

#include <array>

namespace vke {

// A registered pair of shaders, with a pipeline for each way of drawing it.
// Pipelines are made when they are first needed.
struct Renderer3D::Shader {
    enum Pass { Opaque, Transparent, Shadow, CutoutShadow, passes };

    Spirv vert, frag;
    PipelineOptions options;     // of the vertex data
    bool textures = false;       // reads the material's texture
    bool insideBounds = false;   // does not move vertices out of the mesh's bounds
    std::array<std::unique_ptr<Pipeline>, passes> pipelines;
};

} // namespace vke
