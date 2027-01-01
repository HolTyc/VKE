#pragma once

#include "Context.hpp"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace vke {

// Compiled shader code. readSpirv throws when the file is missing or is not
// SPIR-V, so that a broken file never reaches the driver.
using Spirv = std::vector<uint32_t>;
Spirv readSpirv(const std::string& path);
VkShaderModule createShaderModule(const VulkanContext& ctx, const Spirv& code);

// Pose and tint of one copy of a mesh.
struct Instance {
    glm::mat4 model{1.0f};
    glm::vec4 tint{1.0f};
};

struct PipelineOptions {
    bool positionOnly = false;
    bool skinned = false;     // a second vertex buffer with SkinVertex (locations 4 and 5)
    bool instanced = false;   // or one with an Instance for each copy (locations 4 to 8)
    bool shadow = false;      // depth only, for a shadow map. The fragment shader may be empty.
    bool transparent = false; // alpha blend over the scene without writing depth
    // Wins against surfaces it touches, and stays whole when the camera is
    // about to pass through it instead of being cut by the near plane.
    bool overlay = false;
    bool dataPass = false;  // second multisampled color attachment
    bool unusedOutput = false; // location 1 routed to VK_ATTACHMENT_UNUSED
    bool reversedDepth = false;
    bool cullBackFaces = false;
    bool writeData = false; // only opaque materials with a location 1 output
};

// A graphics pipeline built from a pair of SPIR-V shader modules.
// Viewport and scissor are dynamic, so pipelines survive window resizes.
class Pipeline {
public:
    Pipeline(const VulkanContext& ctx, VkRenderPass renderPass, VkPipelineLayout layout,
             const Spirv& vert, const Spirv& frag, PipelineOptions options = {});
    ~Pipeline();

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    void bind(VkCommandBuffer cmd) const;

private:
    const VulkanContext& ctx_;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};

} // namespace vke
