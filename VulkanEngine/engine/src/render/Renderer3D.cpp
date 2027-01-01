#include "vke/Renderer3D.hpp"

#include "PortalViews.hpp"
#include "Shader.hpp"
#include "ShadowMaps.hpp"
#include "SpriteLights.hpp"
#include "../scene/SpriteShadows.hpp"
#include "vke/Tilemap.hpp"

#include "vke/Window.hpp"
#include "CameraView.hpp"
#include "SpritePipeline.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <unordered_set>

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
    // simply ignored): globals, bone palette, albedo texture, shadow maps,
    // normal texture.
    const VkDescriptorSetLayout setLayouts[] = {globalSetLayout_, boneSetLayout_, textureSetLayout_,
                                                textureSetLayout_, textureSetLayout_};
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 5;
    layoutInfo.pSetLayouts = setLayouts;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;
    VK_CHECK(vkCreatePipelineLayout(ctx_->device, &layoutInfo, nullptr, &pipelineLayout_));

    const unsigned char white[4] = {255, 255, 255, 255};
    whiteTexture_ = std::make_shared<Texture>(*ctx_, descriptorPool_, textureSetLayout_,
                                              white, 1, 1);
    // Something for shaders to read until a light needs a real one.
    shadowPass_ = ShadowMaps::createPass(*ctx_);
    shadows_ = std::make_unique<ShadowMaps>(*ctx_, shadowPass_, textureSetLayout_, 1, 1);

    // Command buffers, two per frame in flight.
    commandBuffers_.resize(2 * MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = ctx_->commandPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = static_cast<uint32_t>(commandBuffers_.size());
    VK_CHECK(vkAllocateCommandBuffers(ctx_->device, &allocInfo, commandBuffers_.data()));

    registerShader("basic", "shaders/instanced.vert.spv", "shaders/basic.frag.spv");
    registerShader("tiled", "shaders/instanced.vert.spv", "shaders/tiled.frag.spv");
    registerSkinnedShader("skinned", "shaders/skinned.vert.spv", "shaders/basic.frag.spv");
    particles_ = makeShader("shaders/particle.vert.spv", "shaders/particle.frag.spv",
                            {.positionOnly = true, .instanced = true});
    cutout_ = readSpirv(assetPath("shaders/cutout.frag.spv"));

    if (const char* shot = std::getenv("VKE_SCREENSHOT")) {
        screenshotPath_ = shot;
        if (const char* at = std::getenv("VKE_SCREENSHOT_FRAME"))
            screenshotAtFrame_ = std::max(1, std::atoi(at));
    }
}

Renderer3D::~Renderer3D() {
    waitIdle();
    portals_.reset();
    spriteBatch_.reset();
    spritePipeline_.reset();
    litSprites_.reset();
    spriteLights_.reset();
    vkDestroyQueryPool(ctx_->device, timestamps_, nullptr);
    nextPost_.reset();
    post_.reset();
    primitives_.clear();
    models_.clear();
    skinnedModels_.clear();
    textures_.clear();
    whiteTexture_.reset();
    shaders_.clear();
    skinnedShaders_.clear();
    particles_.reset();
    shadows_.reset();
    vkDestroyRenderPass(ctx_->device, shadowPass_, nullptr);
    vkDestroyRenderPass(ctx_->device, colorOnlyPass_, nullptr);
    vkDestroyPipelineLayout(ctx_->device, pipelineLayout_, nullptr);
    for (size_t i = 0; i < uboBuffers_.size(); ++i) {
        vkDestroyBuffer(ctx_->device, uboBuffers_[i], nullptr);
        vkFreeMemory(ctx_->device, uboMemory_[i], nullptr);
    }
    for (auto& chunks : instances_)
        for (auto& chunk : chunks) {
            vkDestroyBuffer(ctx_->device, chunk.buffer, nullptr);
            vkFreeMemory(ctx_->device, chunk.memory, nullptr);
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
    // Set layout: binding 0 = global UBO, visible to both shader stages. Its
    // offset selects one block of globals (a camera and up to 8 lights).
    VkDescriptorSetLayoutBinding uboBinding{};
    uboBinding.binding = 0;
    uboBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    uboBinding.descriptorCount = 1;
    uboBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &uboBinding;
    VK_CHECK(vkCreateDescriptorSetLayout(ctx_->device, &layoutInfo, nullptr, &globalSetLayout_));

    const VkDeviceSize align =
        std::max<VkDeviceSize>(ctx_->properties.limits.minUniformBufferOffsetAlignment, 16);
    globalBlockSize_ = static_cast<uint32_t>((sizeof(GlobalUBO) + align - 1) / align * align);

    // Per-frame UBO buffers, persistently mapped.
    uboBuffers_.resize(MAX_FRAMES_IN_FLIGHT);
    uboMemory_.resize(MAX_FRAMES_IN_FLIGHT);
    uboMapped_.resize(MAX_FRAMES_IN_FLIGHT);
    for (int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        ctx_->createBuffer(VkDeviceSize(globalBlockSize_) * kMaxGlobals, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           uboBuffers_[i], uboMemory_[i]);
        VK_CHECK(vkMapMemory(ctx_->device, uboMemory_[i], 0, VK_WHOLE_SIZE, 0, &uboMapped_[i]));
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

    // Sets 2 to 4: one combined image sampler each.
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

    const VkDescriptorPoolSize poolSizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 2 * MAX_FRAMES_IN_FLIGHT},
        // A live reload may temporarily own two complete sets of textures, and
        // models bring their own.
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * kMaxTextures},
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT; // see Texture
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = poolSizes;
    poolInfo.maxSets = 2 * MAX_FRAMES_IN_FLIGHT + 4 * kMaxTextures;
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
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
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

void Renderer3D::measureTime() {
    if (timestamps_) return;
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(ctx_->physicalDevice, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(ctx_->physicalDevice, &count, families.data());
    if (!families[ctx_->graphicsFamily].timestampValidBits || !(ctx_->properties.limits.timestampPeriod > 0)) return;
    VkQueryPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = 3 * MAX_FRAMES_IN_FLIGHT;
    VK_CHECK(vkCreateQueryPool(ctx_->device, &info, nullptr, &timestamps_));
}

VkCommandBuffer Renderer3D::beginFrame() {
    const auto before = std::chrono::steady_clock::now();
    VkResult result = swapchain_->acquireNextImage(frameIndex_, &imageIndex_);
    timing_.waited = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - before).count();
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

    if (timestamps_) {
        // The fence has just told that this frame's last commands are done.
        const uint32_t first = 3 * frameIndex_;
        uint64_t at[3] = {};
        if (timed_[frameIndex_] &&
            vkGetQueryPoolResults(ctx_->device, timestamps_, first, timedEarly_[frameIndex_] ? 3 : 2, sizeof(at), at, sizeof(at[0]),
                                  VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
            timing_.gpu = float(at[1] - at[timedEarly_[frameIndex_] ? 2 : 0]) * ctx_->properties.limits.timestampPeriod * 1e-6f;
        vkCmdResetQueryPool(cmd, timestamps_, first, 2);
        // Both at the bottom: from the end of the previous frame to the end of this one.
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps_, first);
        timed_[frameIndex_] = true;
        timedEarly_[frameIndex_] = false;
    }

    VkClearValue clears[4]{};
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
    rpInfo.clearValueCount = activeDataPass() ? 4 : 2;
    rpInfo.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);

    frameStarted_ = true;
    earlyStarted_ = false;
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
    sceneRect_ = rect;
    vkCmdSetViewport(currentCommandBuffer(), 0, 1, &viewport);
    vkCmdSetScissor(currentCommandBuffer(), 0, 1, &rect);
}

// The light on a 2D scene. False if it has none, and is drawn as it is.
bool Renderer3D::drawSpriteLights(Scene& scene, const glm::mat4& viewProjection, const glm::vec2& center, const glm::vec2& halfView) {
    bool any = false;
    scene.forAll<LightComponent>([&](Entity&, LightComponent&) { any = true; }); // dark when all are switched off
    if (!any) return false;
    glm::vec3 ambient = ambientLight;
    std::vector<SpriteLight> lights;
    scene.forEach<LightComponent>([&](Entity& e, LightComponent& light) {
        const glm::vec3 color = light.color * light.intensity;
        if (color == glm::vec3(0)) return;
        if (light.type == LightComponent::Type::Directional) {
            ambient += color;
            return;
        }
        const glm::mat4 pose = e.worldMatrix(true);
        SpriteLight lamp;
        lamp.position = glm::vec2(pose[3]);
        lamp.range = std::clamp(light.range, 1e-3f, 1e6f);
        lamp.color = color;
        // Out of view, or nowhere if a script calculated a place that is no number.
        if (!(glm::length(glm::max(glm::abs(lamp.position - center) - halfView, glm::vec2(0))) <= lamp.range)) return;
        if (light.type == LightComponent::Type::Spot) {
            const glm::vec2 x(pose[0]);
            if (glm::length(x) > 0) lamp.direction = glm::normalize(x);
            lamp.cone = {std::cos(glm::radians(light.innerAngle)), std::cos(glm::radians(light.outerAngle))};
        }
        if (light.shadows) lamp.shadows = spriteShadows(scene, lamp.position, lamp.range);
        lights.push_back(std::move(lamp));
    });
    if (!spriteLights_) {
        spriteLights_ = std::make_unique<SpriteLights>(*ctx_, textureSetLayout_);
        litSprites_ = std::make_unique<SpritePipeline>(
            ctx_->device, textureSetLayout_, assetPath("shaders/sprite.vert.spv"), assetPath("shaders/sprite_lit.frag.spv"),
            swapchain_->renderPass(), SpritePipelineConfig{.Samples = SCENE_SAMPLES, .Textures = 2});
    }
    stats_.triangles += spriteLights_->draw(earlyCommands(), frameIndex_, swapchain_->extent(), sceneRect_, viewProjection, ambient, lights);
    for (const SpriteLight& light : lights) stats_.draws += light.shadows.empty() ? 2 : 3;
    return true;
}

void Renderer3D::renderSprites(Scene& scene, Entity* camera) {
    stats_ = {};
    if (!spriteBatch_) {
        spritePipeline_ = std::make_unique<SpritePipeline>(
            ctx_->device, textureSetLayout_, assetPath("shaders/sprite.vert.spv"),
            assetPath("shaders/sprite_srgb.frag.spv"), swapchain_->renderPass(),
            SpritePipelineConfig{.Samples = SCENE_SAMPLES});
        spriteBatch_ = std::make_unique<SpriteBatch>(ctx_->device, MAX_FRAMES_IN_FLIGHT,
            [this](auto size, auto usage, auto flags, auto& buffer, auto& memory) {
                ctx_->createBuffer(size, usage, flags, buffer, memory);
            });
    }

    const auto view = spriteCamera(camera);
    const glm::vec2 halfView = view.OrthoSize * glm::vec2(sceneAspect_, 1.f);
    const bool dark = drawSpriteLights(scene, view.GetViewProjection(sceneAspect_), view.Position, halfView);
    const SpritePipeline& pipeline = dark ? *litSprites_ : *spritePipeline_;
    auto cmd = currentCommandBuffer();
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.GetHandle());
    spriteBatch_->Begin(cmd, frameIndex_, pipeline.GetLayout(), view, sceneAspect_);

    // Keep insertion order within each layer, including transparent sprites.
    // Cull before batching, so a long scrolling map never uses up the visible
    // sprite budget with offscreen cells.
    struct Draw {
        int layer;
        bool lit;
        glm::mat4 model;
        glm::vec4 color, uv;
        VkDescriptorSet texture;
    };
    std::vector<Draw> draws;
    draws.reserve(scene.entities().size());
    auto add = [&](int layer, bool lit, const glm::mat4& model, glm::vec4 color, const Texture& texture,
                   glm::vec4 uv = {0, 0, 1, 1}) {
        // Keep one over the limit to let SpriteBatch issue its usual warning.
        if (draws.size() > SpriteBatch::MaxQuads) return;
        const auto half = (glm::abs(glm::vec2(model[0])) + glm::abs(glm::vec2(model[1]))) * .5f;
        const auto distance = glm::abs(glm::vec2(model[3]) - view.Position);
        if (glm::any(glm::greaterThan(distance, halfView + half))) return;
        draws.push_back({layer, lit, model, color, uv, texture.descriptorSet()});
    };
    // The tiles of a map that can be in view.
    auto inView = [&](const TilemapComponent& map, const glm::mat4& pose) -> TileRange {
        glm::vec2 lo(1e30f), hi(-1e30f);
        const glm::mat4 toMap = glm::inverse(pose);
        for (int i = 0; i < 4; ++i) {
            const glm::vec2 corner = view.Position + halfView * glm::vec2(i & 1 ? 1 : -1, i & 2 ? 1 : -1);
            const glm::vec2 at = glm::vec2(toMap * glm::vec4(corner, 0, 1)) / map.tileSize;
            lo = glm::min(lo, at), hi = glm::max(hi, at);
        }
        const auto index = [](float v) { return size_t(std::clamp(v, 0.f, 1e6f)); };
        return {index(lo.x), index(-hi.y), index(hi.x + 2), index(2 - lo.y)};
    };
    for (const auto& entity : scene.entities()) {
        if (!entity->active()) continue;
        if (auto* map = entity->get<TilemapComponent>()) {
            const auto pose = entity->worldMatrix(true);
            if (glm::determinant(glm::mat2(pose)) != 0) forEachTileRun(*map, [&](const Tile& tile, glm::vec2 center, glm::vec2 size) {
                // A run of pictures needs a quad for each of them.
                const int parts = tile.texture ? int(std::lround(size.x / map->tileSize)) : 1;
                const auto& texture = tile.texture ? *tile.texture : *whiteTexture_;
                const auto uv = tile.texture ? sheetUV(tile.columns, tile.rows, tile.frame, texture.width(), texture.height())
                                             : glm::vec4(0, 0, 1, 1);
                size.x /= parts;
                center.x -= size.x * (parts - 1) * .5f;
                for (int i = 0; i < parts; ++i, center.x += size.x)
                    add(map->layer, map->lit, glm::scale(glm::translate(pose, glm::vec3(center, 0)), glm::vec3(size, 1)), tile.color, texture, uv);
            }, inView(*map, pose));
        }
        if (auto* sprite = entity->get<SpriteComponent>()) {
            const auto& texture = sprite->texture ? sprite->texture : whiteTexture_;
            const auto* animation = entity->get<SpriteAnimationComponent>();
            // From the middle of the first texel to that of the last. Textures
            // repeat, so that beyond it the opposite edge would shine through.
            const glm::vec2 half = .5f / glm::vec2(texture->width(), texture->height());
            const auto uv = animation ? animation->uv(texture->width(), texture->height()) : glm::vec4(half, 1.f - half);
            add(sprite->layer, sprite->lit, entity->worldMatrix(true), sprite->color, *texture, uv);
        }
        if (auto* effect = entity->get<ParticleEmitterComponent>()) {
            for (const auto& p : effect->particles) {
                const auto model = glm::scale(glm::translate(glm::mat4{1}, p.position), glm::vec3(effect->size));
                auto color = effect->color;
                color.a *= 1.f - std::clamp(p.age / std::max(.001f, effect->lifetime), 0.f, 1.f);
                add(effect->layer, false, model, color, *whiteTexture_); // they glow, as in 3D
            }
        }
    }
    std::stable_sort(draws.begin(), draws.end(), [](const Draw& a, const Draw& b) {
        return a.layer < b.layer;
    });
    for (const Draw& draw : draws) {
        if (dark) spriteBatch_->SetSecondTexture(draw.lit ? spriteLights_->texture() : whiteTexture_->descriptorSet());
        spriteBatch_->DrawQuad(draw.model, draw.color, draw.texture, draw.uv);
    }
    spriteBatch_->End();
    stats_.objects = spriteBatch_->GetStats().QuadCount;
    stats_.draws += spriteBatch_->GetStats().DrawCalls;
    stats_.triangles += 2 * uint64_t(stats_.objects);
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
    push.camera = postCamera_;
    // The texture spans the whole window. Preserve the scene scissor but
    // map each viewport pixel to the same pixel in the offscreen image.
    VkViewport full{0, 0, push.timeRes.z, push.timeRes.w, 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &full);
    post_->draw(cmd, frameIndex_, push);
    setSceneViewport(sceneRect_);
}

void Renderer3D::endFrame() {
    if (!frameStarted_) return;
    applyPostProcess(); // safety net for apps driving the renderer manually
    VkCommandBuffer cmd = commandBuffers_[frameIndex_];

    vkCmdEndRenderPass(cmd);
    if (timestamps_) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps_, 3 * frameIndex_ + 1);

    ++frameCounter_;
    if (!screenshotPath_.empty() && frameCounter_ == screenshotAtFrame_)
        recordScreenshotCopy(cmd); // outside the render pass, before submit

    VK_CHECK(vkEndCommandBuffer(cmd));

    const VkCommandBuffer early = earlyStarted_ ? commandBuffers_[MAX_FRAMES_IN_FLIGHT + frameIndex_] : VK_NULL_HANDLE;
    if (early) VK_CHECK(vkEndCommandBuffer(early));
    VkResult result = swapchain_->submitAndPresent(cmd, frameIndex_, imageIndex_, early);
    timing_.waited += swapchain_->presentMs();
    if (shotRecorded_) writeScreenshot();
    if (nextPost_) {
        // A reload inside onGui must keep this frame's recorded framebuffer
        // and render pass alive until the submission has actually completed.
        waitIdle();
        post_ = std::move(nextPost_);
    }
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
    toSrc.oldLayout = swapchain_->targetLayout();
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
    toPresent.newLayout = swapchain_->targetLayout();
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
    if (post_) post_->resize();
    if (portals_) portals_->clear();
}

// ----------------------------------------------------------------- resources

void Renderer3D::invalidateAssets(const std::vector<std::string>& paths) {
    waitIdle();
    if (paths.empty()) {
        models_.clear();
        skinnedModels_.clear();
        textures_.clear();
        return;
    }
    for (const auto& relative : paths) {
        // An asset that was just deleted no longer has the same resolvePath.
        const auto absolute = (std::filesystem::path(assetRoot_) / relative).lexically_normal().string();
        auto stale = [&](const auto& pair) {
            std::string_view key = pair.first;
            if (key.starts_with("ui:")) key.remove_prefix(3);
            return key == absolute || std::filesystem::path(key).lexically_normal() == absolute;
        };
        std::erase_if(models_, stale);
        std::erase_if(skinnedModels_, stale);
        std::erase_if(textures_, stale);
    }
}

void Renderer3D::removeShader(const std::string& name) {
    waitIdle();
    if (name != "basic" && name != "tiled") shaders_.erase(name);
    if (name != "skinned") skinnedShaders_.erase(name);
}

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
        mesh = Mesh::loadGLB(*ctx_, resolved, modelTextures());
    else
        mesh = Mesh::loadOBJ(*ctx_, resolved);
    mesh->source = "model:" + modelPath;
    models_[resolved] = mesh;
    return mesh;
}

TextureFactory Renderer3D::modelTextures() {
    return [this](const unsigned char* rgba, uint32_t width, uint32_t height, bool srgb) {
        return std::make_shared<Texture>(*ctx_, descriptorPool_, textureSetLayout_, rgba, width, height, srgb);
    };
}

std::unique_ptr<Renderer3D::Shader> Renderer3D::makeShader(const std::string& vertSpvPath, const std::string& fragSpvPath,
                                                           PipelineOptions options) {
    auto shader = std::make_unique<Shader>();
    const std::string vert = resolvePath(vertSpvPath);
    shader->vert = readSpirv(vert);
    shader->frag = readSpirv(resolvePath(fragSpvPath));
    shader->options = options;
    shader->options.instanced |= vert == assetPath("shaders/instanced.vert.spv");
    // The engine's own vertex shaders keep to the shape of the mesh. Others
    // may move it anywhere.
    shader->insideBounds = std::filesystem::path(vert).parent_path() == assetPath("shaders");
    // Distinguish a location 1 output from the common location 1 normal input.
    std::unordered_set<uint32_t> locationOne;
    const Spirv& code = shader->frag;
    for (size_t at = 5; at < code.size() && code[at] >> 16; at += code[at] >> 16)
        if (at + 3 < code.size()) {
            const auto op = code[at] & 0xffff;
            if (op == 71) { // OpDecorate
                if (code[at + 2] == 34 && code[at + 3] == 2) shader->textures = true;
                if (code[at + 2] == 30 && code[at + 3] == 1) locationOne.insert(code[at + 1]);
            } else if (op == 59 && code[at + 3] == 3 && locationOne.contains(code[at + 2])) // OpVariable Output
                shader->writesData = true;
        }
    pipeline(*shader, Shader::Opaque); // reports a shader the driver rejects now
    return shader;
}

const Pipeline& Renderer3D::pipeline(Shader& shader, int pass, bool cull, bool reversed) {
    auto& made = shader.pipelines[pass + Shader::passes * (int(cull) + 2 * int(reversed))];
    if (!made) {
        PipelineOptions options = shader.options;
        options.cullBackFaces = cull;
        options.reversedDepth = reversed;
        options.transparent = pass == Shader::Transparent || pass == Shader::DataTransparent;
        options.dataPass = pass == Shader::DataOpaque || pass == Shader::DataTransparent;
        options.writeData = pass == Shader::DataOpaque && shader.writesData;
        options.shadow = pass == Shader::Shadow || pass == Shader::CutoutShadow;
        const Spirv& frag = pass == Shader::Shadow ? Spirv{} : pass == Shader::CutoutShadow ? cutout_ : shader.frag;
        auto target = options.dataPass ? activeDataPass() : options.shadow ? shadowPass_ : swapchain_->renderPass();
        if (shader.writesData && !options.dataPass && !options.shadow) {
            // A trailing UNUSED reference is compatible with the color-only
            // pass. Explicitly discard the second output in portals and when
            // the editor's preview is off.
            if (!colorOnlyPass_)
                colorOnlyPass_ = createScenePass(*ctx_, swapchain_->imageFormat(), swapchain_->targetLayout(), false, true);
            target = colorOnlyPass_;
            options.unusedOutput = true;
        }
        made = std::make_unique<Pipeline>(*ctx_, target, pipelineLayout_,
                                          shader.vert, frag, options);
    }
    return *made;
}

void Renderer3D::registerShader(const std::string& name, const std::string& vertSpvPath, const std::string& fragSpvPath) {
    auto shader = makeShader(vertSpvPath, fragSpvPath, {});
    waitIdle(); // the one it replaces may be in use
    shaders_[name] = std::move(shader);
}

void Renderer3D::registerSkinnedShader(const std::string& name, const std::string& vertSpvPath,
                                       const std::string& fragSpvPath) {
    auto shader = makeShader(vertSpvPath, fragSpvPath, {.skinned = true});
    waitIdle();
    skinnedShaders_[name] = std::move(shader);
}

std::shared_ptr<Texture> Renderer3D::loadTexture(const std::string& texturePath) {
    return cachedTexture(texturePath, true);
}

std::shared_ptr<Texture> Renderer3D::loadUITexture(const std::string& texturePath) {
    return cachedTexture(texturePath, false);
}

std::shared_ptr<Texture> Renderer3D::cachedTexture(const std::string& texturePath, bool srgb) {
    const std::string resolved = resolvePath(texturePath);
    const auto key = srgb ? resolved : "ui:" + resolved;
    if (auto it = textures_.find(key); it != textures_.end()) return it->second;
    if (textures_.size() >= kMaxTextures) {
        // Make room by dropping textures nothing uses any more.
        waitIdle();
        std::erase_if(textures_, [](const auto& entry) { return entry.second.use_count() == 1; });
    }
    if (textures_.size() >= kMaxTextures)
        throw std::runtime_error("Texture budget exhausted (" +
                                 std::to_string(kMaxTextures) + ")");
    auto tex = std::make_shared<Texture>(*ctx_, descriptorPool_, textureSetLayout_,
                                         resolved, srgb);
    textures_[key] = tex;
    return tex;
}

std::shared_ptr<SkinnedModel> Renderer3D::loadSkinnedModel(
    const std::string& modelPath,
    const std::function<bool(const std::string&)>& nodeFilter) {
    const std::string resolved = resolvePath(modelPath);
    if (auto it = skinnedModels_.find(resolved); it != skinnedModels_.end())
        return it->second;
    auto model = std::make_shared<SkinnedModel>(*ctx_, resolved, nodeFilter, modelTextures());
    skinnedModels_[resolved] = model;
    return model;
}

void Renderer3D::setPostProcessShader(const std::string& vertSpvPath,
                                      const std::string& fragSpvPath, bool data) {
    const Spirv vert = readSpirv(resolvePath(vertSpvPath)), frag = readSpirv(resolvePath(fragSpvPath));
    auto effect = std::make_unique<PostProcess>(*ctx_, *swapchain_, vert, frag, data);
    if (frameStarted_ && post_) nextPost_ = std::move(effect);
    else {
        waitIdle();
        post_ = std::move(effect);
    }
    postEnabled_ = true;
}

std::vector<std::string> Renderer3D::shaderNames() const {
    std::vector<std::string> names;
    names.reserve(shaders_.size());
    for (const auto& [name, _] : shaders_)
        names.push_back(name);
    return names;
}

} // namespace vke
