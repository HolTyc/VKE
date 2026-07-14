#include "vke/Renderer3D.hpp"

#include "vke/Window.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace vke {

std::string Renderer3D::resolvePath(const std::string& path) const {
    if (path.empty() || path.front() == '/') return path;
    if (!assetRoot_.empty()) {
        std::filesystem::path inRoot = std::filesystem::path(assetRoot_) / path;
        if (std::filesystem::exists(inRoot)) return inRoot.string();
    }
    return assetPath(path);
}

Renderer3D::Renderer3D(Window& window) : window_(window) {
    ctx_ = std::make_unique<VulkanContext>(window_);
    swapchain_ = std::make_unique<Swapchain>(*ctx_, window_.framebufferExtent());
    shadowMap_ = std::make_unique<ShadowMap>(*ctx_);

    createDescriptorResources();

    // Shared pipeline layout: one global UBO set + push constants per draw.
    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(PushData);

    // One layout for all pipelines (sets and bindings a shader does not
    // declare are simply ignored): globals, bone palette, material textures.
    const VkDescriptorSetLayout setLayouts[3] = {globalSetLayout_, boneSetLayout_,
                                                 textureSetLayout_};
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 3;
    layoutInfo.pSetLayouts = setLayouts;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    VK_CHECK(vkCreatePipelineLayout(ctx_->device, &layoutInfo, nullptr, &pipelineLayout_));

    shadowPipeline_ = std::make_unique<Pipeline>(
        *ctx_, shadowMap_->renderPass(), pipelineLayout_,
        resolvePath("shaders/shadow.vert.spv"),
        resolvePath("shaders/shadow.frag.spv"), false, true);
    skinnedShadowPipeline_ = std::make_unique<Pipeline>(
        *ctx_, shadowMap_->renderPass(), pipelineLayout_,
        resolvePath("shaders/shadow_skinned.vert.spv"),
        resolvePath("shaders/shadow.frag.spv"), true, true);

    // Neutral fallbacks for empty material slots. White works for albedo,
    // specular (x1) and emissive (the emissive *color* defaults to black);
    // the flat normal must be linear so 128 decodes to exactly 0.5.
    const unsigned char white[4] = {255, 255, 255, 255};
    const unsigned char flatNormal[4] = {128, 128, 255, 255};
    whiteTexture_ = std::make_shared<Texture>(*ctx_, white, 1, 1);
    flatNormalTexture_ =
        std::make_shared<Texture>(*ctx_, flatNormal, 1, 1, TextureSettings{.srgb = false});

    // Command buffers, one per frame in flight.
    commandBuffers_.resize(MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = ctx_->commandPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = static_cast<uint32_t>(commandBuffers_.size());
    VK_CHECK(vkAllocateCommandBuffers(ctx_->device, &allocInfo, commandBuffers_.data()));

    registerShader("basic", "shaders/basic.vert.spv", "shaders/basic.frag.spv");
    registerSkinnedShader("skinned", "shaders/skinned.vert.spv", "shaders/basic.frag.spv");

    if (const char* shot = std::getenv("VKE_SCREENSHOT")) {
        screenshotPath_ = shot;
        if (const char* at = std::getenv("VKE_SCREENSHOT_FRAME"))
            screenshotAtFrame_ = std::max(1, std::atoi(at));
    }
}

Renderer3D::~Renderer3D() {
    waitIdle();
    post_.reset();
    primitives_.clear();
    models_.clear();
    skinnedModels_.clear();
    materialSets_.clear(); // releases texture pins; the sets die with the pool
    textures_.clear();
    whiteTexture_.reset();
    flatNormalTexture_.reset();
    pipelines_.clear();
    skinnedPipelines_.clear();
    shadowPipeline_.reset();
    skinnedShadowPipeline_.reset();
    vkDestroyPipelineLayout(ctx_->device, pipelineLayout_, nullptr);
    for (size_t i = 0; i < uboBuffers_.size(); ++i) {
        vkDestroyBuffer(ctx_->device, uboBuffers_[i], nullptr);
        vkFreeMemory(ctx_->device, uboMemory_[i], nullptr);
    }
    for (size_t i = 0; i < boneBuffers_.size(); ++i) {
        vkDestroyBuffer(ctx_->device, boneBuffers_[i], nullptr);
        vkFreeMemory(ctx_->device, boneMemory_[i], nullptr);
    }
    vkDestroyDescriptorPool(ctx_->device, descriptorPool_, nullptr);
    vkDestroyDescriptorSetLayout(ctx_->device, textureSetLayout_, nullptr);
    vkDestroyDescriptorSetLayout(ctx_->device, boneSetLayout_, nullptr);
    vkDestroyDescriptorSetLayout(ctx_->device, globalSetLayout_, nullptr);
    shadowMap_.reset();
}

void Renderer3D::waitIdle() const {
    ctx_->waitIdle();
}

void Renderer3D::createDescriptorResources() {
    // Set 0: global UBO plus the frame's comparison shadow sampler.
    VkDescriptorSetLayoutBinding globalBindings[2]{};
    globalBindings[0].binding = 0;
    globalBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    globalBindings[0].descriptorCount = 1;
    globalBindings[0].stageFlags =
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    globalBindings[1].binding = 1;
    globalBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    globalBindings[1].descriptorCount = 1;
    globalBindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 2;
    layoutInfo.pBindings = globalBindings;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_->device, &layoutInfo, nullptr, &globalSetLayout_));

    // Per-frame UBO buffers, persistently mapped.
    uboBuffers_.resize(MAX_FRAMES_IN_FLIGHT);
    uboMemory_.resize(MAX_FRAMES_IN_FLIGHT);
    uboMapped_.resize(MAX_FRAMES_IN_FLIGHT);
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        ctx_->createBuffer(sizeof(GlobalUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           uboBuffers_[i], uboMemory_[i]);
        VK_CHECK(vkMapMemory(ctx_->device, uboMemory_[i], 0, sizeof(GlobalUBO), 0, &uboMapped_[i]));
    }

    // Set 1 layout: one dynamic-offset UBO with a bone palette per skinned
    // draw (skinned.vert: `uniform Bones { mat4 joints[MAX_JOINTS]; }`).
    VkDescriptorSetLayoutBinding boneBinding{};
    boneBinding.binding = 0;
    boneBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    boneBinding.descriptorCount = 1;
    boneBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo boneLayoutInfo{};
    boneLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    boneLayoutInfo.bindingCount = 1;
    boneLayoutInfo.pBindings = &boneBinding;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_->device, &boneLayoutInfo, nullptr,
                                         &boneSetLayout_));

    // Set 2 layout: the material's texture maps — binding 0 albedo, 1 normal,
    // 2 specular, 3 emissive. Shaders may declare any subset.
    VkDescriptorSetLayoutBinding texBindings[4]{};
    for (uint32_t b = 0; b < 4; ++b) {
        texBindings[b].binding = b;
        texBindings[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        texBindings[b].descriptorCount = 1;
        texBindings[b].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }

    VkDescriptorSetLayoutCreateInfo texLayoutInfo{};
    texLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    texLayoutInfo.bindingCount = 4;
    texLayoutInfo.pBindings = texBindings;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_->device, &texLayoutInfo, nullptr,
                                         &textureSetLayout_));

    // Per-frame palette buffers: kMaxSkinnedDraws blocks of MAX_JOINTS
    // matrices, each block aligned for use as a dynamic UBO offset.
    const VkDeviceSize align =
        std::max<VkDeviceSize>(ctx_->properties.limits.minUniformBufferOffsetAlignment, 16);
    const VkDeviceSize paletteBytes = sizeof(glm::mat4) * MAX_JOINTS;
    boneBlockSize_ = (paletteBytes + align - 1) / align * align;

    boneBuffers_.resize(MAX_FRAMES_IN_FLIGHT);
    boneMemory_.resize(MAX_FRAMES_IN_FLIGHT);
    boneMapped_.resize(MAX_FRAMES_IN_FLIGHT);
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        ctx_->createBuffer(boneBlockSize_ * kMaxSkinnedDraws,
                           VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           boneBuffers_[i], boneMemory_[i]);
        VK_CHECK(vkMapMemory(ctx_->device, boneMemory_[i], 0,
                             boneBlockSize_ * kMaxSkinnedDraws, 0, &boneMapped_[i]));
    }

    const VkDescriptorPoolSize poolSizes[3] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, MAX_FRAMES_IN_FLIGHT},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, MAX_FRAMES_IN_FLIGHT},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         kMaxMaterialSets * 4 + MAX_FRAMES_IN_FLIGHT},
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 3;
    poolInfo.pPoolSizes = poolSizes;
    poolInfo.maxSets = 2 * MAX_FRAMES_IN_FLIGHT + kMaxMaterialSets;
    VK_CHECK(vkCreateDescriptorPool(ctx_->device, &poolInfo, nullptr, &descriptorPool_));

    std::vector<VkDescriptorSetLayout> layouts(MAX_FRAMES_IN_FLIGHT, globalSetLayout_);
    VkDescriptorSetAllocateInfo setAlloc{};
    setAlloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    setAlloc.descriptorPool = descriptorPool_;
    setAlloc.descriptorSetCount = MAX_FRAMES_IN_FLIGHT;
    setAlloc.pSetLayouts = layouts.data();
    globalSets_.resize(MAX_FRAMES_IN_FLIGHT);
    VK_CHECK(vkAllocateDescriptorSets(ctx_->device, &setAlloc, globalSets_.data()));

    std::vector<VkDescriptorSetLayout> boneLayouts(MAX_FRAMES_IN_FLIGHT, boneSetLayout_);
    setAlloc.pSetLayouts = boneLayouts.data();
    boneSets_.resize(MAX_FRAMES_IN_FLIGHT);
    VK_CHECK(vkAllocateDescriptorSets(ctx_->device, &setAlloc, boneSets_.data()));

    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        const VkDescriptorBufferInfo bufferInfos[2] = {
            {uboBuffers_[i], 0, sizeof(GlobalUBO)},
            {boneBuffers_[i], 0, paletteBytes}, // range = one palette; offset is dynamic
        };
        const VkDescriptorImageInfo shadowInfo{
            shadowMap_->sampler(), shadowMap_->view(i),
            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writes[3]{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = globalSets_[i];
        writes[0].dstBinding = 0;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].descriptorCount = 1;
        writes[0].pBufferInfo = &bufferInfos[0];
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = boneSets_[i];
        writes[1].dstBinding = 0;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        writes[1].descriptorCount = 1;
        writes[1].pBufferInfo = &bufferInfos[1];
        writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[2].dstSet = globalSets_[i];
        writes[2].dstBinding = 1;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[2].descriptorCount = 1;
        writes[2].pImageInfo = &shadowInfo;
        vkUpdateDescriptorSets(ctx_->device, 3, writes, 0, nullptr);
    }
}

// -------------------------------------------------------------------- frame

VkCommandBuffer Renderer3D::beginFrame() {
    return beginFrameInternal(nullptr);
}

VkCommandBuffer Renderer3D::beginFrame(Scene& scene) {
    return beginFrameInternal(&scene);
}

VkCommandBuffer Renderer3D::beginFrameInternal(Scene* shadowScene) {
    VkResult result = swapchain_->acquireNextImage(frameIndex_, &imageIndex_);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        return VK_NULL_HANDLE;
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
        throw std::runtime_error("Failed to acquire swapchain image");

    VkCommandBuffer cmd = commandBuffers_[frameIndex_];
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    VK_CHECK(vkBeginCommandBuffer(cmd, &beginInfo));

    frameStarted_ = true;
    preparedScene_ = nullptr;
    shadowActiveThisFrame_ = false;

    if (shadowScene) {
        updateGlobalData(*shadowScene, true);
        recordShadowPass(*shadowScene);
        preparedScene_ = shadowScene;
    }

    beginScenePass(cmd);
    return cmd;
}

void Renderer3D::beginScenePass(VkCommandBuffer cmd) {
    VkClearValue clears[2];
    clears[0].color = {{clearColor.r, clearColor.g, clearColor.b, clearColor.a}};
    clears[1].depthStencil = {1.0f, 0};

    // With post-processing on, the scene pass targets the offscreen texture;
    // applyPostProcess() later composites it into the swapchain pass.
    postPassActive_ = postEnabled_ && post_ != nullptr;

    VkRenderPassBeginInfo rpInfo{};
    rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpInfo.renderPass = postPassActive_ ? post_->scenePass() : swapchain_->renderPass();
    rpInfo.framebuffer = postPassActive_ ? post_->framebuffer(frameIndex_)
                                         : swapchain_->framebuffer(imageIndex_);
    rpInfo.renderArea = {{0, 0}, swapchain_->extent()};
    rpInfo.clearValueCount = 2;
    rpInfo.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport viewport{};
    viewport.width = static_cast<float>(swapchain_->extent().width);
    viewport.height = static_cast<float>(swapchain_->extent().height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &viewport);

    VkRect2D scissor{{0, 0}, swapchain_->extent()};
    vkCmdSetScissor(cmd, 0, 1, &scissor);
}

void Renderer3D::updateGlobalData(Scene& scene, bool prepareShadows) {
    GlobalUBO ubo{};
    float fov = 60.0f, nearClip = 0.1f, farClip = 500.0f;
    glm::vec3 camPos{4.0f, 4.0f, 8.0f};
    glm::vec3 camForward = glm::normalize(-camPos);

    Entity* overrideCam = cameraOverride_ ? scene.find(cameraOverride_) : nullptr;
    if (overrideCam && !overrideCam->has<CameraComponent>()) overrideCam = nullptr;
    if (Entity* camEntity = overrideCam ? overrideCam : scene.primaryCamera()) {
        const auto& t = camEntity->transform();
        const auto* cam = camEntity->get<CameraComponent>();
        ubo.view = glm::inverse(t.matrix());
        fov = cam->fov;
        nearClip = cam->nearClip;
        farClip = cam->farClip;
        camPos = t.position;
        camForward = t.forward();
    } else {
        ubo.view = glm::lookAt(camPos, glm::vec3{0.0f}, glm::vec3{0, 1, 0});
    }

    auto normalizedOr = [](glm::vec3 v, glm::vec3 fallback) {
        const float len = glm::length(v);
        return len > 1e-5f ? v / len : fallback;
    };
    camForward = normalizedOr(camForward, glm::vec3{0, 0, -1});

    ubo.proj = glm::perspective(glm::radians(fov), swapchain_->aspectRatio(),
                                nearClip, farClip);
    ubo.proj[1][1] *= -1.0f;
    ubo.camPos = glm::vec4(camPos, 1.0f);
    ubo.ambient = glm::vec4(ambientLight, 1.0f);

    Entity* shadowEntity = nullptr;
    LightComponent* shadowLight = nullptr;
    int shadowLightIndex = -1;
    int lightCount = 0;
    scene.forEach<LightComponent>([&](Entity& e, LightComponent& light) {
        if (lightCount >= MAX_LIGHTS) return;

        const int index = lightCount++;
        GpuLight& g = ubo.lights[index];
        g.position = glm::vec4(e.transform().position, static_cast<float>(light.type));
        g.color = glm::vec4(light.color, light.intensity);
        g.direction = glm::vec4(
            normalizedOr(e.transform().forward(), glm::vec3{0, -1, 0}), light.range);
        g.cone = glm::vec4(std::cos(glm::radians(light.innerAngle)),
                           std::cos(glm::radians(light.outerAngle)), 0.0f, 0.0f);

        const bool supported = light.type == LightComponent::Type::Directional ||
                               light.type == LightComponent::Type::Spot;
        if (prepareShadows && shadowsEnabled && !shadowLight &&
            light.castsShadows && light.intensity > 0.0f && supported) {
            shadowEntity = &e;
            shadowLight = &light;
            shadowLightIndex = index;
        }
    });
    ubo.lightCount = lightCount;

    shadowActiveThisFrame_ = shadowLight != nullptr;
    if (shadowLight) {
        const glm::vec3 lightDir = normalizedOr(
            shadowEntity->transform().forward(), glm::vec3{0, -1, 0});
        const glm::vec3 up = std::abs(glm::dot(lightDir, glm::vec3{0, 1, 0})) > 0.98f
                                 ? glm::vec3{0, 0, 1}
                                 : glm::vec3{0, 1, 0};
        glm::mat4 lightView{1.0f};
        glm::mat4 lightProj{1.0f};

        if (shadowLight->type == LightComponent::Type::Directional) {
            const float cameraNear = std::max(nearClip, 0.01f);
            const float maxCoverage = std::max(farClip, cameraNear + 0.1f);
            const float coverageFar = std::min(
                std::max(shadowLight->shadowDistance, cameraNear + 0.1f),
                maxCoverage);
            const float halfDepth = (coverageFar - cameraNear) * 0.5f;
            const float farHalfHeight =
                std::tan(glm::radians(std::clamp(fov, 1.0f, 170.0f)) * 0.5f) *
                coverageFar;
            const float farHalfWidth =
                farHalfHeight * std::max(swapchain_->aspectRatio(), 0.1f);
            float radius = std::sqrt(halfDepth * halfDepth +
                                     farHalfHeight * farHalfHeight +
                                     farHalfWidth * farHalfWidth);
            radius = std::max(std::ceil(radius * 16.0f) / 16.0f, 1.0f);

            glm::vec3 center =
                camPos + camForward * ((cameraNear + coverageFar) * 0.5f);

            // Snap the light-space center to shadow texels to keep directional
            // shadows stable during small camera movements.
            const glm::mat4 lightBasis =
                glm::lookAt(glm::vec3{0.0f}, lightDir, up);
            glm::vec3 centerInLight =
                glm::vec3(lightBasis * glm::vec4(center, 1.0f));
            const float worldUnitsPerTexel =
                (2.0f * radius) / static_cast<float>(shadowMap_->resolution());
            centerInLight.x =
                std::floor(centerInLight.x / worldUnitsPerTexel) * worldUnitsPerTexel;
            centerInLight.y =
                std::floor(centerInLight.y / worldUnitsPerTexel) * worldUnitsPerTexel;
            center = glm::vec3(glm::inverse(lightBasis) *
                               glm::vec4(centerInLight, 1.0f));

            lightView = glm::lookAt(center - lightDir * (2.0f * radius),
                                    center, up);
            lightProj = glm::ortho(-radius, radius, -radius, radius,
                                   0.1f, 4.0f * radius);
        } else {
            const float range = std::max(shadowLight->range, 0.2f);
            const float nearPlane = std::clamp(range * 0.005f, 0.02f, 0.1f);
            const float coneFov =
                std::clamp(shadowLight->outerAngle * 2.0f, 1.0f, 175.0f);
            const glm::vec3 position = shadowEntity->transform().position;
            lightView = glm::lookAt(position, position + lightDir, up);
            lightProj = glm::perspective(glm::radians(coneFov), 1.0f,
                                         nearPlane, range);
        }

        lightProj[1][1] *= -1.0f;
        ubo.shadowViewProj = lightProj * lightView;
        ubo.shadowParams = glm::vec4(
            static_cast<float>(shadowLightIndex),
            1.0f / static_cast<float>(shadowMap_->resolution()),
            std::max(shadowLight->shadowBias, 0.0f),
            std::max(shadowLight->shadowNormalBias, 0.0f));
    }

    std::memcpy(uboMapped_[frameIndex_], &ubo, sizeof(ubo));
}

void Renderer3D::recordShadowPass(Scene& scene) {
    if (!shadowActiveThisFrame_) return;

    VkCommandBuffer cmd = commandBuffers_[frameIndex_];
    VkClearValue clear{};
    clear.depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo rpInfo{};
    rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpInfo.renderPass = shadowMap_->renderPass();
    rpInfo.framebuffer = shadowMap_->framebuffer(frameIndex_);
    rpInfo.renderArea = {{0, 0},
                         {shadowMap_->resolution(), shadowMap_->resolution()}};
    rpInfo.clearValueCount = 1;
    rpInfo.pClearValues = &clear;
    vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport viewport{};
    viewport.width = static_cast<float>(shadowMap_->resolution());
    viewport.height = static_cast<float>(shadowMap_->resolution());
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    VkRect2D scissor{{0, 0},
                     {shadowMap_->resolution(), shadowMap_->resolution()}};
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdSetDepthBias(cmd, shadowDepthBiasConstant, 0.0f, shadowDepthBiasSlope);

    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipelineLayout_, 0, 1,
                            &globalSets_[frameIndex_], 0, nullptr);

    shadowPipeline_->bind(cmd);
    scene.forEach<MeshRendererComponent>([&](Entity& e, MeshRendererComponent& mr) {
        if (!mr.mesh || !mr.castsShadows) return;
        const glm::mat4 model = e.transform().matrix();
        vkCmdPushConstants(cmd, pipelineLayout_,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(model), &model);
        mr.mesh->bind(cmd);
        mr.mesh->draw(cmd);
    });

    skinnedShadowPipeline_->bind(cmd);
    uint32_t skinnedProcessed = 0;
    scene.forEach<SkinnedMeshRendererComponent>(
        [&](Entity& e, SkinnedMeshRendererComponent& smr) {
            if (!smr.model || skinnedProcessed >= kMaxSkinnedDraws) return;

            const uint32_t offset =
                skinnedProcessed++ * static_cast<uint32_t>(boneBlockSize_);
            glm::mat4* palette = reinterpret_cast<glm::mat4*>(
                static_cast<char*>(boneMapped_[frameIndex_]) + offset);
            smr.model->computePalette(smr.clip, smr.time, palette);
            if (!smr.castsShadows) return;

            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    pipelineLayout_, 1, 1,
                                    &boneSets_[frameIndex_], 1, &offset);
            const glm::mat4 model = e.transform().matrix();
            vkCmdPushConstants(cmd, pipelineLayout_,
                               VK_SHADER_STAGE_VERTEX_BIT |
                                   VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(model), &model);
            smr.model->bind(cmd);
            smr.model->draw(cmd);
        });

    vkCmdEndRenderPass(cmd);
}

void Renderer3D::renderScene(Scene& scene) {
    if (!frameStarted_) return;
    VkCommandBuffer cmd = commandBuffers_[frameIndex_];

    // The scene-aware beginFrame overload already uploaded these globals and
    // rendered the shadow map. Manual callers still get current lighting, but
    // cannot insert a shadow pass after beginFrame has opened the main pass.
    if (preparedScene_ != &scene) {
        updateGlobalData(scene, false);
        preparedScene_ = &scene;
    }

    // ---- draw all mesh renderers, grouped by shader ----------------------
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                            &globalSets_[frameIndex_], 0, nullptr);

    // Set 2 always holds the four material maps; empty slots are neutral
    // 1x1 built-ins, so untextured materials render unchanged.
    VkDescriptorSet boundTextures = VK_NULL_HANDLE;
    auto bindTextures = [&](const Material& m) {
        VkDescriptorSet set = materialSet(m);
        if (set != boundTextures) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_,
                                    2, 1, &set, 0, nullptr);
            boundTextures = set;
        }
    };

    uint32_t meshDrawn = 0;
    const std::string* boundShader = nullptr;
    scene.forEach<MeshRendererComponent>([&](Entity& e, MeshRendererComponent& mr) {
        if (!mr.mesh) return;
        ++meshDrawn;

        auto it = pipelines_.find(mr.material.shader);
        if (it == pipelines_.end()) it = pipelines_.find("basic");
        if (!boundShader || *boundShader != it->first) {
            it->second->bind(cmd);
            boundShader = &it->first;
        }
        bindTextures(mr.material);

        PushData push{};
        push.model = e.transform().matrix();
        push.albedo = mr.material.albedo;
        push.params = glm::vec4(mr.material.shininess, mr.material.specular,
                                mr.material.uvScale,
                                mr.receivesShadows ? 1.0f : 0.0f);
        push.emissive = glm::vec4(mr.material.emissive * mr.material.emissiveIntensity,
                                  mr.material.normalStrength);
        vkCmdPushConstants(cmd, pipelineLayout_,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushData), &push);

        mr.mesh->bind(cmd);
        mr.mesh->draw(cmd);
    });

    // ---- skinned meshes: bone palette per draw via dynamic UBO offset -----
    uint32_t skinnedProcessed = 0;
    uint32_t skinnedDrawn = 0;
    const std::string* boundSkinnedShader = nullptr;
    scene.forEach<SkinnedMeshRendererComponent>([&](Entity& e,
                                                    SkinnedMeshRendererComponent& smr) {
        if (!smr.model) return;
        if (skinnedProcessed >= kMaxSkinnedDraws) return; // over budget: dropped

        const uint32_t offset =
            skinnedProcessed++ * static_cast<uint32_t>(boneBlockSize_);
        glm::mat4* palette = reinterpret_cast<glm::mat4*>(
            static_cast<char*>(boneMapped_[frameIndex_]) + offset);
        smr.model->computePalette(smr.clip, smr.time, palette);

        auto it = skinnedPipelines_.find(smr.material.shader);
        if (it == skinnedPipelines_.end()) it = skinnedPipelines_.find("skinned");
        if (it == skinnedPipelines_.end()) return;
        if (!boundSkinnedShader || *boundSkinnedShader != it->first) {
            it->second->bind(cmd);
            boundSkinnedShader = &it->first;
        }

        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1,
                                1, &boneSets_[frameIndex_], 1, &offset);
        bindTextures(smr.material);

        PushData push{};
        push.model = e.transform().matrix();
        push.albedo = smr.material.albedo;
        push.params = glm::vec4(smr.material.shininess, smr.material.specular,
                                smr.material.uvScale,
                                smr.receivesShadows ? 1.0f : 0.0f);
        push.emissive = glm::vec4(smr.material.emissive * smr.material.emissiveIntensity,
                                  smr.material.normalStrength);
        vkCmdPushConstants(cmd, pipelineLayout_,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushData), &push);

        smr.model->bind(cmd);
        smr.model->draw(cmd);
        ++skinnedDrawn;
    });
    if (std::getenv("VKE_DEBUG") && frameCounter_ % 120 == 0)
        std::fprintf(stderr, "[vke] frame %ld: mesh drawn = %u, skinned drawn = %u\n",
                     frameCounter_, meshDrawn, skinnedDrawn);
}

void Renderer3D::applyPostProcess() {
    if (!frameStarted_ || !postPassActive_) return;
    postPassActive_ = false;

    VkCommandBuffer cmd = commandBuffers_[frameIndex_];
    vkCmdEndRenderPass(cmd); // offscreen scene pass; color is now sampleable

    VkClearValue clears[2];
    clears[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}}; // fully covered by the quad
    clears[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo rpInfo{};
    rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpInfo.renderPass = swapchain_->renderPass();
    rpInfo.framebuffer = swapchain_->framebuffer(imageIndex_);
    rpInfo.renderArea = {{0, 0}, swapchain_->extent()};
    rpInfo.clearValueCount = 2;
    rpInfo.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

    PostFXPush push{};
    push.timeRes = {postProcessTime, postProcessStrength,
                    static_cast<float>(swapchain_->extent().width),
                    static_cast<float>(swapchain_->extent().height)};
    push.params = postProcessParams;
    post_->draw(cmd, frameIndex_, push);
}

void Renderer3D::endFrame() {
    if (!frameStarted_) return;
    applyPostProcess(); // safety net for apps driving the renderer manually
    VkCommandBuffer cmd = commandBuffers_[frameIndex_];

    vkCmdEndRenderPass(cmd);

    ++frameCounter_;
    if (!screenshotPath_.empty() && frameCounter_ == screenshotAtFrame_)
        recordScreenshotCopy(cmd); // outside the render pass, before submit

    VK_CHECK(vkEndCommandBuffer(cmd));

    VkResult result = swapchain_->submitAndPresent(cmd, frameIndex_, imageIndex_);
    if (shotRecorded_) writeScreenshot();
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR ||
        window_.wasResized()) {
        window_.clearResized();
        recreateSwapchain();
    } else if (result != VK_SUCCESS) {
        throw std::runtime_error("Failed to present swapchain image");
    }

    frameStarted_ = false;
    shadowActiveThisFrame_ = false;
    preparedScene_ = nullptr;
    frameIndex_ = (frameIndex_ + 1) % MAX_FRAMES_IN_FLIGHT;
}

// Copies the finished swapchain image into a host-visible buffer, sandwiched
// in layout barriers so presentation still sees PRESENT_SRC.
void Renderer3D::recordScreenshotCopy(VkCommandBuffer cmd) {
    const VkExtent2D ext = swapchain_->extent();
    ctx_->createBuffer(VkDeviceSize(ext.width) * ext.height * 4,
                       VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       shotBuffer_, shotMemory_);

    VkImageMemoryBarrier toSrc{};
    toSrc.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toSrc.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toSrc.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSrc.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSrc.image = swapchain_->image(imageIndex_);
    toSrc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    toSrc.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toSrc.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &toSrc);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {ext.width, ext.height, 1};
    vkCmdCopyImageToBuffer(cmd, swapchain_->image(imageIndex_),
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shotBuffer_, 1, &region);

    VkImageMemoryBarrier toPresent = toSrc;
    toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    toPresent.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toPresent.dstAccessMask = 0;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &toPresent);
    shotRecorded_ = true;
}

void Renderer3D::writeScreenshot() {
    shotRecorded_ = false;
    ctx_->waitIdle();

    const VkExtent2D ext = swapchain_->extent();
    void* mapped = nullptr;
    vkMapMemory(ctx_->device, shotMemory_, 0, VK_WHOLE_SIZE, 0, &mapped);
    const unsigned char* px = static_cast<const unsigned char*>(mapped);

    const VkFormat fmt = swapchain_->imageFormat();
    const bool bgra = fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB;

    if (FILE* f = std::fopen(screenshotPath_.c_str(), "wb")) {
        std::fprintf(f, "P6\n%u %u\n255\n", ext.width, ext.height);
        std::vector<unsigned char> row(ext.width * 3);
        for (uint32_t y = 0; y < ext.height; ++y) {
            const unsigned char* src = px + VkDeviceSize(y) * ext.width * 4;
            for (uint32_t x = 0; x < ext.width; ++x) {
                row[x * 3 + 0] = src[x * 4 + (bgra ? 2 : 0)];
                row[x * 3 + 1] = src[x * 4 + 1];
                row[x * 3 + 2] = src[x * 4 + (bgra ? 0 : 2)];
            }
            std::fwrite(row.data(), 1, row.size(), f);
        }
        std::fclose(f);
        std::fprintf(stderr, "[vke] screenshot written to %s\n", screenshotPath_.c_str());
    } else {
        std::fprintf(stderr, "[vke] screenshot: cannot open %s\n", screenshotPath_.c_str());
    }

    vkUnmapMemory(ctx_->device, shotMemory_);
    vkDestroyBuffer(ctx_->device, shotBuffer_, nullptr);
    vkFreeMemory(ctx_->device, shotMemory_, nullptr);
    shotBuffer_ = VK_NULL_HANDLE;
    shotMemory_ = VK_NULL_HANDLE;
    screenshotPath_.clear(); // one shot per run
}

void Renderer3D::recreateSwapchain() {
    VkExtent2D extent = window_.framebufferExtent();
    while (extent.width == 0 || extent.height == 0) {
        Window::waitEvents(); // minimized: sleep until restored
        extent = window_.framebufferExtent();
    }
    ctx_->waitIdle();
    swapchain_->recreate(extent);
    if (post_) post_->resize(swapchain_->extent());
}

// ----------------------------------------------------------------- resources

std::shared_ptr<Mesh> Renderer3D::primitive(Primitive p) {
    auto it = primitives_.find(static_cast<int>(p));
    if (it != primitives_.end()) return it->second;

    std::shared_ptr<Mesh> mesh;
    switch (p) {
        case Primitive::Cube:   mesh = Mesh::createCube(*ctx_);   mesh->source = "primitive:cube";   break;
        case Primitive::Sphere: mesh = Mesh::createSphere(*ctx_); mesh->source = "primitive:sphere"; break;
        case Primitive::Plane:  mesh = Mesh::createPlane(*ctx_);  mesh->source = "primitive:plane";  break;
    }
    primitives_[static_cast<int>(p)] = mesh;
    return mesh;
}

std::shared_ptr<Mesh> Renderer3D::loadModel(const std::string& modelPath) {
    if (auto it = models_.find(modelPath); it != models_.end()) return it->second;

    const std::string resolved = resolvePath(modelPath);
    std::shared_ptr<Mesh> mesh;
    if (resolved.size() >= 4 && resolved.compare(resolved.size() - 4, 4, ".glb") == 0)
        mesh = Mesh::loadGLB(*ctx_, resolved);
    else
        mesh = Mesh::loadOBJ(*ctx_, resolved);
    mesh->source = "model:" + modelPath;
    models_[modelPath] = mesh;
    return mesh;
}

void Renderer3D::registerShader(const std::string& name,
                                const std::string& vertSpvPath,
                                const std::string& fragSpvPath) {
    pipelines_[name] = std::make_unique<Pipeline>(*ctx_, swapchain_->renderPass(),
                                                  pipelineLayout_,
                                                  resolvePath(vertSpvPath),
                                                  resolvePath(fragSpvPath));
}

void Renderer3D::registerSkinnedShader(const std::string& name,
                                       const std::string& vertSpvPath,
                                       const std::string& fragSpvPath) {
    skinnedPipelines_[name] = std::make_unique<Pipeline>(*ctx_, swapchain_->renderPass(),
                                                         pipelineLayout_,
                                                         resolvePath(vertSpvPath),
                                                         resolvePath(fragSpvPath),
                                                         /*skinned=*/true);
}

std::shared_ptr<Texture> Renderer3D::loadTexture(const std::string& texturePath,
                                                 const TextureSettings& settings) {
    // Same file with different settings = a different GPU image, so the
    // settings are part of the cache key.
    const std::string key = texturePath + "|" + (settings.srgb ? "s" : "l") +
                            (settings.mipmaps ? "m" : "") + (settings.nearest ? "n" : "") +
                            (settings.clamp ? "c" : "");
    if (auto it = textures_.find(key); it != textures_.end()) return it->second;
    if (textureCount_ >= kMaxTextures)
        throw std::runtime_error("Texture budget exhausted (" +
                                 std::to_string(kMaxTextures) + ")");
    auto tex = std::make_shared<Texture>(*ctx_, resolvePath(texturePath), settings);
    tex->source = "texture:" + texturePath; // unresolved, like Mesh::source
    textures_[key] = tex;
    ++textureCount_;
    return tex;
}

std::shared_ptr<Texture> Renderer3D::createTexture(const unsigned char* rgba,
                                                   uint32_t width, uint32_t height,
                                                   const TextureSettings& settings) {
    if (textureCount_ >= kMaxTextures)
        throw std::runtime_error("Texture budget exhausted (" +
                                 std::to_string(kMaxTextures) + ")");
    ++textureCount_;
    return std::make_shared<Texture>(*ctx_, rgba, width, height, settings);
}

// Returns the set-2 descriptor set for this material's texture tuple,
// allocating and writing it on first sight. Sets are immutable afterwards
// (textures never change their view/sampler), so reuse across frames is safe.
VkDescriptorSet Renderer3D::materialSet(const Material& m) {
    const std::shared_ptr<Texture>& albedo   = m.texture ? m.texture : whiteTexture_;
    const std::shared_ptr<Texture>& normal   = m.normalMap ? m.normalMap : flatNormalTexture_;
    const std::shared_ptr<Texture>& specular = m.specularMap ? m.specularMap : whiteTexture_;
    const std::shared_ptr<Texture>& emissive = m.emissiveMap ? m.emissiveMap : whiteTexture_;

    const MaterialKey key{{albedo.get(), normal.get(), specular.get(), emissive.get()}};
    if (auto it = materialSets_.find(key); it != materialSets_.end())
        return it->second.set;
    if (materialSets_.size() >= kMaxMaterialSets)
        throw std::runtime_error("Material texture-combination budget exhausted (" +
                                 std::to_string(kMaxMaterialSets) + ")");

    MaterialSet entry;
    entry.pins[0] = albedo;
    entry.pins[1] = normal;
    entry.pins[2] = specular;
    entry.pins[3] = emissive;

    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = descriptorPool_;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &textureSetLayout_;
    VK_CHECK(vkAllocateDescriptorSets(ctx_->device, &alloc, &entry.set));

    VkDescriptorImageInfo imageInfos[4];
    VkWriteDescriptorSet writes[4]{};
    for (uint32_t b = 0; b < 4; ++b) {
        const Texture& t = *entry.pins[b];
        imageInfos[b] = {t.sampler(), t.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[b].dstSet = entry.set;
        writes[b].dstBinding = b;
        writes[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[b].descriptorCount = 1;
        writes[b].pImageInfo = &imageInfos[b];
    }
    vkUpdateDescriptorSets(ctx_->device, 4, writes, 0, nullptr);

    return materialSets_.emplace(key, std::move(entry)).first->second.set;
}

std::shared_ptr<SkinnedModel> Renderer3D::loadSkinnedModel(
    const std::string& modelPath,
    const std::function<bool(const std::string&)>& nodeFilter) {
    if (auto it = skinnedModels_.find(modelPath); it != skinnedModels_.end())
        return it->second;
    auto model = std::make_shared<SkinnedModel>(*ctx_, resolvePath(modelPath), nodeFilter);
    skinnedModels_[modelPath] = model;
    return model;
}

void Renderer3D::setPostProcessShader(const std::string& vertSpvPath,
                                      const std::string& fragSpvPath) {
    waitIdle(); // a previous post pipeline/target may still be in flight
    post_ = std::make_unique<PostProcess>(*ctx_, swapchain_->renderPass(),
                                          swapchain_->imageFormat(),
                                          swapchain_->extent(),
                                          resolvePath(vertSpvPath),
                                          resolvePath(fragSpvPath));
    postEnabled_ = true;
}

std::vector<std::string> Renderer3D::shaderNames() const {
    std::vector<std::string> names;
    names.reserve(pipelines_.size());
    for (const auto& [name, _] : pipelines_)
        names.push_back(name);
    return names;
}

} // namespace vke
