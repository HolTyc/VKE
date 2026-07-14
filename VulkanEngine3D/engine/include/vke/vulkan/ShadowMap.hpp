#pragma once

#include "Context.hpp"

#include <cstdint>
#include <vector>

namespace vke {

// One depth-only shadow target per frame in flight. The image finishes each
// pass in a read-only layout and is sampled by the forward lighting pass.
class ShadowMap {
public:
    static constexpr uint32_t DEFAULT_RESOLUTION = 2048;

    explicit ShadowMap(VulkanContext& ctx,
                       uint32_t resolution = DEFAULT_RESOLUTION);
    ~ShadowMap();

    ShadowMap(const ShadowMap&) = delete;
    ShadowMap& operator=(const ShadowMap&) = delete;

    VkRenderPass renderPass() const { return renderPass_; }
    VkFramebuffer framebuffer(uint32_t frameIndex) const {
        return framebuffers_[frameIndex];
    }
    VkImageView view(uint32_t frameIndex) const { return views_[frameIndex]; }
    VkSampler sampler() const { return sampler_; }
    uint32_t resolution() const { return resolution_; }

private:
    void createRenderPass();
    void createImages();
    void transitionImagesToReadOnly();
    void createSampler();

    VulkanContext& ctx_;
    uint32_t resolution_ = DEFAULT_RESOLUTION;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    bool linearFiltering_ = false;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    std::vector<VkImage> images_;
    std::vector<VkDeviceMemory> memory_;
    std::vector<VkImageView> views_;
    std::vector<VkFramebuffer> framebuffers_;
};

} // namespace vke
