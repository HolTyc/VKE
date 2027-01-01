#include "vke/vulkan/Swapchain.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>

namespace vke {

Swapchain::Swapchain(VulkanContext& ctx, VkExtent2D windowExtent) : ctx_(ctx) {
    createSwapchain(windowExtent);
    createImageViews();
    renderPass_ = createScenePass(ctx_, imageFormat_, targetLayout());
    createSceneBuffers();
    createSyncObjects();
}

Swapchain::~Swapchain() {
    destroyImageResources();
    vkDestroyRenderPass(ctx_.device, renderPass_, nullptr);
    destroyPerImageSemaphores();
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        vkDestroySemaphore(ctx_.device, imageAvailable_[i], nullptr);
        vkDestroyFence(ctx_.device, inFlight_[i], nullptr);
    }
}

void Swapchain::destroyImageResources() {
    vkDestroyImageView(ctx_.device, colorView_, nullptr);
    vkDestroyImage(ctx_.device, colorImage_, nullptr);
    vkFreeMemory(ctx_.device, colorMemory_, nullptr);
    vkDestroyImageView(ctx_.device, depthView_, nullptr);
    vkDestroyImage(ctx_.device, depthImage_, nullptr);
    vkFreeMemory(ctx_.device, depthMemory_, nullptr);
    for (auto fb : framebuffers_)
        vkDestroyFramebuffer(ctx_.device, fb, nullptr);
    framebuffers_.clear();
    for (auto view : imageViews_)
        vkDestroyImageView(ctx_.device, view, nullptr);
    imageViews_.clear();
    for (size_t i = 0; i < offscreenMemory_.size(); ++i) {
        vkDestroyImage(ctx_.device, images_[i], nullptr);
        vkFreeMemory(ctx_.device, offscreenMemory_[i], nullptr);
    }
    offscreenMemory_.clear();
    if (swapchain_) vkDestroySwapchainKHR(ctx_.device, swapchain_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
}

void Swapchain::destroyPerImageSemaphores() {
    for (auto sem : renderFinished_)
        vkDestroySemaphore(ctx_.device, sem, nullptr);
    renderFinished_.clear();
}

void Swapchain::recreate(VkExtent2D windowExtent) {
    destroyImageResources();
    createSwapchain(windowExtent);
    createImageViews();
    createSceneBuffers();

    // Image count may have changed; renderFinished is per swapchain image.
    destroyPerImageSemaphores();
    if (!ctx_.surface) return;
    renderFinished_.resize(images_.size());
    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (auto& sem : renderFinished_)
        VK_CHECK(vkCreateSemaphore(ctx_.device, &semInfo, nullptr, &sem));
}

void Swapchain::createSwapchain(VkExtent2D windowExtent) {
    // A frame fence also protects its resolve target. No presentation
    // extension or display server is needed, even for screenshot readback.
    if (!ctx_.surface) {
        extent_ = windowExtent;
        imageFormat_ = VK_FORMAT_B8G8R8A8_UNORM;
        images_.resize(MAX_FRAMES_IN_FLIGHT);
        offscreenMemory_.resize(images_.size());
        for (size_t i = 0; i < images_.size(); ++i)
            ctx_.createImage(extent_.width, extent_.height, imageFormat_, VK_IMAGE_TILING_OPTIMAL,
                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, images_[i], offscreenMemory_[i]);
        return;
    }
    VkSurfaceCapabilitiesKHR caps;
    VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_.physicalDevice, ctx_.surface, &caps));

    uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_.physicalDevice, ctx_.surface, &formatCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_.physicalDevice, ctx_.surface, &formatCount, formats.data());

    // Prefer a UNORM format: the lighting shader applies gamma manually, and
    // ImGui colors render exactly as authored.
    VkSurfaceFormatKHR chosen = formats[0];
    for (const auto& f : formats) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    }
    imageFormat_ = chosen.format;

    // FIFO is always available and vsynced — the right default for both game
    // loops and event-driven apps.
    // VKE_VSYNC=0 is for measuring: frames then never wait for the screen.
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (const char* vsync = std::getenv("VKE_VSYNC"); vsync && *vsync == '0') {
        uint32_t count = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(ctx_.physicalDevice, ctx_.surface, &count, nullptr);
        std::vector<VkPresentModeKHR> modes(count);
        vkGetPhysicalDeviceSurfacePresentModesKHR(ctx_.physicalDevice, ctx_.surface, &count, modes.data());
        for (auto mode : {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR})
            if (std::find(modes.begin(), modes.end(), mode) != modes.end()) presentMode = mode;
    }

    if (caps.currentExtent.width != UINT32_MAX) {
        extent_ = caps.currentExtent;
    } else {
        extent_.width = std::clamp(windowExtent.width,
                                   caps.minImageExtent.width, caps.maxImageExtent.width);
        extent_.height = std::clamp(windowExtent.height,
                                    caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount)
        imageCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = ctx_.surface;
    info.minImageCount = imageCount;
    info.imageFormat = chosen.format;
    info.imageColorSpace = chosen.colorSpace;
    info.imageExtent = extent_;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    // Screenshot support (Renderer3D / $VKE_SCREENSHOT) reads frames back.
    if (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
        info.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = presentMode;
    info.clipped = VK_TRUE;

    uint32_t families[] = {ctx_.graphicsFamily, ctx_.presentFamily};
    if (ctx_.graphicsFamily != ctx_.presentFamily) {
        info.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        info.queueFamilyIndexCount = 2;
        info.pQueueFamilyIndices = families;
    } else {
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    VK_CHECK(vkCreateSwapchainKHR(ctx_.device, &info, nullptr, &swapchain_));

    uint32_t count = 0;
    vkGetSwapchainImagesKHR(ctx_.device, swapchain_, &count, nullptr);
    images_.resize(count);
    vkGetSwapchainImagesKHR(ctx_.device, swapchain_, &count, images_.data());
}

void Swapchain::createImageViews() {
    imageViews_.resize(images_.size());
    for (size_t i = 0; i < images_.size(); ++i)
        imageViews_[i] = ctx_.createImageView(images_[i], imageFormat_, VK_IMAGE_ASPECT_COLOR_BIT);
}

void Swapchain::createSceneBuffers() {
    const VkFormat depthFormat = ctx_.findDepthFormat();
    auto create = [&](VkFormat format, VkImageUsageFlags usage, VkImage& image, VkDeviceMemory& memory) {
        ctx_.createImage(extent_.width, extent_.height, format, VK_IMAGE_TILING_OPTIMAL, usage,
                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, image, memory, 1, SCENE_SAMPLES);
    };
    create(imageFormat_, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, colorImage_, colorMemory_);
    colorView_ = ctx_.createImageView(colorImage_, imageFormat_, VK_IMAGE_ASPECT_COLOR_BIT);
    create(depthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, depthImage_, depthMemory_);
    depthView_ = ctx_.createImageView(depthImage_, depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT);
    for (VkImageView view : imageViews_) framebuffers_.push_back(createFramebuffer(view));
}

VkFramebuffer Swapchain::createFramebuffer(VkImageView target, VkRenderPass pass, VkImageView depth, VkImageView data) const {
    const std::array<VkImageView, 4> attachments = {colorView_, depth ? depth : depthView_, target, data};
    VkFramebufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass = pass ? pass : renderPass_;
    info.attachmentCount = data ? 4 : 3;
    info.pAttachments = attachments.data();
    info.width = extent_.width;
    info.height = extent_.height;
    info.layers = 1;
    VkFramebuffer framebuffer;
    VK_CHECK(vkCreateFramebuffer(ctx_.device, &info, nullptr, &framebuffer));
    return framebuffer;
}

VkRenderPass createScenePass(const VulkanContext& ctx, VkFormat colorFormat, VkImageLayout finalLayout, bool data, bool unusedOutput) {
    std::array<VkAttachmentDescription, 4> attachments{};
    for (auto& a : attachments) {
        a.format = colorFormat;
        a.samples = SCENE_SAMPLES;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        a.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    attachments[1].format = ctx.findDepthFormat();
    attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    attachments[2].samples = VK_SAMPLE_COUNT_1_BIT;
    attachments[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachments[2].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachments[2].finalLayout = finalLayout;

    if (data) {
        attachments[3].format = sceneDataFormat;
        for (int i : {1, 3}) {
            attachments[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            attachments[i].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
    }
    const VkAttachmentReference colors[] = {{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
                                            {data ? 3u : VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}};
    const VkAttachmentReference depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference resolve[] = {{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
                                             {VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED}};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = data || unusedOutput ? 2 : 1;
    subpass.pColorAttachments = colors;
    subpass.pResolveAttachments = resolve;
    subpass.pDepthStencilAttachment = &depth;

    // Passes share the buffers and take turns on one queue. Each waits for
    // the one before, including shaders that still read the image it is about
    // to replace, and leaves its own image ready to be read.
    std::array<VkSubpassDependency, 2> deps{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[0].srcStageMask = deps[0].dstStageMask | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[0].dstAccessMask = deps[0].srcAccessMask | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    if (data) {
        deps[1].srcStageMask |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        deps[1].srcAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    }
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    VkRenderPassCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = data ? 4 : 3;
    info.pAttachments = attachments.data();
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = static_cast<uint32_t>(deps.size());
    info.pDependencies = deps.data();
    VkRenderPass pass;
    VK_CHECK(vkCreateRenderPass(ctx.device, &info, nullptr, &pass));
    return pass;
}

void Swapchain::createSyncObjects() {
    imageAvailable_.resize(MAX_FRAMES_IN_FLIGHT);
    inFlight_.resize(MAX_FRAMES_IN_FLIGHT);
    if (ctx_.surface) renderFinished_.resize(images_.size());

    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        if (ctx_.surface) VK_CHECK(vkCreateSemaphore(ctx_.device, &semInfo, nullptr, &imageAvailable_[i]));
        VK_CHECK(vkCreateFence(ctx_.device, &fenceInfo, nullptr, &inFlight_[i]));
    }
    for (auto& sem : renderFinished_)
        VK_CHECK(vkCreateSemaphore(ctx_.device, &semInfo, nullptr, &sem));
}

VkResult Swapchain::acquireNextImage(uint32_t frameIndex, uint32_t* imageIndex) {
    vkWaitForFences(ctx_.device, 1, &inFlight_[frameIndex], VK_TRUE, UINT64_MAX);
    if (!ctx_.surface) { *imageIndex = frameIndex; return VK_SUCCESS; }
    return vkAcquireNextImageKHR(ctx_.device, swapchain_, UINT64_MAX,
                                 imageAvailable_[frameIndex], VK_NULL_HANDLE, imageIndex);
}

VkResult Swapchain::submitAndPresent(VkCommandBuffer cmd, uint32_t frameIndex, uint32_t imageIndex,
                                     VkCommandBuffer before) {
    vkResetFences(ctx_.device, 1, &inFlight_[frameIndex]);

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = ctx_.surface ? 1 : 0;
    submit.pWaitSemaphores = &imageAvailable_[frameIndex];
    submit.pWaitDstStageMask = &waitStage;
    const VkCommandBuffer commands[] = {before, cmd};
    submit.commandBufferCount = before ? 2 : 1;
    submit.pCommandBuffers = before ? commands : commands + 1;
    submit.signalSemaphoreCount = ctx_.surface ? 1 : 0;
    submit.pSignalSemaphores = ctx_.surface ? &renderFinished_[imageIndex] : nullptr;
    VK_CHECK(vkQueueSubmit(ctx_.graphicsQueue, 1, &submit, inFlight_[frameIndex]));

    if (!ctx_.surface) return VK_SUCCESS;
    VkPresentInfoKHR present{};
    present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &renderFinished_[imageIndex];
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain_;
    present.pImageIndices = &imageIndex;
    const auto start = std::chrono::steady_clock::now();
    const VkResult result = vkQueuePresentKHR(ctx_.presentQueue, &present);
    presentMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
    return result;
}

} // namespace vke
