#pragma once

#include "vke/vulkan/Context.hpp"
#include "vke/vulkan/Pipeline.hpp"
#include "vke/vulkan/Swapchain.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <vector>

namespace vke {

// The GPU side of portals: textures that hold what is seen through them and
// the pipeline that draws the openings. Renderer3D decides what to draw.
//
// Views are drawn before the frame itself, one after another. A texture can be
// reused as soon as the view that needed it has been recorded.
class PortalViews {
public:
    PortalViews(VulkanContext& ctx, const Swapchain& swapchain, VkDescriptorSetLayout texture);
    ~PortalViews();
    PortalViews(const PortalViews&) = delete;
    PortalViews& operator=(const PortalViews&) = delete;

    void clear();       // forgets all textures, the device must be idle
    void begin();       // a new frame: all textures are free again
    int acquire();      // a texture to draw into
    void release(int target) { free_.push_back(target); }
    VkDescriptorSet texture(int target) const { return targets_[target].set; }

    // Starts the pass that draws into a texture. The caller ends it.
    void beginView(VkCommandBuffer cmd, int target, const VkRect2D& area, const glm::vec4& clear);

    const Pipeline& pipeline(VkRenderPass data, VkPipelineLayout layout, bool reversed);

private:
    struct Target {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    static constexpr int maxTargets = 32;

    VulkanContext& ctx_;
    const Swapchain& swapchain_;
    VkRenderPass pass_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout textureLayout_;
    std::unique_ptr<Pipeline> pipelines_[2][2];
    std::vector<Target> targets_;
    std::vector<int> free_;
};

} // namespace vke
