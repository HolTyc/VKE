#pragma once

#include "vke/vulkan/Context.hpp"

#include <vector>

namespace vke {

// Depth images as seen from the lights, one layer each, and the descriptor
// set (3) that shaders read them through. Renderer3D decides what to draw.
class ShadowMaps {
public:
    // The pass that shadow pipelines are built for.
    static VkRenderPass createPass(const VulkanContext& ctx);

    ShadowMaps(VulkanContext& ctx, VkRenderPass pass, VkDescriptorSetLayout layout, uint32_t size, uint32_t layers);
    ~ShadowMaps();
    ShadowMaps(const ShadowMaps&) = delete;
    ShadowMaps& operator=(const ShadowMaps&) = delete;

    uint32_t size() const { return size_; }
    uint32_t layers() const { return static_cast<uint32_t>(framebuffers_.size()); }
    VkDescriptorSet set() const { return set_; }

    // Starts the pass that draws into a layer. The caller ends it.
    void begin(VkCommandBuffer cmd, uint32_t layer) const;

private:
    VkImageView createView(uint32_t first, uint32_t count, VkImageViewType type) const;

    VulkanContext& ctx_;
    VkRenderPass pass_;
    uint32_t size_;
    VkImage image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView view_ = VK_NULL_HANDLE; // all layers
    std::vector<VkImageView> layerViews_;
    std::vector<VkFramebuffer> framebuffers_;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;
};

} // namespace vke
