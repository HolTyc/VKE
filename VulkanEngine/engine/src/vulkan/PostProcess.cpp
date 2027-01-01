#include "vke/vulkan/PostProcess.hpp"

#include <array>

namespace vke {

PostProcess::PostProcess(VulkanContext& ctx, const Swapchain& swapchain, const Spirv& vert, const Spirv& frag, bool data)
    : ctx_(ctx), swapchain_(swapchain), data_(data) {
    // A project may have reloaded the GLSL before enabling the extra targets.
    // Reject incompatible descriptors before the driver sees the pipeline.
    for (size_t i = 5; i + 3 < frag.size() && frag[i] >> 16; i += frag[i] >> 16) {
        if ((frag[i] & 0xffff) != 71 || frag[i + 2] != 33) continue; // OpDecorate Binding
        if (frag[i + 3] > 2) throw std::runtime_error("Post-process bindings must be in the range 0 to 2");
        if (!data && frag[i + 3] > 0) throw std::runtime_error("Enable postProcess.data for depth or material inputs");
    }
    if (data_) {
        VkPhysicalDeviceFeatures supported{};
        vkGetPhysicalDeviceFeatures(ctx.physicalDevice, &supported);
        if (!supported.independentBlend)
            throw std::runtime_error("postProcess.data needs independent attachment writes");
        auto require = [&](VkFormat format, VkImageUsageFlags use) {
            VkImageFormatProperties props{};
            if (vkGetPhysicalDeviceImageFormatProperties(ctx.physicalDevice, format, VK_IMAGE_TYPE_2D,
                    VK_IMAGE_TILING_OPTIMAL, use | VK_IMAGE_USAGE_SAMPLED_BIT, 0, &props) != VK_SUCCESS ||
                    !(props.sampleCounts & SCENE_SAMPLES))
                throw std::runtime_error("postProcess.data needs sampleable multisampled depth and RGBA16F");
        };
        require(ctx.findDepthFormat(), VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        require(sceneDataFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    }
    try {
        scenePass_ = createScenePass(ctx, swapchain.imageFormat(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, data);
        createTargets();
        createDescriptors();
        updateDescriptors();
        createPipeline(vert, frag);
    } catch (...) {
        destroy();
        throw;
    }
}

PostProcess::~PostProcess() { destroy(); }

void PostProcess::destroy() {
    vkDestroySampler(ctx_.device, nearest_, nullptr);
    destroyTargets();
    vkDestroyPipeline(ctx_.device, pipeline_, nullptr);
    vkDestroyPipelineLayout(ctx_.device, pipelineLayout_, nullptr);
    vkDestroyDescriptorPool(ctx_.device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(ctx_.device, setLayout_, nullptr);
    vkDestroySampler(ctx_.device, sampler_, nullptr);
    vkDestroyRenderPass(ctx_.device, scenePass_, nullptr);
}

void PostProcess::resize() {
    destroyTargets();
    createTargets();
    updateDescriptors();
}

void PostProcess::createTargets() {
    if (data_) extra_.resize(MAX_FRAMES_IN_FLIGHT);
    colorImages_.resize(MAX_FRAMES_IN_FLIGHT);
    colorMemory_.resize(MAX_FRAMES_IN_FLIGHT);
    colorViews_.resize(MAX_FRAMES_IN_FLIGHT);
    framebuffers_.resize(MAX_FRAMES_IN_FLIGHT);
    const VkExtent2D extent = swapchain_.extent();
    const VkFormat format = swapchain_.imageFormat();
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        ctx_.createImage(extent.width, extent.height, format, VK_IMAGE_TILING_OPTIMAL,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, colorImages_[i], colorMemory_[i]);
        colorViews_[i] = ctx_.createImageView(colorImages_[i], format, VK_IMAGE_ASPECT_COLOR_BIT);
        if (!data_) {
            framebuffers_[i] = swapchain_.createFramebuffer(colorViews_[i]);
            continue;
        }
        auto create = [&](Attachment& a, VkFormat type, VkImageUsageFlags usage, VkImageAspectFlags aspect) {
            ctx_.createImage(extent.width, extent.height, type, VK_IMAGE_TILING_OPTIMAL, usage | VK_IMAGE_USAGE_SAMPLED_BIT,
                             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, a.image, a.memory, 1, SCENE_SAMPLES);
            a.view = ctx_.createImageView(a.image, type, aspect);
        };
        auto& e = extra_[i];
        create(e.depth, ctx_.findDepthFormat(), VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
        create(e.data, sceneDataFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        framebuffers_[i] = swapchain_.createFramebuffer(colorViews_[i], scenePass_, e.depth.view, e.data.view);
    }
}

void PostProcess::destroyTargets() {
    for (auto fb : framebuffers_) vkDestroyFramebuffer(ctx_.device, fb, nullptr);
    framebuffers_.clear();
    for (auto& e : extra_)
        for (auto* a : {&e.depth, &e.data}) {
            vkDestroyImageView(ctx_.device, a->view, nullptr);
            vkDestroyImage(ctx_.device, a->image, nullptr);
            vkFreeMemory(ctx_.device, a->memory, nullptr);
        }
    extra_.clear();
    for (auto v : colorViews_) vkDestroyImageView(ctx_.device, v, nullptr);
    colorViews_.clear();
    for (auto img : colorImages_) vkDestroyImage(ctx_.device, img, nullptr);
    colorImages_.clear();
    for (auto mem : colorMemory_) vkFreeMemory(ctx_.device, mem, nullptr);
    colorMemory_.clear();
}

void PostProcess::createDescriptors() {
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(ctx_.device, &samplerInfo, nullptr, &sampler_));

    if (data_) {
        samplerInfo.magFilter = samplerInfo.minFilter = VK_FILTER_NEAREST;
        VK_CHECK(vkCreateSampler(ctx_.device, &samplerInfo, nullptr, &nearest_));
    }
    const uint32_t count = data_ ? 3 : 1;
    VkDescriptorSetLayoutBinding bindings[3]{};
    for (uint32_t i = 0; i < count; ++i)
        bindings[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = count;
    layoutInfo.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &layoutInfo, nullptr, &setLayout_));

    VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                  MAX_FRAMES_IN_FLIGHT * count};
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    poolInfo.maxSets = MAX_FRAMES_IN_FLIGHT;
    VK_CHECK(vkCreateDescriptorPool(ctx_.device, &poolInfo, nullptr, &pool_));

    std::vector<VkDescriptorSetLayout> layouts(MAX_FRAMES_IN_FLIGHT, setLayout_);
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = pool_;
    alloc.descriptorSetCount = MAX_FRAMES_IN_FLIGHT;
    alloc.pSetLayouts = layouts.data();
    sets_.resize(MAX_FRAMES_IN_FLIGHT);
    VK_CHECK(vkAllocateDescriptorSets(ctx_.device, &alloc, sets_.data()));
}

void PostProcess::updateDescriptors() {
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        VkDescriptorImageInfo images[3]{{sampler_, colorViews_[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        if (data_) {
            images[1] = {nearest_, extra_[i].depth.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            images[2] = {nearest_, extra_[i].data.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        }
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = sets_[i];
        write.dstBinding = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = data_ ? 3 : 1;
        write.pImageInfo = images;
        vkUpdateDescriptorSets(ctx_.device, 1, &write, 0, nullptr);
    }
}

// Fullscreen pipeline: no vertex input (the vertex shader generates a single
// screen-covering triangle from gl_VertexIndex), no depth test, drawn inside
// the swapchain's present pass.
void PostProcess::createPipeline(const Spirv& vert, const Spirv& frag) {
    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(PostFXPush);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &setLayout_;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    VK_CHECK(vkCreatePipelineLayout(ctx_.device, &layoutInfo, nullptr, &pipelineLayout_));

    VkShaderModule vertModule = createShaderModule(ctx_, vert);
    VkShaderModule fragModule = createShaderModule(ctx_, frag);

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertModule;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragModule;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = SCENE_SAMPLES;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_FALSE;
    depthStencil.depthWriteEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blendAttachment.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlend{};
    colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlend.attachmentCount = 1;
    colorBlend.pAttachments = &blendAttachment;

    std::array<VkDynamicState, 2> dynamicStates = {VK_DYNAMIC_STATE_VIEWPORT,
                                                   VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &inputAssembly;
    info.pViewportState = &viewportState;
    info.pRasterizationState = &rasterizer;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depthStencil;
    info.pColorBlendState = &colorBlend;
    info.pDynamicState = &dynamicState;
    info.layout = pipelineLayout_;
    info.renderPass = swapchain_.renderPass();
    info.subpass = 0;

    VK_CHECK(vkCreateGraphicsPipelines(ctx_.device, VK_NULL_HANDLE, 1, &info,
                                       nullptr, &pipeline_));

    vkDestroyShaderModule(ctx_.device, vertModule, nullptr);
    vkDestroyShaderModule(ctx_.device, fragModule, nullptr);
}

void PostProcess::draw(VkCommandBuffer cmd, uint32_t frame, const PostFXPush& push) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_,
                            0, 1, &sets_[frame], 0, nullptr);
    vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(PostFXPush), &push);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

} // namespace vke
