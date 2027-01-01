// Drawing a 3D scene: what is visible from where, in which order, and lit by
// what. The rest of Renderer3D (frames, resources) is in Renderer3D.cpp.
#include "CameraView.hpp"
#include "PortalViews.hpp"
#include "Shader.hpp"
#include "ShadowMaps.hpp"
#include "vke/Portal.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <tuple>

namespace vke {
namespace {

constexpr uint32_t shadowSize = 2048;
constexpr float shadowDistance = 120; // sharp sun shadows end here
constexpr int sunLayers = 4, spotLayers = MAX_SHADOW_LAYERS - sunLayers;
constexpr int maxPortalViews = 16; // per frame

struct Box {
    glm::vec3 center{0}, half{0};

    Box moved(const glm::mat4& m) const {
        return {glm::vec3(m * glm::vec4(center, 1)),
                glm::abs(glm::vec3(m[0])) * half.x + glm::abs(glm::vec3(m[1])) * half.y + glm::abs(glm::vec3(m[2])) * half.z};
    }
};
Box boxOf(glm::vec3 min, glm::vec3 max) { return {(min + max) * .5f, (max - min) * .5f}; }

// The space that ends up in a part of the image, given in clip coordinates.
struct Frustum {
    std::array<glm::vec4, 6> planes;

    explicit Frustum(const glm::mat4& viewProj, glm::vec2 lo = glm::vec2(-1), glm::vec2 hi = glm::vec2(1)) {
        const glm::mat4 rows = glm::transpose(viewProj);
        planes = {rows[0] - rows[3] * lo.x, rows[3] * hi.x - rows[0], rows[1] - rows[3] * lo.y,
                  rows[3] * hi.y - rows[1], rows[2], rows[3] - rows[2]};
    }
    bool sees(const Box& box) const {
        for (const auto& p : planes)
            if (glm::dot(glm::vec3(p), box.center) + p.w + glm::dot(glm::abs(glm::vec3(p)), box.half) < 0) return false;
        return true;
    }
};

// Five half spaces enclose the region behind one solid face as seen
// from the eye. Only cull a bound that lies strictly inside all five.
struct Occlusion {
    std::array<glm::vec4, 5> planes;
    bool hides(const Box& box) const {
        for (auto p : planes) {
            const glm::vec3 n(p);
            if (glm::dot(n, box.center) + p.w <= glm::dot(glm::abs(n), box.half) + .001f) return false;
        }
        return true;
    }
};

void addOcclusion(std::vector<Occlusion>& out, glm::vec3 eye, const glm::mat4& world, const glm::mat4& vp) {
    // Limit the CPU work even if a level author marks hundreds of walls.
    if (std::abs(glm::determinant(glm::mat3(world))) < 1e-8f) return;
    const auto local = glm::vec3(glm::inverse(world) * glm::vec4(eye, 1));
    for (int axis = 0; axis < 3 && out.size() < 24; ++axis) {
        if (std::abs(local[axis]) <= .5f) continue;
        const auto center = glm::vec3(world[3] + world[axis] * (.5f * glm::sign(local[axis])));
        const auto x = glm::vec3(world[(axis+1)%3]) * .5f, y = glm::vec3(world[(axis+2)%3]) * .5f;
        const glm::vec3 corners[] = {center-x-y, center+x-y, center+x+y, center-x+y};
        Occlusion region;
        bool whole = true;
        for (int i = 0; i < 4; ++i) {
            const auto c = vp * glm::vec4(corners[i], 1);
            if (c.z <= 0 || c.z >= c.w) { whole = false; break; }
            auto n = glm::cross(corners[i] - eye, corners[(i+1)%4] - eye);
            if (glm::length(n) < 1e-6f) { whole = false; break; }
            n = glm::normalize(n);
            if (glm::dot(n, center-eye) < 0) n = -n;
            region.planes[i] = {n, -glm::dot(n, eye)};
        }
        if (!whole) continue;
        auto n = glm::normalize(glm::cross(x, y));
        if (glm::dot(n, center-eye) < 0) n = -n;
        region.planes[4] = {n, -glm::dot(n, center)};
        out.push_back(region);
    }
}

struct Lamp {
    GpuLight gpu;
    float power; // 0 = dark
    int mask;
};

// The lights of one object, as places in DrawList::lamps. -1 = none.
using LightSet = std::array<int, MAX_LIGHTS>;
constexpr LightSet unlit = {-1, -1, -1, -1, -1, -1, -1, -1};

uint32_t particleCount(const ParticleEmitterComponent& effect, uint32_t limit) {
    return std::min(static_cast<uint32_t>(effect.particles.size()), limit);
}

// Farthest first, so that they blend correctly. They fade out with age.
void writeParticles(const ParticleEmitterComponent& effect, const glm::vec3& eye, Instance* out, uint32_t count) {
    std::vector<std::pair<float, const ParticleEmitterComponent::Particle*>> order;
    for (uint32_t i = 0; i < count; ++i)
        order.emplace_back(-glm::distance(effect.particles[i].position, eye), &effect.particles[i]);
    std::sort(order.begin(), order.end());
    for (const auto& [_, p] : order) {
        glm::mat4 model = glm::scale(glm::mat4(1), glm::vec3(effect.size));
        model[3] = glm::vec4(p->position, 1);
        glm::vec4 tint = effect.color;
        tint.a *= 1 - std::clamp(p->age / std::max(.001f, effect.lifetime), 0.f, 1.f);
        *out++ = {model, tint};
    }
}

} // namespace

struct Renderer3D::View {
    GlobalUBO ubo;              // its camera. Every set of lights gets a copy.
    glm::mat4 proj{1};          // without the clipping of portal views
    VkRect2D area{};            // what can be seen of it, in pixels
    Frustum frustum{glm::mat4(1)};
    glm::vec4 clip{0};          // a portal view starts at the plane it comes out of
    const Entity* entry = nullptr; // the portal this is seen through
    int depth = 0;                 // how many portals away from the player
    bool reversed = false;
    bool editor = false;           // shows what the player would not see
    std::map<LightSet, uint32_t> globals; // offsets of the copies
};

struct Renderer3D::DrawList {
    struct Item {
        Shader* shader;
        const Material* material;
        const Mesh* mesh;           // or
        const SkinnedModel* model;
        const Submesh* part;
        uint32_t bones = 0;         // offset of the palette
        const ParticleEmitterComponent* effect = nullptr;
        Visibility visibility = Visibility::Everywhere;
        bool transparent = false;
        bool castShadows = true;
        int lightBit = 1;
        bool occluder = false;
        glm::mat4 transform{1};
        Box box;                    // in the world
        uint64_t through = 0;       // a copy, where something comes out of this portal's exit
        int group = 0;              // items that can be drawn together

        const Texture* texture() const {
            return material->texture ? material->texture.get() : part->texture.get();
        }
    };
    std::vector<Item> items;
    std::vector<const Entity*> portals;
    std::vector<Lamp> lamps;
    // Lights with shadow maps: the first map is in the lamp's cone.z.
    int sun = -1;
    std::vector<std::pair<int, glm::mat4>> spots; // and their pose
    int views = 0; // through portals, in this frame
};

struct Renderer3D::Visible {
    int item;
    int group;
    uint32_t globals;
    float distance;
};

// -------------------------------------------------------------- per frame data

VkCommandBuffer Renderer3D::earlyCommands() {
    VkCommandBuffer cmd = commandBuffers_[MAX_FRAMES_IN_FLIGHT + frameIndex_];
    if (!earlyStarted_) {
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        VK_CHECK(vkBeginCommandBuffer(cmd, &begin));
        earlyStarted_ = true;
        if (timestamps_) {
            vkCmdResetQueryPool(cmd, timestamps_, 3 * frameIndex_ + 2, 1);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps_, 3 * frameIndex_ + 2);
            timedEarly_[frameIndex_] = true;
        }
    }
    return cmd;
}

Instance* Renderer3D::allocateInstances(uint32_t count, VkBuffer& buffer, VkDeviceSize& offset) {
    if (instancesUsed_ % kChunkInstances + count > kChunkInstances)
        instancesUsed_ = (instancesUsed_ / kChunkInstances + 1) * kChunkInstances;
    auto& chunks = instances_[frameIndex_];
    const uint32_t index = instancesUsed_ / kChunkInstances, first = instancesUsed_ % kChunkInstances;
    if (index == chunks.size()) {
        auto& chunk = chunks.emplace_back();
        ctx_->createBuffer(sizeof(Instance) * kChunkInstances, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, chunk.buffer, chunk.memory);
        void* mapped = nullptr;
        VK_CHECK(vkMapMemory(ctx_->device, chunk.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
        chunk.mapped = static_cast<Instance*>(mapped);
    }
    instancesUsed_ += count;
    buffer = chunks[index].buffer;
    offset = sizeof(Instance) * first;
    return chunks[index].mapped + first;
}

// Picks the lights that matter most to an object, or none for item -1.
// Returns where the shader finds them together with the view's camera.
uint32_t Renderer3D::globalsFor(const DrawList& list, View& view, int item) {
    LightSet set = unlit;
    const int count = static_cast<int>(list.lamps.size());
    if (item >= 0 && count <= MAX_LIGHTS) {
        int used = 0;
        for (int i = 0; i < count; ++i)
            if (list.lamps[i].mask & list.items[item].lightBit) set[used++] = i;
    } else if (item >= 0) {
        const auto& object = list.items[item];
        std::array<std::pair<float, int>, MAX_LIGHTS> best{};
        for (int i = 0; i < count; ++i) {
            if (!(list.lamps[i].mask & object.lightBit)) continue;
            const GpuLight& light = list.lamps[i].gpu;
            float score = list.lamps[i].power;
            if (light.position.w > .5f) {
                const glm::vec3 at(light.position);
                const float range = std::max(light.direction.w, 1e-3f);
                float away = 0, size = 1;
                if (object.shader->insideBounds) {
                    away = glm::length(glm::max(glm::abs(at - object.box.center) - object.box.half, 0.f)) / range;
                    size = std::min(glm::length(object.box.half) / range, 1.f);
                }
                if (away >= 1) continue;
                const float falloff = 1 - away * away;
                // All lights above a wide floor are equally close to it. Those
                // around the viewer count more then.
                score *= falloff * falloff / (1 + size * glm::distance(at, glm::vec3(view.ubo.camPos)) / range);
            } else score *= 1000;
            if (score <= best.back().first) continue;
            best.back() = {score, i};
            for (size_t k = best.size() - 1; k > 0 && best[k].first > best[k - 1].first; --k) std::swap(best[k], best[k - 1]);
        }
        size_t used = 0;
        while (used < best.size() && best[used].first > 0) ++used;
        for (size_t i = 0; i < used; ++i) set[i] = best[i].second;
        std::sort(set.begin(), set.begin() + used);
    }
    if (const auto it = view.globals.find(set); it != view.globals.end()) return it->second;
    if (globalsUsed_ == kMaxGlobals) return view.globals.empty() ? 0 : view.globals.begin()->second;

    GlobalUBO ubo = view.ubo;
    while (ubo.lightCount < MAX_LIGHTS && set[ubo.lightCount] >= 0) {
        ubo.lights[ubo.lightCount] = list.lamps[set[ubo.lightCount]].gpu;
        ++ubo.lightCount;
    }
    const uint32_t offset = globalsUsed_++ * globalBlockSize_;
    std::memcpy(static_cast<char*>(uboMapped_[frameIndex_]) + offset, &ubo, sizeof(ubo));
    view.globals.emplace(set, offset);
    return offset;
}

// ------------------------------------------------------------- what is there

Renderer3D::DrawList Renderer3D::collect(Scene& scene, glm::vec3 eye) {
    using Item = DrawList::Item;
    DrawList list;
    list.items.reserve(scene.entities().size());
    scene.forEach<PortalComponent>([&](Entity& e, PortalComponent& portal) {
        if (portal.open > 0) list.portals.push_back(&e);
    });

    // Items that differ only in pose and tint share a group. Groups keep the
    // order in which the scene has them.
    std::map<std::tuple<const void*, const void*, const void*, const void*, float, float, float, bool>, int> groups;
    auto add = [&](const Entity& e, Item item, const glm::mat4& world, const Box& local) {
        const Material& m = *item.material;
        item.transform = world;
        item.box = local.moved(world);
        const void* shape = item.mesh ? static_cast<const void*>(item.mesh) : item.model;
        item.group = groups.try_emplace({item.shader, shape, item.part, item.texture(), m.shininess, m.specular, m.uvScale, m.cullBackFaces},
                                        static_cast<int>(groups.size())).first->second;
        list.items.push_back(item);
        if (list.portals.empty()) return;
        // Whatever is halfway through a portal is also at the other side.
        for (const Entity* body = &e; body; body = body->parent()) {
            const auto* rb = body->get<RigidBodyComponent>();
            if (!rb) continue;
            const Entity* entry = rb->through ? scene.findByUuid(rb->through) : nullptr;
            const Entity* exit = entry ? portalExit(scene, *entry) : nullptr;
            if (!exit) return;
            item.transform = portalPassage(*entry, *exit) * world;
            item.box = local.moved(item.transform);
            item.through = rb->through;
            list.items.push_back(item);
            return;
        }
    };
    auto shaderFor = [](const auto& shaders, const std::string& name, const char* fallback) {
        const auto it = shaders.find(name);
        return (it != shaders.end() ? it : shaders.find(fallback))->second.get();
    };
    auto addParts = [&](const Entity& e, Item item, const std::vector<Submesh>& parts, const Box& local) {
        const glm::mat4 world = e.worldMatrix();
        for (const Submesh& part : parts) {
            if (!part.count) continue;
            item.part = &part;
            item.transparent = item.material->transparent || part.transparent;
            add(e, item, world, local);
        }
    };
    scene.forEach<MeshRendererComponent>([&](Entity& e, MeshRendererComponent& mr) {
        auto* mesh = mr.mesh.get();
        if (!mr.lods.empty()) {
            const float distance = glm::distance(eye, e.worldPosition());
            for (const auto& level : mr.lods)
                if (level.mesh && distance >= level.distance) mesh = level.mesh.get();
        }
        if (!mesh) return;
        Item item{shaderFor(shaders_, mr.material.shader, "basic"), &mr.material, mesh, nullptr, nullptr};
        item.lightBit = ColliderComponent::layerBit(mr.lightLayer);
        item.occluder = mr.occluder && mesh->source == "primitive:cube" && mr.material.shader == "basic" &&
                        !mr.material.texture && !mr.material.cullBackFaces && mr.visibility == Visibility::Everywhere;
        item.visibility = mr.visibility;
        item.castShadows = mr.castShadows;
        addParts(e, item, mesh->submeshes(), boxOf(mesh->boundsMin(), mesh->boundsMax()));
    });
    // Bone palettes go into one dynamic-offset buffer, once per frame.
    uint32_t skinned = 0;
    scene.forEach<SkinnedMeshRendererComponent>([&](Entity& e, SkinnedMeshRendererComponent& smr) {
        if (!smr.model || skinned >= kMaxSkinnedDraws) return; // over budget: dropped
        Item item{shaderFor(skinnedShaders_, smr.material.shader, "skinned"), &smr.material, nullptr, smr.model.get(), nullptr};
        item.lightBit = ColliderComponent::layerBit(smr.lightLayer);
        item.bones = skinned++ * static_cast<uint32_t>(boneBlockSize_);
        glm::mat4 palette[MAX_JOINTS];
        smr.model->computePalette(smr.pose(), palette);
        std::memcpy(static_cast<char*>(boneMapped_[frameIndex_]) + item.bones, palette, sizeof(palette));
        glm::vec3 min, max;
        smr.model->poseBounds(palette, min, max);
        addParts(e, item, smr.model->submeshes(), boxOf(min, max));
    });
    static const Material dots;
    const Mesh* plane = primitive(Primitive::Plane).get();
    scene.forEach<ParticleEmitterComponent>([&](Entity& e, ParticleEmitterComponent& effect) {
        if (effect.particles.empty()) return;
        glm::vec3 min(std::numeric_limits<float>::max()), max(-min);
        for (const auto& p : effect.particles) {
            min = glm::min(min, p.position - effect.size);
            max = glm::max(max, p.position + effect.size);
        }
        Item item{particles_.get(), &dots, plane, nullptr, &plane->submeshes().front()};
        item.effect = &effect;
        item.transparent = true;
        add(e, item, glm::mat4(1), boxOf(min, max));
    });
    if (std::getenv("VKE_DEBUG") && frameCounter_ % 120 == 0)
        std::fprintf(stderr, "[vke] frame %ld: skinned drawn = %u\n", frameCounter_, skinned);

    scene.forEach<LightComponent>([&](Entity& e, LightComponent& light) {
        const float power = std::abs(light.intensity) * std::max({light.color.r, light.color.g, light.color.b});
        if (power <= 0) return;
        const glm::mat4 pose = e.worldPose();
        GpuLight g;
        g.position = glm::vec4(glm::vec3(pose[3]), static_cast<float>(light.type));
        g.color = glm::vec4(light.color, light.intensity);
        g.direction = glm::vec4(-glm::vec3(pose[2]), light.range);
        g.cone = glm::vec4(std::cos(glm::radians(light.innerAngle)), std::cos(glm::radians(light.outerAngle)), 0, 0);
        const int index = static_cast<int>(list.lamps.size());
        if (light.shadows && light.type == LightComponent::Type::Directional && list.sun < 0) list.sun = index;
        if (light.shadows && light.type == LightComponent::Type::Spot) list.spots.emplace_back(index, pose);
        list.lamps.push_back({g, power, light.layerMask});
    });
    return list;
}

// ------------------------------------------------------------------- shadows

// Decides what each shadow map shows and draws them. The main view and all
// portal views use the same maps: some around the main camera, and for the
// sun also one of everything that casts a shadow.
void Renderer3D::drawShadows(DrawList& list, View& main, float nearClip, float farClip) {
    std::vector<int> casters;
    for (size_t i = 0; i < list.items.size(); ++i) {
        const auto& item = list.items[i];
        if (item.castShadows && !item.transparent && item.visibility != Visibility::MainView) casters.push_back(static_cast<int>(i));
    }
    if (casters.empty()) return;

    struct Layer {
        glm::mat4 view, proj;
        int mask;
    };
    std::vector<Layer> layers;
    const glm::vec3 eye(main.ubo.camPos);
    if (list.sun >= 0) {
        GpuLight& sun = list.lamps[list.sun].gpu;
        const glm::vec3 direction = glm::normalize(glm::vec3(sun.direction));
        const glm::mat4 view = glm::lookAt(glm::vec3(0), direction,
                                           std::abs(direction.y) > .99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0));
        glm::vec3 min(std::numeric_limits<float>::max()), max(-min);
        for (int i : casters) {
            const Box box = list.items[i].box.moved(view);
            min = glm::min(min, box.center - box.half);
            max = glm::max(max, box.center + box.half);
        }
        const float depth = std::max(max.z - min.z, .01f);
        // Moving a map by whole texels keeps its edges still.
        auto cover = [&](glm::vec2 center, float half) {
            const float texel = 2 * half / shadowSize;
            center = glm::round(center / texel) * texel;
            layers.push_back({view, glm::ortho(center.x - half, center.x + half, center.y - half, center.y + half,
                                               -max.z - depth * .01f, -min.z + depth * .01f), list.lamps[list.sun].mask});
        };
        // Steps in size, so that it rarely changes while things move.
        float all = std::max(max.x - min.x, max.y - min.y) * .5f / .85f;
        all = std::exp2(std::ceil(std::log2(std::max(all, .01f)) * 4) / 4);

        const glm::vec3 forward = -glm::vec3(glm::transpose(main.ubo.view)[2]);
        const float tanX = 1 / main.proj[0][0], tanY = 1 / std::abs(main.proj[1][1]), diagonal = tanX * tanX + tanY * tanY;
        float from = nearClip;
        for (const float share : {.07f, .27f, 1.f}) {
            // The smallest sphere around a slice of what the camera sees.
            const float to = std::max(std::min(farClip, shadowDistance) * share, from);
            const float along = std::min((from + to) * .5f * (1 + diagonal), to);
            const float radius = std::ceil(std::sqrt((to - along) * (to - along) + to * to * diagonal) * 16) / 16 / .88f;
            if (radius >= all * .8f) break;
            cover(glm::vec2(view * glm::vec4(eye + forward * along, 1)), radius);
            from = to;
        }
        constexpr float widest = 400;
        if (all <= widest) cover((glm::vec2(min) + glm::vec2(max)) * .5f, all);
        else cover(glm::vec2(view * glm::vec4(eye, 1)), widest);
        sun.cone.z = 1;
        sun.cone.w = static_cast<float>(layers.size());
    }
    // The spot lights nearest to the camera.
    auto distance = [&](int lamp) {
        const GpuLight& light = list.lamps[lamp].gpu;
        return glm::distance(glm::vec3(light.position), eye) - light.direction.w;
    };
    std::stable_sort(list.spots.begin(), list.spots.end(),
                     [&](const auto& a, const auto& b) { return distance(a.first) < distance(b.first); });
    if (list.spots.size() > spotLayers) list.spots.resize(spotLayers);
    for (const auto& [lamp, pose] : list.spots) {
        GpuLight& light = list.lamps[lamp].gpu;
        const float range = std::max(light.direction.w, .1f);
        const float angle = std::min(std::acos(light.cone.y), glm::radians(75.f));
        layers.push_back({glm::inverse(pose),
                          glm::perspective(2 * std::atan(std::tan(angle) / .85f), 1.f, std::max(range * .005f, .02f), range), list.lamps[lamp].mask});
        light.cone.z = static_cast<float>(layers.size());
        light.cone.w = 1;
    }

    if (shadows_->size() != shadowSize || shadows_->layers() < layers.size()) {
        waitIdle();
        shadows_ = std::make_unique<ShadowMaps>(*ctx_, shadowPass_, textureSetLayout_, shadowSize,
                                                static_cast<uint32_t>(layers.size()));
    }
    VkCommandBuffer cmd = earlyCommands();
    for (size_t i = 0; i < layers.size(); ++i) {
        View view;
        view.ubo = main.ubo;
        view.ubo.view = layers[i].view;
        view.ubo.proj = layers[i].proj;
        main.ubo.shadows[i] = layers[i].proj * layers[i].view;
        const Frustum frustum(main.ubo.shadows[i]);
        const uint32_t globals = globalsFor(list, view, -1);
        std::vector<Visible> order;
        for (int index : casters) {
            const auto& item = list.items[index];
            if (!(item.lightBit & layers[i].mask)) continue;
            if (!item.shader->insideBounds || frustum.sees(item.box)) order.push_back({index, item.group, globals, 0});
        }
        std::stable_sort(order.begin(), order.end(), [](const Visible& a, const Visible& b) { return a.group < b.group; });
        shadows_->begin(cmd, static_cast<uint32_t>(i));
        draw(cmd, list, view, order, Shader::Shadow);
        vkCmdEndRenderPass(cmd);
    }
}

// --------------------------------------------------------------------- views

void Renderer3D::drawView(VkCommandBuffer cmd, const DrawList& list, View& view, const std::vector<SeenPortal>& portals) {
    const bool data = view.depth == 0 && activeDataPass();
    std::vector<Visible> opaque, tagged, transparent;
    std::vector<Occlusion> hidden;
    if (view.depth == 0) {
        for (const auto& item : list.items) {
            if (hidden.size() >= 24) break;
            if (item.occluder && !item.transparent && view.frustum.sees(item.box))
                addOcclusion(hidden, glm::vec3(view.ubo.camPos), item.transform, view.ubo.proj * view.ubo.view);
        }
    }
    // Keep copies in a single batch. Rank each group by its closest visible
    // bounds in this view, then draw near instances first within the batch.
    std::vector<float> nearest(list.items.size(), std::numeric_limits<float>::max());
    for (size_t i = 0; i < list.items.size(); ++i) {
        const auto& item = list.items[i];
        // Something of the player's own that reaches through a portal belongs
        // to the view through that portal, not to views from elsewhere.
        const bool own = item.through && view.entry && view.depth == 1 && item.through == view.entry->uuid();
        if (item.visibility == Visibility::MainView && view.depth > 0 && !own) continue;
        if (item.visibility == Visibility::PortalViews && !view.editor && (view.depth == 0 || own)) continue;
        if (item.shader->insideBounds && (!view.frustum.sees(item.box) ||
            std::any_of(hidden.begin(), hidden.end(), [&](const Occlusion& region) { return region.hides(item.box); }))) continue;
        const auto delta = glm::abs(item.box.center - glm::vec3(view.ubo.camPos));
        const float distance = glm::length(item.transparent ? delta : glm::max(delta - item.box.half, glm::vec3(0)));
        if (!item.transparent) nearest[item.group] = std::min(nearest[item.group], distance);
        auto& queue = item.transparent ? transparent : data && item.shader->writesData ? tagged : opaque;
        queue.push_back({static_cast<int>(i), item.group, globalsFor(list, view, static_cast<int>(i)), distance});
    }
    auto frontFirst = [&](const Visible& a, const Visible& b) {
        return std::tie(nearest[a.group], a.group, a.globals, a.distance) <
               std::tie(nearest[b.group], b.group, b.globals, b.distance);
    };
    std::stable_sort(opaque.begin(), opaque.end(), frontFirst);
    std::stable_sort(tagged.begin(), tagged.end(), frontFirst);
    std::stable_sort(transparent.begin(), transparent.end(),
                     [](const Visible& a, const Visible& b) { return a.distance > b.distance; });
    // Draw untagged occluders against the cleared data attachment first.
    // The depth test then prevents hidden tags leaking through them.
    draw(cmd, list, view, opaque, Shader::Opaque);
    drawPortals(cmd, list, view, portals);
    if (!tagged.empty()) draw(cmd, list, view, tagged, Shader::Opaque);
    draw(cmd, list, view, transparent, Shader::Transparent);
}

// Draws items in the given order. Neighbors of the same group become one
// draw if their shader takes the poses from the instance buffer.
void Renderer3D::draw(VkCommandBuffer cmd, const DrawList& list, const View& view, const std::vector<Visible>& order, int pass) {
    auto bindSet = [&](uint32_t set, VkDescriptorSet value, const uint32_t* offset = nullptr) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, set, 1, &value, offset ? 1 : 0, offset);
    };
    if (pass != Shader::Shadow) bindSet(3, shadows_->set());
    const Pipeline* boundPipeline = nullptr;
    const void* boundShape = nullptr;
    const Texture *boundTexture = nullptr, *boundNormals = nullptr;
    int64_t boundGlobals = -1, boundBones = -1;
    bool boundFlat = false;

    for (size_t i = 0; i < order.size();) {
        const auto& item = list.items[order[i].item];
        const Shader& shader = *item.shader;
        const Submesh& part = *item.part;
        size_t count = 1;
        if (shader.options.instanced && pass != Shader::Transparent)
            while (i + count < order.size() && count < kChunkInstances && order[i + count].group == order[i].group &&
                   order[i + count].globals == order[i].globals)
                ++count;

        const bool cutout = pass == Shader::Shadow && part.cutoff > 0 && shader.textures && shader.insideBounds;
        int variant = cutout ? Shader::CutoutShadow : pass;
        if (view.depth == 0 && activeDataPass()) {
            if (pass == Shader::Opaque) variant = Shader::DataOpaque;
            if (pass == Shader::Transparent) variant = Shader::DataTransparent;
        }
        const Pipeline& wanted = pipeline(*item.shader, variant, item.material->cullBackFaces, view.reversed);
        if (&wanted != boundPipeline) (boundPipeline = &wanted)->bind(cmd);
        if (order[i].globals != boundGlobals) {
            bindSet(0, globalSets_[frameIndex_], &order[i].globals);
            boundGlobals = order[i].globals;
        }
        // Materials without a texture get the 1x1 white one.
        const Texture* texture = item.texture() ? item.texture() : whiteTexture_.get();
        if (texture != boundTexture) bindSet(2, (boundTexture = texture)->descriptorSet());
        const Texture* normals = part.normalTexture ? part.normalTexture.get() : whiteTexture_.get();
        if (normals != boundNormals) bindSet(4, (boundNormals = normals)->descriptorSet());

        PushData push{};
        push.model = item.transform;
        push.albedo = item.material->albedo;
        push.albedo.a *= part.alpha;
        push.params = glm::vec4(item.material->shininess, item.material->specular, item.material->uvScale, part.cutoff);
        if (shader.options.instanced) push.albedo = glm::vec4(1, 1, 1, push.albedo.a);
        vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(PushData), &push);

        // Both kinds of shaders may draw the same mesh.
        const void* shape = item.mesh ? static_cast<const void*>(item.mesh) : item.model;
        if (shape != boundShape || boundFlat != !shader.textures) {
            if (item.mesh) item.mesh->bind(cmd, !shader.textures);
            else item.model->bind(cmd, !shader.textures);
            boundShape = shape;
            boundFlat = !shader.textures;
        }
        if (item.model && item.bones != boundBones) {
            bindSet(1, boneSets_[frameIndex_], &item.bones);
            boundBones = item.bones;
        }

        uint32_t copies = 1;
        if (shader.options.instanced) {
            copies = item.effect ? particleCount(*item.effect, kChunkInstances) : static_cast<uint32_t>(count);
            VkBuffer buffer;
            VkDeviceSize offset;
            Instance* out = allocateInstances(copies, buffer, offset);
            if (item.effect) writeParticles(*item.effect, glm::vec3(view.ubo.camPos), out, copies);
            else
                for (size_t k = 0; k < count; ++k) {
                    const auto& copy = list.items[order[i + k].item];
                    out[k] = {copy.transform, copy.material->albedo};
                }
            vkCmdBindVertexBuffers(cmd, 1, 1, &buffer, &offset);
        }
        vkCmdDrawIndexed(cmd, part.count, copies, part.first, 0, 0);
        ++stats_.draws;
        stats_.objects += static_cast<uint32_t>(count);
        stats_.triangles += uint64_t(part.count) / 3 * copies;
        i += count;
    }
}

// ------------------------------------------------------------------- portals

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

// What a view shows within `area`, when the whole of it fills `full`.
Frustum frustumOf(const glm::mat4& viewProj, const VkRect2D& area, const VkRect2D& full) {
    const glm::vec2 size(full.extent.width, full.extent.height);
    const glm::vec2 lo = glm::vec2(area.offset.x - full.offset.x, area.offset.y - full.offset.y) / size * 2.f - 1.f;
    return Frustum(viewProj, lo, lo + glm::vec2(area.extent.width, area.extent.height) / size * 2.f);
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

std::vector<Renderer3D::SeenPortal> Renderer3D::drawPortalViews(Scene& scene, DrawList& list, const View& view, int depth) {
    std::vector<SeenPortal> seen;
    for (const Entity* portal : list.portals) {
        const glm::vec3 eye(view.ubo.camPos);
        const VkRect2D area = portalArea(*portal, view.proj * view.ubo.view, eye, view.clip, sceneRect_, view.area);
        if (!area.extent.width) continue;
        seen.push_back({portal, -1});
        const Entity* exit = portalExit(scene, *portal);
        if (!exit || depth <= 0 || list.views == maxPortalViews) continue;
        ++list.views;

        const glm::mat4 passage = portalPassage(*portal, *exit), out = exit->worldPose();
        const glm::vec3 normal(out[2]);
        View next;
        next.ubo = view.ubo;
        next.ubo.view = view.ubo.view * glm::inverse(passage);
        next.ubo.camPos = passage * view.ubo.camPos;
        next.proj = view.proj;
        next.area = area;
        next.clip = glm::vec4(normal, -glm::dot(normal, glm::vec3(out[3])));
        next.ubo.proj = clippedAt(next.proj, next.ubo.view, next.clip);
        next.frustum = frustumOf(next.ubo.proj * next.ubo.view, area, sceneRect_);
        next.entry = portal;
        next.depth = view.depth + 1;
        next.editor = view.editor;

        // Portals within this view have to be finished first.
        const auto inner = drawPortalViews(scene, list, next, depth - 1);
        const int target = portals_->acquire();
        VkCommandBuffer cmd = earlyCommands();
        portals_->beginView(cmd, target, area, clearColor);
        const VkViewport viewport{float(sceneRect_.offset.x), float(sceneRect_.offset.y), float(sceneRect_.extent.width),
                                  float(sceneRect_.extent.height), 0, 1};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &area);
        drawView(cmd, list, next, inner);
        vkCmdEndRenderPass(cmd);
        for (const SeenPortal& s : inner)
            if (s.target >= 0) portals_->release(s.target);
        seen.back().target = target;
    }
    return seen;
}

void Renderer3D::drawPortals(VkCommandBuffer cmd, const DrawList& list, View& view, const std::vector<SeenPortal>& portals) {
    if (portals.empty()) return;
    const auto plane = primitive(Primitive::Plane);
    const uint32_t globals = globalsFor(list, view, -1);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &globalSets_[frameIndex_], 1, &globals);
    portals_->pipeline(view.depth == 0 ? activeDataPass() : VK_NULL_HANDLE, pipelineLayout_, view.reversed).bind(cmd);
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
    postCamera_ = glm::vec4(0);
    Entity* camEntity = sceneCamera(scene, cameraOverride_);
    if (scene.is2D) {
        // The editor can open a 2D project inside the previous 3D frame.
        if (!activeDataPass()) renderSprites(scene, camEntity);
        return;
    }

    globalsUsed_ = instancesUsed_ = 0;
    stats_ = {};
    static const CameraComponent standard;
    const CameraComponent& lens = camEntity ? *camEntity->get<CameraComponent>() : standard;
    View view;
    glm::vec3 eye{4.0f, 4.0f, 8.0f};
    if (camEntity) {
        const glm::mat4 pose = camEntity->worldPose();
        view.ubo.view = glm::inverse(pose);
        eye = glm::vec3(pose[3]);
    } else {
        view.ubo.view = glm::lookAt(eye, glm::vec3{0.0f}, glm::vec3{0, 1, 0});
    }
    view.proj = perspectiveProjection(lens, sceneAspect_);
    view.ubo.proj = view.proj;
    view.reversed = lens.reversedDepth;
    postCamera_ = {lens.nearClip, lens.farClip, lens.fov, view.reversed ? 1.f : 0.f};
    if (view.reversed) {
        // Construct directly to avoid cancellation at distance. Portal
        // textures and shadow maps keep their own forward depth ranges.
        auto reverse = lens;
        std::swap(reverse.nearClip, reverse.farClip);
        view.ubo.proj = perspectiveProjection(reverse, sceneAspect_);
        VkClearAttachment clear{};
        clear.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        clear.clearValue.depthStencil.depth = 0;
        const VkClearRect region{sceneRect_, 0, 1};
        vkCmdClearAttachments(commandBuffers_[frameIndex_], 1, &clear, 1, &region);
    }
    view.ubo.camPos = glm::vec4(eye, 1.0f);
    view.ubo.ambient = glm::vec4(ambientLight, 1.0f);
    view.area = sceneRect_;
    view.frustum = Frustum(view.ubo.proj * view.ubo.view);
    view.editor = camEntity && camEntity->id() == cameraOverride_;

    DrawList list = collect(scene, eye);
    if (list.sun >= 0 || !list.spots.empty()) drawShadows(list, view, lens.nearClip, lens.farClip);
    std::vector<SeenPortal> portals;
    if (!list.portals.empty()) {
        if (!portals_) portals_ = std::make_unique<PortalViews>(*ctx_, *swapchain_, textureSetLayout_);
        portals_->begin();
        portals = drawPortalViews(scene, list, view, portalDepth);
    }
    drawView(commandBuffers_[frameIndex_], list, view, portals);
}

} // namespace vke
