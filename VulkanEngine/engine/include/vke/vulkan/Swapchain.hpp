#pragma once

#include "Context.hpp"

#include <vector>

namespace vke {

// The pass that everything in a scene is drawn in: multisampled color and
// depth, resolved into an image that ends up in `finalLayout`. Pipelines work
// across final layouts with the same attachment count.
VkRenderPass createScenePass(const VulkanContext& ctx, VkFormat colorFormat, VkImageLayout finalLayout,
                             bool data = false, bool unusedOutput = false);
inline constexpr VkFormat sceneDataFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

// Swapchain + depth buffer + render pass + framebuffers + frame synchronization.
// The render pass is created once and survives swapchain recreation (recreated
// swapchains use an identical, therefore compatible, attachment layout).
class Swapchain {
public:
    Swapchain(VulkanContext& ctx, VkExtent2D windowExtent);
    ~Swapchain();

    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;

    // Caller must ensure the device is idle before recreating.
    void recreate(VkExtent2D windowExtent);

    // Waits for the frame's fence and acquires the next swapchain image.
    VkResult acquireNextImage(uint32_t frameIndex, uint32_t* imageIndex);

    // Submits the command buffer and presents the image.
    VkResult submitAndPresent(VkCommandBuffer cmd, uint32_t frameIndex, uint32_t imageIndex,
                              VkCommandBuffer before = VK_NULL_HANDLE); // `before` runs first
    float presentMs() const { return presentMs_; } // how long the last one took, mostly waiting

    VkRenderPass  renderPass() const { return renderPass_; }
    VkFramebuffer framebuffer(uint32_t imageIndex) const { return framebuffers_[imageIndex]; }
    // A framebuffer that ends up in another image of the same size and format.
    // All of them share the multisampled buffers, as passes run one by one.
    VkFramebuffer createFramebuffer(VkImageView target, VkRenderPass pass = VK_NULL_HANDLE,
                                    VkImageView depth = VK_NULL_HANDLE, VkImageView data = VK_NULL_HANDLE) const;
    VkExtent2D    extent() const { return extent_; }
    VkImageLayout targetLayout() const {
        return ctx_.surface ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    VkFormat      imageFormat() const { return imageFormat_; }
    uint32_t      imageCount() const { return static_cast<uint32_t>(images_.size()); }
    VkImage       image(uint32_t index) const { return images_[index]; }
    float aspectRatio() const {
        return static_cast<float>(extent_.width) / static_cast<float>(extent_.height);
    }

private:
    void createSwapchain(VkExtent2D windowExtent);
    void createImageViews();
    void createSceneBuffers();
    void createSyncObjects();
    void destroyImageResources();
    void destroyPerImageSemaphores();

    VulkanContext& ctx_;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat   imageFormat_ = VK_FORMAT_UNDEFINED;
    float      presentMs_ = 0;
    VkExtent2D extent_{};

    std::vector<VkImage>     images_;
    std::vector<VkDeviceMemory> offscreenMemory_;
    std::vector<VkImageView> imageViews_;

    VkImage        colorImage_  = VK_NULL_HANDLE; // multisampled, like the depth
    VkDeviceMemory colorMemory_ = VK_NULL_HANDLE;
    VkImageView    colorView_   = VK_NULL_HANDLE;
    VkImage        depthImage_  = VK_NULL_HANDLE;
    VkDeviceMemory depthMemory_ = VK_NULL_HANDLE;
    VkImageView    depthView_   = VK_NULL_HANDLE;

    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers_;

    std::vector<VkSemaphore> imageAvailable_; // per frame in flight
    std::vector<VkSemaphore> renderFinished_; // per swapchain image
    std::vector<VkFence>     inFlight_;       // per frame in flight
};

} // namespace vke
