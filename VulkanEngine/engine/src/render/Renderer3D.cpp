#include "vke/Renderer3D.hpp"

#include "vke/Window.hpp"
#include "SpriteBatch.h"
#include "SpritePipeline.h"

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

    createDescriptorResources();

    // Shared pipeline layout: one global UBO set + push constants per draw.
    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(PushData);

    // One layout for all pipelines (sets a shader does not declare are
    // simply ignored): globals, bone palette, albedo texture.
    const VkDescriptorSetLayout setLayouts[3] = {globalSetLayout_, boneSetLayout_,
                                                 textureSetLayout_};
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 3;
    layoutInfo.pSetLayouts = setLayouts;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    VK_CHECK(vkCreatePipelineLayout(ctx_->device, &layoutInfo, nullptr, &pipelineLayout_));

    const unsigned char white[4] = {255, 255, 255, 255};
    whiteTexture_ = std::make_shared<Texture>(*ctx_, descriptorPool_, textureSetLayout_,
                                              white, 1, 1);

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
    spriteBatch_.reset();
    spritePipeline_.reset();
    post_.reset();
    primitives_.clear();
    models_.clear();
    skinnedModels_.clear();
    textures_.clear();
    whiteTexture_.reset();
    pipelines_.clear();
    skinnedPipelines_.clear();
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
}

void Renderer3D::waitIdle() const {
    ctx_->waitIdle();
}

void Renderer3D::createDescriptorResources() {
    // Set layout: binding 0 = global UBO, visible to both shader stages.
    VkDescriptorSetLayoutBinding uboBinding{};
    uboBinding.binding = 0;
    uboBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    uboBinding.descriptorCount = 1;
    uboBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &uboBinding;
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

    // Set 2 layout: one albedo texture (combined image sampler) per material.
    VkDescriptorSetLayoutBinding texBinding{};
    texBinding.binding = 0;
    texBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    texBinding.descriptorCount = 1;
    texBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo texLayoutInfo{};
    texLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    texLayoutInfo.bindingCount = 1;
    texLayoutInfo.pBindings = &texBinding;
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
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxTextures + 1}, // +1: white
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT; // see Texture
    poolInfo.poolSizeCount = 3;
    poolInfo.pPoolSizes = poolSizes;
    poolInfo.maxSets = 2 * MAX_FRAMES_IN_FLIGHT + kMaxTextures + 1;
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
        VkWriteDescriptorSet writes[2]{};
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
        vkUpdateDescriptorSets(ctx_->device, 2, writes, 0, nullptr);
    }
}

// -------------------------------------------------------------------- frame

VkCommandBuffer Renderer3D::beginFrame() {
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

    frameStarted_ = true;
    setSceneViewport({{0, 0}, swapchain_->extent()});
    return cmd;
}

void Renderer3D::setSceneViewport(VkRect2D rect) {
    if (!frameStarted_) return;
    const auto full = swapchain_->extent();
    rect.offset.x = std::clamp(rect.offset.x, 0, static_cast<int>(full.width) - 1);
    rect.offset.y = std::clamp(rect.offset.y, 0, static_cast<int>(full.height) - 1);
    rect.extent.width = std::clamp(rect.extent.width, 1u, full.width - rect.offset.x);
    rect.extent.height = std::clamp(rect.extent.height, 1u, full.height - rect.offset.y);
    VkViewport viewport{float(rect.offset.x), float(rect.offset.y),
                        float(rect.extent.width), float(rect.extent.height), 0.0f, 1.0f};
    sceneAspect_ = viewport.width / viewport.height;
    vkCmdSetViewport(currentCommandBuffer(), 0, 1, &viewport);
    vkCmdSetScissor(currentCommandBuffer(), 0, 1, &rect);
}

void Renderer3D::renderSprites(Scene& scene, Entity* camera) {
    if (!spriteBatch_) {
        spritePipeline_ = std::make_unique<SpritePipeline>(
            ctx_->device, textureSetLayout_, assetPath("shaders/sprite.vert.spv"),
            assetPath("shaders/sprite.frag.spv"), swapchain_->renderPass());
        spriteBatch_ = std::make_unique<SpriteBatch>(ctx_->device, MAX_FRAMES_IN_FLIGHT,
            [this](auto size, auto usage, auto flags, auto& buffer, auto& memory) {
                ctx_->createBuffer(size, usage, flags, buffer, memory);
            });
    }

    Camera2D view;
    if (camera) {
        view.Position = glm::vec2(camera->worldMatrix(true)[3]);
        view.OrthoSize = std::max(0.01f, camera->get<CameraComponent>()->orthoSize);
    }
    auto cmd = currentCommandBuffer();
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, spritePipeline_->GetHandle());
    spriteBatch_->Begin(cmd, frameIndex_, spritePipeline_->GetLayout(), view, sceneAspect_);

    // Preserve insertion order within each layer, including transparent sprites.
    struct Draw { const Entity* entity; const SpriteComponent* sprite; };
    std::vector<Draw> draws;
    draws.reserve(scene.entities().size());
    scene.forEach<SpriteComponent>([&](Entity& entity, SpriteComponent& sprite) {
        draws.push_back({&entity, &sprite});
    });
    std::stable_sort(draws.begin(), draws.end(), [](const Draw& a, const Draw& b) {
        return a.sprite->layer < b.sprite->layer;
    });
    for (auto [entity, sprite] : draws) {
        auto& texture = sprite->texture ? sprite->texture : whiteTexture_;
        spriteBatch_->DrawQuad(entity->worldMatrix(true), sprite->color, texture->descriptorSet());
    }
    spriteBatch_->End();
}

void Renderer3D::renderScene(Scene& scene) {
    if (!frameStarted_) return;
    VkCommandBuffer cmd = commandBuffers_[frameIndex_];

    Entity* overrideCam = cameraOverride_ ? scene.find(cameraOverride_) : nullptr;
    if (overrideCam && !overrideCam->has<CameraComponent>()) overrideCam = nullptr;
    Entity* camEntity = overrideCam ? overrideCam : scene.primaryCamera();
    if (scene.is2D) return renderSprites(scene, camEntity);

    // ---- build the global UBO -------------------------------------------
    GlobalUBO ubo{};
    float fov = 60.0f, nearClip = 0.1f, farClip = 500.0f;
    glm::vec3 camPos{4.0f, 4.0f, 8.0f};

    if (camEntity) {
        const glm::mat4 pose = camEntity->worldPose();
        const auto* cam = camEntity->get<CameraComponent>();
        ubo.view = glm::inverse(pose);
        fov = cam->fov;
        nearClip = cam->nearClip;
        farClip = cam->farClip;
        camPos = glm::vec3(pose[3]);
    } else {
        ubo.view = glm::lookAt(camPos, glm::vec3{0.0f}, glm::vec3{0, 1, 0});
    }

    ubo.proj = glm::perspective(glm::radians(fov), sceneAspect_, nearClip, farClip);
    ubo.proj[1][1] *= -1.0f; // GLM is GL-style; Vulkan clip space flips Y
    ubo.camPos = glm::vec4(camPos, 1.0f);
    ubo.ambient = glm::vec4(ambientLight, 1.0f);

    int lightCount = 0;
    scene.forEach<LightComponent>([&](Entity& e, LightComponent& light) {
        if (lightCount >= MAX_LIGHTS) return;
        GpuLight& g = ubo.lights[lightCount++];
        const glm::mat4 pose = e.worldPose();
        g.position = glm::vec4(glm::vec3(pose[3]), static_cast<float>(light.type));
        g.color = glm::vec4(light.color, light.intensity);
        g.direction = glm::vec4(-glm::vec3(pose[2]), light.range);
        g.cone = glm::vec4(std::cos(glm::radians(light.innerAngle)),
                           std::cos(glm::radians(light.outerAngle)), 0.0f, 0.0f);
    });
    ubo.lightCount = lightCount;

    std::memcpy(uboMapped_[frameIndex_], &ubo, sizeof(ubo));

    // ---- draw all mesh renderers, grouped by shader ----------------------
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                            &globalSets_[frameIndex_], 0, nullptr);

    // Set 2 always holds a texture; materials without one get the 1x1 white.
    VkDescriptorSet boundTexture = VK_NULL_HANDLE;
    auto bindTexture = [&](const Material& m) {
        VkDescriptorSet set =
            (m.texture ? m.texture : whiteTexture_)->descriptorSet();
        if (set != boundTexture) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_,
                                    2, 1, &set, 0, nullptr);
            boundTexture = set;
        }
    };

    const std::string* boundShader = nullptr;
    scene.forEach<MeshRendererComponent>([&](Entity& e, MeshRendererComponent& mr) {
        if (!mr.mesh) return;

        auto it = pipelines_.find(mr.material.shader);
        if (it == pipelines_.end()) it = pipelines_.find("basic");
        if (!boundShader || *boundShader != it->first) {
            it->second->bind(cmd);
            boundShader = &it->first;
        }
        bindTexture(mr.material);

        PushData push{};
        push.model = e.worldMatrix();
        push.albedo = mr.material.albedo;
        push.params = glm::vec4(mr.material.shininess, mr.material.specular,
                                mr.material.uvScale, 0.0f);
        vkCmdPushConstants(cmd, pipelineLayout_,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushData), &push);

        mr.mesh->bind(cmd);
        mr.mesh->draw(cmd);
    });

    // ---- skinned meshes: bone palette per draw via dynamic UBO offset -----
    uint32_t skinnedDrawn = 0;
    const std::string* boundSkinnedShader = nullptr;
    scene.forEach<SkinnedMeshRendererComponent>([&](Entity& e,
                                                    SkinnedMeshRendererComponent& smr) {
        if (!smr.model) return;
        if (skinnedDrawn >= kMaxSkinnedDraws) return; // over budget: dropped

        const uint32_t offset = skinnedDrawn * static_cast<uint32_t>(boneBlockSize_);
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
        bindTexture(smr.material);

        PushData push{};
        push.model = e.worldMatrix();
        push.albedo = smr.material.albedo;
        push.params = glm::vec4(smr.material.shininess, smr.material.specular,
                                smr.material.uvScale, 0.0f);
        vkCmdPushConstants(cmd, pipelineLayout_,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushData), &push);

        smr.model->bind(cmd);
        smr.model->draw(cmd);
        ++skinnedDrawn;
    });
    if (std::getenv("VKE_DEBUG") && frameCounter_ % 120 == 0)
        std::fprintf(stderr, "[vke] frame %ld: skinned drawn = %u\n", frameCounter_,
                     skinnedDrawn);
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

std::shared_ptr<Mesh> Renderer3D::loadMesh(const std::string& source) {
    if (source == "primitive:cube") return primitive(Primitive::Cube);
    if (source == "primitive:sphere") return primitive(Primitive::Sphere);
    if (source == "primitive:plane") return primitive(Primitive::Plane);
    if (source.starts_with("model:")) return loadModel(source.substr(6));
    throw std::runtime_error("Unknown mesh '" + source + "'");
}

std::shared_ptr<Mesh> Renderer3D::loadModel(const std::string& modelPath) {
    const std::string resolved = resolvePath(modelPath);
    if (auto it = models_.find(resolved); it != models_.end()) return it->second;
    std::shared_ptr<Mesh> mesh;
    if (resolved.size() >= 4 && resolved.compare(resolved.size() - 4, 4, ".glb") == 0)
        mesh = Mesh::loadGLB(*ctx_, resolved);
    else
        mesh = Mesh::loadOBJ(*ctx_, resolved);
    mesh->source = "model:" + modelPath;
    models_[resolved] = mesh;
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

std::shared_ptr<Texture> Renderer3D::loadTexture(const std::string& texturePath) {
    const std::string resolved = resolvePath(texturePath);
    if (auto it = textures_.find(resolved); it != textures_.end()) return it->second;
    if (textures_.size() >= kMaxTextures) {
        // Make room by dropping textures nothing uses any more.
        waitIdle();
        std::erase_if(textures_, [](const auto& entry) { return entry.second.use_count() == 1; });
    }
    if (textures_.size() >= kMaxTextures)
        throw std::runtime_error("Texture budget exhausted (" +
                                 std::to_string(kMaxTextures) + ")");
    auto tex = std::make_shared<Texture>(*ctx_, descriptorPool_, textureSetLayout_,
                                         resolved);
    textures_[resolved] = tex;
    return tex;
}

std::shared_ptr<SkinnedModel> Renderer3D::loadSkinnedModel(
    const std::string& modelPath,
    const std::function<bool(const std::string&)>& nodeFilter) {
    const std::string resolved = resolvePath(modelPath);
    if (auto it = skinnedModels_.find(resolved); it != skinnedModels_.end())
        return it->second;
    auto model = std::make_shared<SkinnedModel>(*ctx_, resolved, nodeFilter);
    skinnedModels_[resolved] = model;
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
