#include "vke/Renderer3D.hpp"

#include "PortalViews.hpp"
#include "vke/Portal.hpp"
#include "vke/Tilemap.hpp"

#include "vke/Window.hpp"
#include "SpriteBatch.h"
#include "SpritePipeline.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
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
    registerShader("tiled", "shaders/basic.vert.spv", "shaders/tiled.frag.spv");
    registerSkinnedShader("skinned", "shaders/skinned.vert.spv", "shaders/basic.frag.spv");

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
        // A live reload may temporarily own two complete sets of textures.
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kMaxTextures + 1}, // +1: white
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT; // see Texture
    poolInfo.poolSizeCount = 3;
    poolInfo.pPoolSizes = poolSizes;
    poolInfo.maxSets = 2 * MAX_FRAMES_IN_FLIGHT + 2 * kMaxTextures + 1;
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
    portalCommands_ = VK_NULL_HANDLE;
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

void Renderer3D::renderSprites(Scene& scene, Entity* camera) {
    if (!spriteBatch_) {
        spritePipeline_ = std::make_unique<SpritePipeline>(
            ctx_->device, textureSetLayout_, assetPath("shaders/sprite.vert.spv"),
            assetPath("shaders/sprite_srgb.frag.spv"), swapchain_->renderPass());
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

    // Keep insertion order within each layer, including transparent sprites.
    // Cull before batching, so a long scrolling map never uses up the visible
    // sprite budget with offscreen cells.
    struct Draw {
        int layer;
        glm::mat4 model;
        glm::vec4 color, uv;
        VkDescriptorSet texture;
    };
    std::vector<Draw> draws;
    draws.reserve(scene.entities().size());
    const glm::vec2 halfView = view.OrthoSize * glm::vec2(sceneAspect_, 1.f);
    auto add = [&](int layer, const glm::mat4& model, glm::vec4 color, const Texture& texture,
                   glm::vec4 uv = {0, 0, 1, 1}) {
        // Keep one over the limit to let SpriteBatch issue its usual warning.
        if (draws.size() > SpriteBatch::MaxQuads) return;
        const auto half = (glm::abs(glm::vec2(model[0])) + glm::abs(glm::vec2(model[1]))) * .5f;
        const auto distance = glm::abs(glm::vec2(model[3]) - view.Position);
        if (glm::any(glm::greaterThan(distance, halfView + half))) return;
        draws.push_back({layer, model, color, uv, texture.descriptorSet()});
    };
    for (const auto& entity : scene.entities()) {
        if (auto* map = entity->get<TilemapComponent>()) {
            const auto pose = entity->worldMatrix(true);
            forEachTileRun(*map, [&](const Tile& tile, glm::vec2 center, glm::vec2 size) {
                const auto model = glm::scale(glm::translate(pose, glm::vec3(center, 0)), glm::vec3(size, 1));
                add(map->layer, model, tile.color, *whiteTexture_);
            });
        }
        if (auto* sprite = entity->get<SpriteComponent>()) {
            const auto& texture = sprite->texture ? sprite->texture : whiteTexture_;
            const auto* animation = entity->get<SpriteAnimationComponent>();
            const auto uv = animation ? animation->uv(texture->width(), texture->height()) : glm::vec4(0, 0, 1, 1);
            add(sprite->layer, entity->worldMatrix(true), sprite->color, *texture, uv);
        }
        if (auto* effect = entity->get<ParticleEmitterComponent>()) {
            for (const auto& p : effect->particles) {
                const auto model = glm::scale(glm::translate(glm::mat4{1}, p.position), glm::vec3(effect->size));
                auto color = effect->color;
                color.a *= 1.f - std::clamp(p.age / std::max(.001f, effect->lifetime), 0.f, 1.f);
                add(effect->layer, model, color, *whiteTexture_);
            }
        }
    }
    std::stable_sort(draws.begin(), draws.end(), [](const Draw& a, const Draw& b) {
        return a.layer < b.layer;
    });
    for (const Draw& draw : draws)
        spriteBatch_->DrawQuad(draw.model, draw.color, draw.texture, draw.uv);
    spriteBatch_->End();
}

// ------------------------------------------------------------- scene drawing

struct Renderer3D::View {
    glm::mat4 view{1}, proj{1}; // without the clipping of portal views
    glm::vec3 eye{0};
    VkRect2D area{};            // what can be seen of it, in pixels
    glm::vec4 clip{0};          // a portal view starts at the plane it comes out of
    const Entity* entry = nullptr; // the portal this is seen through
    int depth = 0;                 // how many portals away from the player
    bool editor = false;           // shows what the player would not see
};

struct Renderer3D::DrawList {
    struct Item {
        const Pipeline* pipeline;
        const Material* material;
        const Mesh* mesh;           // or
        const SkinnedModel* model;
        uint32_t bones = 0;         // offset of the palette
        glm::mat4 transform;
        Visibility visibility = Visibility::Everywhere;
        uint64_t through = 0;       // a copy, where something comes out of this portal's exit
    };
    std::vector<Item> items;
    std::vector<const Entity*> portals;
};

Renderer3D::DrawList Renderer3D::collect(Scene& scene) {
    DrawList list;
    for (const auto& e : scene.entities())
        if (const auto* portal = e->get<PortalComponent>(); portal && portal->open > 0) list.portals.push_back(e.get());

    // Whatever is halfway through a portal is also at the other side.
    auto add = [&](const Entity& e, DrawList::Item item) {
        list.items.push_back(item);
        if (list.portals.empty()) return;
        for (const Entity* body = &e; body; body = body->parent()) {
            const auto* rb = body->get<RigidBodyComponent>();
            if (!rb) continue;
            const Entity* entry = rb->through ? scene.findByUuid(rb->through) : nullptr;
            const Entity* exit = entry ? portalExit(scene, *entry) : nullptr;
            if (!exit) return;
            item.transform = portalPassage(*entry, *exit) * item.transform;
            item.through = rb->through;
            list.items.push_back(item);
            return;
        }
    };
    scene.forEach<MeshRendererComponent>([&](Entity& e, MeshRendererComponent& mr) {
        if (!mr.mesh) return;
        auto it = pipelines_.find(mr.material.shader);
        if (it == pipelines_.end()) it = pipelines_.find("basic");
        add(e, {it->second.get(), &mr.material, mr.mesh.get(), nullptr, 0, e.worldMatrix(), mr.visibility, 0});
    });
    // Bone palettes go into one dynamic-offset buffer, once per frame.
    uint32_t skinned = 0;
    scene.forEach<SkinnedMeshRendererComponent>([&](Entity& e, SkinnedMeshRendererComponent& smr) {
        if (!smr.model || skinned >= kMaxSkinnedDraws) return; // over budget: dropped
        auto it = skinnedPipelines_.find(smr.material.shader);
        if (it == skinnedPipelines_.end()) it = skinnedPipelines_.find("skinned");
        if (it == skinnedPipelines_.end()) return;
        const uint32_t offset = skinned++ * static_cast<uint32_t>(boneBlockSize_);
        smr.model->computePalette(smr.clip, smr.time,
                                  reinterpret_cast<glm::mat4*>(static_cast<char*>(boneMapped_[frameIndex_]) + offset));
        add(e, {it->second.get(), &smr.material, nullptr, smr.model.get(), offset, e.worldMatrix(), Visibility::Everywhere, 0});
    });
    if (std::getenv("VKE_DEBUG") && frameCounter_ % 120 == 0)
        std::fprintf(stderr, "[vke] frame %ld: skinned drawn = %u\n", frameCounter_, skinned);
    return list;
}

void Renderer3D::drawList(VkCommandBuffer cmd, VkDescriptorSet globals, const DrawList& list, const View& view) {
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &globals, 0, nullptr);
    const Pipeline* boundPipeline = nullptr;
    VkDescriptorSet boundTexture = VK_NULL_HANDLE;
    for (const auto& item : list.items) {
        // Something of the player's own that reaches through a portal belongs
        // to the view through that portal, not to views from elsewhere.
        const bool own = item.through && view.entry && view.depth == 1 && item.through == view.entry->uuid();
        if (item.visibility == Visibility::MainView && view.depth > 0 && !own) continue;
        if (item.visibility == Visibility::PortalViews && !view.editor && (view.depth == 0 || own)) continue;

        if (item.pipeline != boundPipeline) (boundPipeline = item.pipeline)->bind(cmd);
        // Set 2 always holds a texture; materials without one get the 1x1 white.
        const VkDescriptorSet texture = (item.material->texture ? item.material->texture : whiteTexture_)->descriptorSet();
        if (texture != boundTexture) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 2, 1, &texture, 0, nullptr);
            boundTexture = texture;
        }
        PushData push{};
        push.model = item.transform;
        push.albedo = item.material->albedo;
        push.params = glm::vec4(item.material->shininess, item.material->specular, item.material->uvScale, 0.0f);
        vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushData), &push);
        if (item.mesh) {
            item.mesh->bind(cmd);
            item.mesh->draw(cmd);
        } else {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1, 1, &boneSets_[frameIndex_],
                                    1, &item.bones);
            item.model->bind(cmd);
            item.model->draw(cmd);
        }
    }
}

namespace {

// The pixels a portal covers, within what is visible. Empty when it cannot be
// seen from there.
VkRect2D portalArea(const Entity& portal, const glm::mat4& viewProj, const glm::vec3& eye, const glm::vec4& clip,
                    const VkRect2D& viewport, const VkRect2D& visible) {
    const auto& p = *portal.get<PortalComponent>();
    const glm::mat4 pose = portal.worldPose();
    if (glm::dot(eye - glm::vec3(pose[3]), glm::vec3(pose[2])) <= 0) return {};
    glm::vec2 lo(1e9f), hi(-1e9f);
    int behindEye = 0, cut = 0;
    for (int i = 0; i < 4; ++i) {
        const glm::vec4 corner = pose * glm::vec4((i & 1 ? .5f : -.5f) * p.size.x, (i & 2 ? .5f : -.5f) * p.size.y, 0, 1);
        if (clip != glm::vec4(0) && glm::dot(clip, corner) <= .001f) ++cut;
        const glm::vec4 at = viewProj * corner;
        if (at.w < .01f) {
            ++behindEye;
            continue;
        }
        const glm::vec2 pixel = (glm::vec2(at) / at.w * .5f + .5f) * glm::vec2(viewport.extent.width, viewport.extent.height) +
                                glm::vec2(viewport.offset.x, viewport.offset.y);
        lo = glm::min(lo, pixel);
        hi = glm::max(hi, pixel);
    }
    if (behindEye == 4 || cut == 4) return {};
    if (behindEye) return visible; // very close: anywhere
    const int x0 = std::max(int(std::floor(std::max(lo.x, -1e6f))) - 1, visible.offset.x);
    const int y0 = std::max(int(std::floor(std::max(lo.y, -1e6f))) - 1, visible.offset.y);
    const int x1 = std::min(int(std::ceil(std::min(hi.x, 1e6f))) + 1, visible.offset.x + int(visible.extent.width));
    const int y1 = std::min(int(std::ceil(std::min(hi.y, 1e6f))) + 1, visible.offset.y + int(visible.extent.height));
    if (x1 <= x0 || y1 <= y0) return {};
    return {{x0, y0}, {uint32_t(x1 - x0), uint32_t(y1 - y0)}};
}

// Moves the near plane of a projection onto `plane` (in world space), to cut
// away the wall between a virtual camera and the portal it looks out of.
glm::mat4 clippedAt(glm::mat4 proj, const glm::mat4& view, const glm::vec4& plane) {
    glm::vec4 c = glm::transpose(glm::inverse(view)) * plane;
    c.w = std::min(c.w, -.003f);
    const glm::vec4 inClip = glm::transpose(glm::inverse(proj)) * c;
    const glm::vec4 corner = glm::inverse(proj) * glm::vec4(glm::sign(inClip.x), glm::sign(inClip.y), 1, 1);
    const glm::vec4 rowW(proj[0][3], proj[1][3], proj[2][3], proj[3][3]);
    const glm::vec4 rowZ = c * (glm::dot(rowW, corner) / glm::dot(c, corner));
    for (int i = 0; i < 4; ++i) proj[i][2] = rowZ[i];
    return proj;
}

} // namespace

std::vector<Renderer3D::SeenPortal> Renderer3D::drawPortalViews(Scene& scene, const DrawList& list, const View& view,
                                                                int depth) {
    std::vector<SeenPortal> seen;
    for (const Entity* portal : list.portals) {
        const VkRect2D area = portalArea(*portal, view.proj * view.view, view.eye, view.clip, sceneRect_, view.area);
        if (!area.extent.width) continue;
        seen.push_back({portal, -1});
        const Entity* exit = portalExit(scene, *portal);
        if (!exit || depth <= 0) continue;

        const glm::mat4 passage = portalPassage(*portal, *exit), out = exit->worldPose();
        const glm::vec3 normal(out[2]);
        View next;
        next.view = view.view * glm::inverse(passage);
        next.proj = view.proj;
        next.eye = passage * glm::vec4(view.eye, 1);
        next.area = area;
        next.clip = glm::vec4(normal, -glm::dot(normal, glm::vec3(out[3])));
        next.entry = portal;
        next.depth = view.depth + 1;
        next.editor = view.editor;

        GlobalUBO ubo = globals_;
        ubo.view = next.view;
        ubo.proj = clippedAt(next.proj, next.view, next.clip);
        ubo.camPos = glm::vec4(next.eye, 1);
        const VkDescriptorSet globals = portals_->globals(ubo);
        if (!globals) continue; // too many views this frame

        // Portals within this view have to be finished first.
        const auto inner = drawPortalViews(scene, list, next, depth - 1);
        const int target = portals_->acquire();
        VkCommandBuffer cmd = portals_->beginView(target, area, clearColor);
        const VkViewport viewport{float(sceneRect_.offset.x), float(sceneRect_.offset.y), float(sceneRect_.extent.width),
                                  float(sceneRect_.extent.height), 0, 1};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &area);
        drawList(cmd, globals, list, next);
        drawPortals(cmd, inner);
        portals_->endView();
        for (const SeenPortal& s : inner)
            if (s.target >= 0) portals_->release(s.target);
        seen.back().target = target;
    }
    return seen;
}

void Renderer3D::drawPortals(VkCommandBuffer cmd, const std::vector<SeenPortal>& portals) {
    if (portals.empty()) return;
    static const auto start = std::chrono::steady_clock::now();
    const float time = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
    const auto plane = primitive(Primitive::Plane);
    portals_->pipeline().bind(cmd);
    plane->bind(cmd);
    for (const SeenPortal& s : portals) {
        const auto& p = *s.portal->get<PortalComponent>();
        const VkDescriptorSet texture = s.target >= 0 ? portals_->texture(s.target) : whiteTexture_->descriptorSet();
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 2, 1, &texture, 0, nullptr);
        PushData push{};
        const float open = std::clamp(p.open, 0.f, 1.f);
        push.model = glm::scale(s.portal->worldPose(), glm::vec3(p.size * open, 1));
        push.albedo = glm::vec4(p.color, s.target >= 0 ? 1.f : 0.f);
        push.params.x = time;
        vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushData), &push);
        plane->draw(cmd);
    }
}

void Renderer3D::renderScene(Scene& scene) {
    if (!frameStarted_) return;
    VkCommandBuffer cmd = commandBuffers_[frameIndex_];

    Entity* overrideCam = cameraOverride_ ? scene.find(cameraOverride_) : nullptr;
    if (overrideCam && !overrideCam->has<CameraComponent>()) overrideCam = nullptr;
    Entity* camEntity = overrideCam ? overrideCam : scene.primaryCamera();
    if (scene.is2D) return renderSprites(scene, camEntity);

    // ---- build the global UBO -------------------------------------------
    globals_ = {};
    GlobalUBO& ubo = globals_;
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

    // ---- draw ------------------------------------------------------------
    const DrawList list = collect(scene);
    View view;
    view.view = ubo.view;
    view.proj = ubo.proj;
    view.eye = camPos;
    view.area = sceneRect_;
    view.editor = overrideCam != nullptr;
    std::vector<SeenPortal> portals;
    if (!list.portals.empty()) {
        if (!portals_)
            portals_ = std::make_unique<PortalViews>(*ctx_, swapchain_->renderPass(), pipelineLayout_, globalSetLayout_,
                                                     textureSetLayout_, swapchain_->imageFormat(), swapchain_->extent());
        portals_->begin(frameIndex_);
        portals = drawPortalViews(scene, list, view, portalDepth);
        portalCommands_ = portals_->end();
    }
    drawList(cmd, globalSets_[frameIndex_], list, view);
    drawPortals(cmd, portals);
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

    VkResult result = swapchain_->submitAndPresent(cmd, frameIndex_, imageIndex_, portalCommands_);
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
    if (portals_) portals_->resize(swapchain_->extent());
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
    if (name == "basic" || name == "tiled") return;
    waitIdle();
    pipelines_.erase(name);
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
                                                  readSpirv(resolvePath(vertSpvPath)),
                                                  readSpirv(resolvePath(fragSpvPath)));
}

void Renderer3D::registerSkinnedShader(const std::string& name,
                                       const std::string& vertSpvPath,
                                       const std::string& fragSpvPath) {
    skinnedPipelines_[name] = std::make_unique<Pipeline>(*ctx_, swapchain_->renderPass(),
                                                         pipelineLayout_,
                                                         readSpirv(resolvePath(vertSpvPath)),
                                                         readSpirv(resolvePath(fragSpvPath)),
                                                         PipelineOptions{.skinned = true});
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
    auto model = std::make_shared<SkinnedModel>(*ctx_, resolved, nodeFilter);
    skinnedModels_[resolved] = model;
    return model;
}

void Renderer3D::setPostProcessShader(const std::string& vertSpvPath,
                                      const std::string& fragSpvPath) {
    const Spirv vert = readSpirv(resolvePath(vertSpvPath)), frag = readSpirv(resolvePath(fragSpvPath));
    waitIdle(); // a previous post pipeline/target may still be in flight
    post_ = std::make_unique<PostProcess>(*ctx_, swapchain_->renderPass(),
                                          swapchain_->imageFormat(),
                                          swapchain_->extent(),
                                          vert, frag);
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
