#include "PortalViews.hpp"

#include "vke/Core.hpp"
#include "vke/Renderer3D.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace vke {

PortalViews::PortalViews(VulkanContext& ctx, VkRenderPass scenePass, VkPipelineLayout layout,
                         VkDescriptorSetLayout globals, VkDescriptorSetLayout texture, VkFormat colorFormat,
                         VkExtent2D extent)
    : ctx_(ctx), colorFormat_(colorFormat), depthFormat_(ctx.findDepthFormat()), extent_(extent),
      textureLayout_(texture) {
    createPass();
    createDepth();
    pipeline_ = std::make_unique<Pipeline>(ctx_, scenePass, layout, readSpirv(assetPath("shaders/portal.vert.spv")),
                                           readSpirv(assetPath("shaders/portal.frag.spv")),
                                           PipelineOptions{.positionOnly = true, .overlay = true});

    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(ctx_.device, &sampler, nullptr, &sampler_));

    constexpr uint32_t count = maxViews * MAX_FRAMES_IN_FLIGHT;
    const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count},
                                          {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxTargets}};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool.maxSets = count + maxTargets;
    pool.poolSizeCount = 2;
    pool.pPoolSizes = sizes;
    VK_CHECK(vkCreateDescriptorPool(ctx_.device, &pool, nullptr, &pool_));

    const VkDeviceSize align = std::max<VkDeviceSize>(ctx_.properties.limits.minUniformBufferOffsetAlignment, 16);
    block_ = (sizeof(GlobalUBO) + align - 1) / align * align;
    ctx_.createBuffer(block_ * count, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, buffer_, bufferMemory_);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(ctx_.device, bufferMemory_, 0, VK_WHOLE_SIZE, 0, &mapped));
    mapped_ = static_cast<char*>(mapped);

    sets_.resize(count);
    const std::vector<VkDescriptorSetLayout> layouts(count, globals);
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = pool_;
    alloc.descriptorSetCount = count;
    alloc.pSetLayouts = layouts.data();
    VK_CHECK(vkAllocateDescriptorSets(ctx_.device, &alloc, sets_.data()));
    for (uint32_t i = 0; i < count; ++i) {
        const VkDescriptorBufferInfo info{buffer_, block_ * i, sizeof(GlobalUBO)};
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = sets_[i];
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo = &info;
        vkUpdateDescriptorSets(ctx_.device, 1, &write, 0, nullptr);
    }

    commands_.resize(MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo commands{};
    commands.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    commands.commandPool = ctx_.commandPool;
    commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commands.commandBufferCount = static_cast<uint32_t>(commands_.size());
    VK_CHECK(vkAllocateCommandBuffers(ctx_.device, &commands, commands_.data()));
}

PortalViews::~PortalViews() {
    destroyTargets();
    vkFreeCommandBuffers(ctx_.device, ctx_.commandPool, static_cast<uint32_t>(commands_.size()), commands_.data());
    vkDestroyBuffer(ctx_.device, buffer_, nullptr);
    vkFreeMemory(ctx_.device, bufferMemory_, nullptr);
    vkDestroyDescriptorPool(ctx_.device, pool_, nullptr);
    vkDestroySampler(ctx_.device, sampler_, nullptr);
    pipeline_.reset();
    vkDestroyRenderPass(ctx_.device, pass_, nullptr);
}

// Matches the swapchain's pass (see the note in Swapchain::createRenderPass),
// so the scene's pipelines work in both. Leaves the color ready to sample.
void PortalViews::createPass() {
    std::array<VkAttachmentDescription, 2> attachments{};
    attachments[0].format = colorFormat_;
    attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachments[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    attachments[1].format = depthFormat_;
    attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    for (auto& a : attachments) {
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color;
    subpass.pDepthStencilAttachment = &depth;

    std::array<VkSubpassDependency, 2> deps{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = deps[0].dstStageMask =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    VkRenderPassCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = 2;
    info.pAttachments = attachments.data();
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = 2;
    info.pDependencies = deps.data();
    VK_CHECK(vkCreateRenderPass(ctx_.device, &info, nullptr, &pass_));
}

void PortalViews::createDepth() {
    ctx_.createImage(extent_.width, extent_.height, depthFormat_, VK_IMAGE_TILING_OPTIMAL,
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, depth_, depthMemory_);
    depthView_ = ctx_.createImageView(depth_, depthFormat_, VK_IMAGE_ASPECT_DEPTH_BIT);
}

void PortalViews::destroyTargets() {
    for (Target& t : targets_) {
        vkFreeDescriptorSets(ctx_.device, pool_, 1, &t.set);
        vkDestroyFramebuffer(ctx_.device, t.framebuffer, nullptr);
        vkDestroyImageView(ctx_.device, t.view, nullptr);
        vkDestroyImage(ctx_.device, t.image, nullptr);
        vkFreeMemory(ctx_.device, t.memory, nullptr);
    }
    targets_.clear();
    free_.clear();
    vkDestroyImageView(ctx_.device, depthView_, nullptr);
    vkDestroyImage(ctx_.device, depth_, nullptr);
    vkFreeMemory(ctx_.device, depthMemory_, nullptr);
}

void PortalViews::resize(VkExtent2D extent) {
    destroyTargets();
    extent_ = extent;
    createDepth();
}

void PortalViews::begin(uint32_t frame) {
    frame_ = frame;
    views_ = 0;
    recording_ = false;
    free_.clear();
    for (int i = static_cast<int>(targets_.size()); i-- > 0;) free_.push_back(i);
}

VkCommandBuffer PortalViews::end() {
    if (!recording_) return VK_NULL_HANDLE;
    recording_ = false;
    VK_CHECK(vkEndCommandBuffer(commands_[frame_]));
    return commands_[frame_];
}

VkDescriptorSet PortalViews::globals(const GlobalUBO& ubo) {
    if (views_ >= maxViews) return VK_NULL_HANDLE;
    const uint32_t slot = frame_ * maxViews + views_++;
    std::memcpy(mapped_ + block_ * slot, &ubo, sizeof(ubo));
    return sets_[slot];
}

int PortalViews::acquire() {
    if (!free_.empty()) {
        const int target = free_.back();
        free_.pop_back();
        return target;
    }
    Target t;
    ctx_.createImage(extent_.width, extent_.height, colorFormat_, VK_IMAGE_TILING_OPTIMAL,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.image, t.memory);
    t.view = ctx_.createImageView(t.image, colorFormat_, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView views[] = {t.view, depthView_};
    VkFramebufferCreateInfo framebuffer{};
    framebuffer.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    framebuffer.renderPass = pass_;
    framebuffer.attachmentCount = 2;
    framebuffer.pAttachments = views;
    framebuffer.width = extent_.width;
    framebuffer.height = extent_.height;
    framebuffer.layers = 1;
    VK_CHECK(vkCreateFramebuffer(ctx_.device, &framebuffer, nullptr, &t.framebuffer));

    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = pool_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &textureLayout_;
    VK_CHECK(vkAllocateDescriptorSets(ctx_.device, &alloc, &t.set));
    const VkDescriptorImageInfo image{sampler_, t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = t.set;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(ctx_.device, 1, &write, 0, nullptr);
    targets_.push_back(t);
    return static_cast<int>(targets_.size()) - 1;
}

VkCommandBuffer PortalViews::beginView(int target, const VkRect2D& area, const glm::vec4& clear) {
    VkCommandBuffer cmd = commands_[frame_];
    if (!recording_) {
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        VK_CHECK(vkBeginCommandBuffer(cmd, &begin));
        recording_ = true;
    }
    // Wait for whoever used this texture and the shared depth buffer before,
    // the previous frame included.
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(cmd,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
                         1, &barrier, 0, nullptr, 0, nullptr);
    VkClearValue clears[2];
    clears[0].color = {{clear.r, clear.g, clear.b, clear.a}};
    clears[1].depthStencil = {1, 0};
    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = pass_;
    begin.framebuffer = targets_[target].framebuffer;
    begin.renderArea = area;
    begin.clearValueCount = 2;
    begin.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    return cmd;
}

void PortalViews::endView() { vkCmdEndRenderPass(commands_[frame_]); }

} // namespace vke
