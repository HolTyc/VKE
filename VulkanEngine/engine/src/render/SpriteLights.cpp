#include "SpriteLights.hpp"

#include "vke/vulkan/Pipeline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace vke {
namespace {

constexpr VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT; // lights add up to more than 1

struct Push { // as in light2d.vert
    glm::mat4 viewProjection;
    glm::vec4 light, color, cone;
};
static_assert(sizeof(Push) <= 128, "More push constants than every driver has");

} // namespace

SpriteLights::SpriteLights(VulkanContext& ctx, VkDescriptorSetLayout textureLayout) : ctx_(ctx) {
    createPass();
    createPipelines();

    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(ctx_.device, &sampler, nullptr, &sampler_));

    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = 1;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &poolSize;
    VK_CHECK(vkCreateDescriptorPool(ctx_.device, &pool, nullptr, &pool_));
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = pool_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &textureLayout;
    VK_CHECK(vkAllocateDescriptorSets(ctx_.device, &alloc, &set_));
}

SpriteLights::~SpriteLights() {
    destroyTarget();
    for (Vertices& v : vertices_) {
        vkDestroyBuffer(ctx_.device, v.buffer, nullptr);
        vkFreeMemory(ctx_.device, v.memory, nullptr);
    }
    vkDestroyDescriptorPool(ctx_.device, pool_, nullptr);
    vkDestroySampler(ctx_.device, sampler_, nullptr);
    vkDestroyPipeline(ctx_.device, mask_, nullptr);
    vkDestroyPipeline(ctx_.device, light_, nullptr);
    vkDestroyPipelineLayout(ctx_.device, layout_, nullptr);
    vkDestroyRenderPass(ctx_.device, pass_, nullptr);
}

void SpriteLights::createPass() {
    std::array<VkAttachmentDescription, 2> attachments{};
    for (auto& a : attachments) {
        a.format = format;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    attachments[0].samples = SCENE_SAMPLES;
    attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
    attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachments[1].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference resolve{1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color;
    subpass.pResolveAttachments = &resolve;
    // The previous frame may still read the texture. This one reads it later.
    std::array<VkSubpassDependency, 2> deps{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    info.attachmentCount = static_cast<uint32_t>(attachments.size());
    info.pAttachments = attachments.data();
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = static_cast<uint32_t>(deps.size());
    info.pDependencies = deps.data();
    VK_CHECK(vkCreateRenderPass(ctx_.device, &info, nullptr, &pass_));
}

void SpriteLights::createPipelines() {
    const VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &range;
    VK_CHECK(vkCreatePipelineLayout(ctx_.device, &layout, nullptr, &layout_));

    VkPipelineShaderStageCreateInfo stages[2]{};
    const char* files[] = {"shaders/light2d.vert.spv", "shaders/light2d.frag.spv"};
    for (int i = 0; i < 2; ++i) {
        stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
        stages[i].module = createShaderModule(ctx_, readSpirv(assetPath(files[i])));
        stages[i].pName = "main";
    }
    const VkVertexInputBindingDescription binding{0, sizeof(glm::vec3), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attribute{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};
    VkPipelineVertexInputStateCreateInfo input{};
    input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    input.vertexBindingDescriptionCount = input.vertexAttributeDescriptionCount = 1;
    input.pVertexBindingDescriptions = &binding;
    input.pVertexAttributeDescriptions = &attribute;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = SCENE_SAMPLES;
    VkPipelineColorBlendAttachmentState blends[2]{};
    blends[0].colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
    blends[1].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    blends[1].blendEnable = VK_TRUE;
    blends[1].srcColorBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
    blends[1].dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blends[1].colorBlendOp = VK_BLEND_OP_ADD;
    blends[1].srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    blends[1].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blends[1].alphaBlendOp = VK_BLEND_OP_ADD;
    const VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = states;
    for (int i = 0; i < 2; ++i) {
        VkPipelineColorBlendStateCreateInfo blend{};
        blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blend.attachmentCount = 1;
        blend.pAttachments = &blends[i];
        VkGraphicsPipelineCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &multisample;
        info.pColorBlendState = &blend;
        info.pDynamicState = &dynamic;
        info.layout = layout_;
        info.renderPass = pass_;
        VK_CHECK(vkCreateGraphicsPipelines(ctx_.device, VK_NULL_HANDLE, 1, &info, nullptr, i ? &light_ : &mask_));
    }
    for (const auto& stage : stages) vkDestroyShaderModule(ctx_.device, stage.module, nullptr);
}

void SpriteLights::createTarget(VkExtent2D size) {
    size_ = size;
    ctx_.createImage(size.width, size.height, format, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, colorImage_, colorMemory_, 1, SCENE_SAMPLES);
    colorView_ = ctx_.createImageView(colorImage_, format, VK_IMAGE_ASPECT_COLOR_BIT);
    ctx_.createImage(size.width, size.height, format, VK_IMAGE_TILING_OPTIMAL,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, image_, memory_);
    view_ = ctx_.createImageView(image_, format, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageView views[] = {colorView_, view_};
    VkFramebufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    info.renderPass = pass_;
    info.attachmentCount = 2;
    info.pAttachments = views;
    info.width = size.width;
    info.height = size.height;
    info.layers = 1;
    VK_CHECK(vkCreateFramebuffer(ctx_.device, &info, nullptr, &framebuffer_));

    const VkDescriptorImageInfo image{sampler_, view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set_;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(ctx_.device, 1, &write, 0, nullptr);
}

void SpriteLights::destroyTarget() {
    vkDestroyFramebuffer(ctx_.device, framebuffer_, nullptr);
    vkDestroyImageView(ctx_.device, colorView_, nullptr);
    vkDestroyImage(ctx_.device, colorImage_, nullptr);
    vkFreeMemory(ctx_.device, colorMemory_, nullptr);
    vkDestroyImageView(ctx_.device, view_, nullptr);
    vkDestroyImage(ctx_.device, image_, nullptr);
    vkFreeMemory(ctx_.device, memory_, nullptr);
}

uint32_t SpriteLights::draw(VkCommandBuffer cmd, uint32_t frame, VkExtent2D screen, VkRect2D area, const glm::mat4& viewProjection,
                            const glm::vec3& ambient, const std::vector<SpriteLight>& lights) {
    const VkExtent2D size{(screen.width + 1) / 2, (screen.height + 1) / 2};
    if (size.width != size_.width || size.height != size_.height) {
        ctx_.waitIdle();
        destroyTarget();
        createTarget(size);
    }
    // A square around each light, followed by its shadows.
    size_t count = 0;
    for (const SpriteLight& light : lights) count += 6 + light.shadows.size();
    Vertices& vertices = vertices_[frame]; // the GPU is done with this frame's last ones
    if (count > vertices.capacity) {
        vkDestroyBuffer(ctx_.device, vertices.buffer, nullptr);
        vkFreeMemory(ctx_.device, vertices.memory, nullptr);
        vertices.capacity = std::max<size_t>(count * 2, 4096);
        ctx_.createBuffer(vertices.capacity * sizeof(glm::vec3), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, vertices.buffer, vertices.memory);
        void* mapped = nullptr;
        VK_CHECK(vkMapMemory(ctx_.device, vertices.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
        vertices.mapped = static_cast<glm::vec3*>(mapped);
    }

    VkClearValue clears[2]{};
    clears[0].color = {{ambient.r, ambient.g, ambient.b, 1}};
    VkRenderPassBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    begin.renderPass = pass_;
    begin.framebuffer = framebuffer_;
    begin.renderArea.extent = size_;
    begin.clearValueCount = 2;
    begin.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport{area.offset.x * .5f, area.offset.y * .5f, area.extent.width * .5f, area.extent.height * .5f, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    if (count) {
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &vertices.buffer, &offset);
    }
    uint32_t first = 0, triangles = 0;
    for (const SpriteLight& light : lights) {
        const glm::vec2 lo = light.position - light.range, hi = light.position + light.range;
        const std::array<glm::vec3, 6> square{{{lo, 1}, {hi.x, lo.y, 1}, {hi, 1}, {lo, 1}, {hi, 1}, {lo.x, hi.y, 1}}};
        std::copy(square.begin(), square.end(), vertices.mapped + first);
        std::copy(light.shadows.begin(), light.shadows.end(), vertices.mapped + first + 6);

        // Shadows have no end, so draw them only as far as the light goes.
        const auto pixel = [&](const glm::vec2& at) {
            const glm::vec4 p = viewProjection * glm::vec4(at, 0, 1);
            return (glm::vec2(p) * .5f + .5f) * glm::vec2(viewport.width, viewport.height) + glm::vec2(viewport.x, viewport.y);
        };
        const glm::vec2 a = pixel(lo), b = pixel(hi), limit(size_.width, size_.height);
        const glm::ivec2 from = glm::clamp(glm::floor(glm::min(a, b)), glm::vec2(0), limit);
        const glm::ivec2 to = glm::clamp(glm::ceil(glm::max(a, b)), glm::vec2(0), limit);
        const VkRect2D scissor{{from.x, from.y}, {uint32_t(to.x - from.x), uint32_t(to.y - from.y)}};
        vkCmdSetScissor(cmd, 0, 1, &scissor);

        Push push{viewProjection, {light.position, light.range, 0}, {light.color, 1}, {light.direction, light.cone}};
        const auto run = [&](VkPipeline pipeline, float alpha, uint32_t start, size_t corners) {
            if (!corners) return;
            push.color.a = alpha;
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            vkCmdPushConstants(cmd, layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
            vkCmdDraw(cmd, uint32_t(corners), 1, start, 0);
            triangles += uint32_t(corners) / 3;
        };
        run(mask_, 1, first, 6);
        run(mask_, 0, first + 6, light.shadows.size());
        run(light_, 1, first, 6);
        first += uint32_t(6 + light.shadows.size());
    }
    vkCmdEndRenderPass(cmd);
    return triangles;
}

} // namespace vke
