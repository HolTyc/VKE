#include "PortalViews.hpp"

#include "vke/Core.hpp"

namespace vke {

PortalViews::PortalViews(VulkanContext& ctx, const Swapchain& swapchain, VkDescriptorSetLayout texture)
    : ctx_(ctx), swapchain_(swapchain),
      pass_(createScenePass(ctx, swapchain.imageFormat(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)),
      textureLayout_(texture) {
    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(ctx_.device, &sampler, nullptr, &sampler_));

    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, maxTargets};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool.maxSets = maxTargets;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    VK_CHECK(vkCreateDescriptorPool(ctx_.device, &pool, nullptr, &pool_));
}

const Pipeline& PortalViews::pipeline(VkRenderPass data, VkPipelineLayout layout, bool reversed) {
    auto& made = pipelines_[bool(data)][reversed];
    if (!made)
        made = std::make_unique<Pipeline>(ctx_, data ? data : pass_, layout, readSpirv(assetPath("shaders/portal.vert.spv")),
            readSpirv(assetPath("shaders/portal.frag.spv")),
            PipelineOptions{.positionOnly = true, .overlay = true, .dataPass = bool(data), .reversedDepth = reversed});
    return *made;
}

PortalViews::~PortalViews() {
    clear();
    vkDestroyDescriptorPool(ctx_.device, pool_, nullptr);
    vkDestroySampler(ctx_.device, sampler_, nullptr);
    for (auto& pair : pipelines_) for (auto& pipeline : pair) pipeline.reset();
    vkDestroyRenderPass(ctx_.device, pass_, nullptr);
}

void PortalViews::clear() {
    for (Target& t : targets_) {
        vkFreeDescriptorSets(ctx_.device, pool_, 1, &t.set);
        vkDestroyFramebuffer(ctx_.device, t.framebuffer, nullptr);
        vkDestroyImageView(ctx_.device, t.view, nullptr);
        vkDestroyImage(ctx_.device, t.image, nullptr);
        vkFreeMemory(ctx_.device, t.memory, nullptr);
    }
    targets_.clear();
    free_.clear();
}

void PortalViews::begin() {
    free_.clear();
    for (int i = static_cast<int>(targets_.size()); i-- > 0;) free_.push_back(i);
}

int PortalViews::acquire() {
    if (!free_.empty()) {
        const int target = free_.back();
        free_.pop_back();
        return target;
    }
    Target t;
    const VkExtent2D extent = swapchain_.extent();
    ctx_.createImage(extent.width, extent.height, swapchain_.imageFormat(), VK_IMAGE_TILING_OPTIMAL,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, t.image, t.memory);
    t.view = ctx_.createImageView(t.image, swapchain_.imageFormat(), VK_IMAGE_ASPECT_COLOR_BIT);
    t.framebuffer = swapchain_.createFramebuffer(t.view);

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

void PortalViews::beginView(VkCommandBuffer cmd, int target, const VkRect2D& area, const glm::vec4& clear) {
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
}

} // namespace vke
