#pragma once

#include "Context.hpp"

#include <string>
#include <vector>

namespace vke {

struct PipelineOptions {
    bool positionOnly = false;
    bool transparent = false; // alpha blend over the scene without writing depth
    // Wins against surfaces it touches, and stays whole when the camera is
    // about to pass through it instead of being cut by the near plane.
    bool overlay = false;
};

// A graphics pipeline built from a pair of SPIR-V shader modules.
// Viewport and scissor are dynamic, so pipelines survive window resizes.
// With skinned = true the vertex input gains a second buffer binding
// (SkinVertex: joint indices + weights, locations 4/5) for skeletal meshes.
class Pipeline {
public:
    Pipeline(VulkanContext& ctx,
             VkRenderPass renderPass,
             VkPipelineLayout layout,
             const std::string& vertSpvPath,
             const std::string& fragSpvPath,
             bool skinned = false, PipelineOptions options = {});
    ~Pipeline();

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    void bind(VkCommandBuffer cmd) const;

private:
    static std::vector<char> readFile(const std::string& path);
    VkShaderModule createShaderModule(const std::vector<char>& code) const;

    VulkanContext& ctx_;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};

} // namespace vke
