#include "vke/SkinnedModel.hpp"

#include "vke/vulkan/Context.hpp"

#include "GltfGeometry.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <limits>
#include <type_traits>
#include <stdexcept>
#include <unordered_map>

namespace vke {

VkVertexInputBindingDescription SkinVertex::bindingDescription() {
    VkVertexInputBindingDescription binding{};
    binding.binding = 1;
    binding.stride = sizeof(SkinVertex);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    return binding;
}

std::array<VkVertexInputAttributeDescription, 2> SkinVertex::attributeDescriptions() {
    return {{
        {4, 1, VK_FORMAT_R32G32B32A32_UINT, offsetof(SkinVertex, joints)},
        {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SkinVertex, weights)},
    }};
}

namespace {

glm::mat4 nodeLocal(const cgltf_node& node) {
    float m[16];
    cgltf_node_transform_local(&node, m);
    return glm::make_mat4(m);
}

glm::vec3 blend(const glm::vec3& a, const glm::vec3& b, float f) { return glm::mix(a, b, f); }
glm::quat blend(const glm::quat& a, const glm::quat& b, float f) { return glm::slerp(a, b, f); }

template <class T>
T sample(const Track<T>& track, float t, const T& fallback) {
    const auto& times = track.times;
    if (times.empty() || track.values.empty()) return fallback;
    // Cubic keys are in-tangent, value, out-tangent.
    const bool cubic = track.values.size() == times.size() * 3;
    auto at = [&](size_t i) { return track.values[std::min(cubic ? i * 3 + 1 : i, track.values.size() - 1)]; };

    if (t <= times.front()) return at(0);
    if (t >= times.back()) return at(times.size() - 1);
    const size_t hi = static_cast<size_t>(std::upper_bound(times.begin(), times.end(), t) - times.begin());
    if (track.step) return at(hi - 1);
    const float span = times[hi] - times[hi - 1];
    return blend(at(hi - 1), at(hi), span > 1e-8f ? (t - times[hi - 1]) / span : 0.f);
}

template <class T>
void readTrack(const cgltf_animation_sampler& sampler, Track<T>& track) {
    track.step = sampler.interpolation == cgltf_interpolation_type_step;
    track.times.resize(sampler.input->count);
    for (cgltf_size i = 0; i < track.times.size(); ++i) cgltf_accessor_read_float(sampler.input, i, &track.times[i], 1);
    track.values.resize(sampler.output->count);
    for (cgltf_size i = 0; i < track.values.size(); ++i) {
        float v[4] = {};
        cgltf_accessor_read_float(sampler.output, i, v, 4);
        if constexpr (std::is_same_v<T, glm::quat>) track.values[i] = glm::quat(v[3], v[0], v[1], v[2]);
        else track.values[i] = {v[0], v[1], v[2]};
    }
}

} // namespace

bool SkinnedModel::isRigged(const std::string& path) {
    cgltf_options options{};
    cgltf_data* data = nullptr;
    if (!path.ends_with(".glb") || cgltf_parse_file(&options, path.c_str(), &data) != cgltf_result_success)
        return false;
    const bool rigged = data->skins_count > 0;
    cgltf_free(data);
    return rigged;
}

SkinnedModel::SkinnedModel(VulkanContext& ctx, const std::string& path,
                           const std::function<bool(const std::string&)>& nodeFilter, const TextureFactory& textures)
    : ctx_(ctx) {
    const GltfFile data(path);
    if (data->skins_count == 0)
        throw std::runtime_error("Skinned GLB '" + path + "' has no skin");
    const cgltf_skin& skin = data->skins[0];
    const int jointCount = static_cast<int>(skin.joints_count);
    if (jointCount + 1 > MAX_JOINTS)
        throw std::runtime_error("Skinned GLB '" + path + "' exceeds " +
                                 std::to_string(MAX_JOINTS - 1) + " joints");

    // ---- skeleton (kept in the skin's joint order; JOINTS_0 maps 1:1) ----
    std::unordered_map<const cgltf_node*, int> jointOf;
    for (int j = 0; j < jointCount; ++j) jointOf[skin.joints[j]] = j;

    parents_.resize(jointCount);
    baseT_.resize(jointCount);
    baseR_.resize(jointCount);
    baseS_.resize(jointCount);
    inverseBind_.assign(jointCount, glm::mat4{1.0f});
    rootPre_.assign(jointCount, glm::mat4{1.0f});
    jointNames_.resize(jointCount);

    for (int j = 0; j < jointCount; ++j) {
        const cgltf_node& n = *skin.joints[j];
        jointNames_[j] = n.name ? n.name : "";
        baseT_[j] = n.has_translation
                        ? glm::vec3(n.translation[0], n.translation[1], n.translation[2])
                        : glm::vec3(0.0f);
        baseR_[j] = n.has_rotation
                        ? glm::quat(n.rotation[3], n.rotation[0], n.rotation[1], n.rotation[2])
                        : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        baseS_[j] = n.has_scale ? glm::vec3(n.scale[0], n.scale[1], n.scale[2])
                                : glm::vec3(1.0f);
        if (skin.inverse_bind_matrices)
            cgltf_accessor_read_float(skin.inverse_bind_matrices, j,
                                      glm::value_ptr(inverseBind_[j]), 16);

        auto it = n.parent ? jointOf.find(n.parent) : jointOf.end();
        if (it != jointOf.end()) {
            parents_[j] = it->second;
        } else {
            parents_[j] = -1;
            if (n.parent) { // root joint hangs under a plain node (e.g. "Rig")
                float m[16];
                cgltf_node_transform_world(n.parent, m);
                rootPre_[j] = glm::make_mat4(m);
            }
        }
    }

    // Parent-before-child evaluation order (glTF does not guarantee it).
    evalOrder_.reserve(jointCount);
    {
        std::vector<bool> placed(jointCount, false);
        while (static_cast<int>(evalOrder_.size()) < jointCount) {
            bool progress = false;
            for (int j = 0; j < jointCount; ++j) {
                if (placed[j]) continue;
                if (parents_[j] < 0 || placed[parents_[j]]) {
                    evalOrder_.push_back(j);
                    placed[j] = true;
                    progress = true;
                }
            }
            if (!progress)
                throw std::runtime_error("Skinned GLB '" + path + "' has a joint cycle");
        }
    }

    // Bind-pose globals, for baking rigid child meshes into the skin.
    std::vector<glm::mat4> bindGlobal(jointCount);
    for (int j : evalOrder_) {
        glm::mat4 local = glm::translate(glm::mat4{1.0f}, baseT_[j]) *
                          glm::mat4_cast(baseR_[j]) *
                          glm::scale(glm::mat4{1.0f}, baseS_[j]);
        bindGlobal[j] = (parents_[j] < 0 ? rootPre_[j] : bindGlobal[parents_[j]]) * local;
    }

    // ---- geometry --------------------------------------------------------
    GltfGeometry geometry(path, textures);
    std::vector<SkinVertex> skinVerts;

    // Nearest joint ancestor of a rigid node, plus the transform of the node
    // relative to it. Returns -1 when nothing above it is a joint.
    auto jointAncestor = [&](const cgltf_node& node, glm::mat4& rel) {
        rel = glm::mat4{1.0f};
        const cgltf_node* cur = &node;
        while (cur) {
            if (auto it = jointOf.find(cur); it != jointOf.end()) return it->second;
            rel = nodeLocal(*cur) * rel;
            cur = cur->parent;
        }
        return -1;
    };

    for (cgltf_size n = 0; n < data->nodes_count; ++n) {
        const cgltf_node& node = data->nodes[n];
        if (!node.mesh) continue;
        if (nodeFilter && !nodeFilter(node.name ? node.name : "")) continue;

        const bool skinned = node.skin != nullptr;
        // Rigid meshes (helmets, capes, props parented to bones) are baked to
        // follow their nearest joint ancestor with weight 1: with palette
        // P_j = G_j(t) * IB_j, pre-transforming by bindGlobal_j * rel makes
        // P_j * v' land exactly where the rigid child would be.
        glm::mat4 world{1.0f};
        int rigidJoint = -1;
        if (!skinned) {
            glm::mat4 rel{1.0f};
            rigidJoint = jointAncestor(node, rel);
            if (rigidJoint >= 0) {
                world = bindGlobal[rigidJoint] * rel;
            } else {
                float m[16];
                cgltf_node_transform_world(&node, m);
                world = glm::make_mat4(m);
            }
        }

        for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p) {
            const cgltf_primitive& prim = node.mesh->primitives[p];
            const cgltf_accessor* jts = skinned ? find(prim, cgltf_attribute_type_joints, 0) : nullptr;
            const cgltf_accessor* wts = skinned ? find(prim, cgltf_attribute_type_weights, 0) : nullptr;
            for (size_t i = 0, count = geometry.add(prim, world); i < count; ++i) {
                // Whatever has no weights follows its joint, or stays in place.
                SkinVertex sv{{rigidJoint >= 0 ? rigidJoint : jointCount, 0, 0, 0}, {1, 0, 0, 0}};
                glm::vec4 w(0);
                if (jts && wts) cgltf_accessor_read_float(wts, i, glm::value_ptr(w), 4);
                if (const float sum = w.x + w.y + w.z + w.w; sum > 1e-6f) {
                    cgltf_uint ji[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_uint(jts, i, ji, 4);
                    for (int k = 0; k < 4; ++k) sv.joints[k] = std::min<uint32_t>(ji[k], jointCount - 1);
                    sv.weights = w / sum;
                }
                skinVerts.push_back(sv);
            }
        }
    }

    auto& vertices = geometry.vertices;
    const std::vector<uint32_t> indices = geometry.indices(submeshes_);
    if (vertices.empty() || indices.empty())
        throw std::runtime_error("Skinned GLB '" + path + "' has no triangles left to draw");

    boundsMin_ = boundsMax_ = vertices.front().position;
    for (const Vertex& v : vertices) {
        boundsMin_ = glm::min(boundsMin_, v.position);
        boundsMax_ = glm::max(boundsMax_, v.position);
    }

    std::vector<int> slot(jointCount + 1, -1);
    for (size_t i = 0; i < vertices.size(); ++i)
        for (int k = 0; k < 4; ++k) {
            const int j = static_cast<int>(skinVerts[i].joints[k]);
            const glm::vec3& p = vertices[i].position;
            if (skinVerts[i].weights[k] <= 0) continue;
            if (slot[j] < 0) {
                slot[j] = static_cast<int>(jointBounds_.size());
                jointBounds_.push_back({j, p, p});
            }
            auto& box = jointBounds_[slot[j]];
            box.min = glm::min(box.min, p);
            box.max = glm::max(box.max, p);
        }

    // ---- animations --------------------------------------------------------
    clips_.reserve(data->animations_count);
    for (cgltf_size a = 0; a < data->animations_count; ++a) {
        const cgltf_animation& anim = data->animations[a];
        AnimationClip clip;
        clip.name = anim.name ? anim.name : ("clip" + std::to_string(a));
        clip.tracks.resize(jointCount);

        for (cgltf_size c = 0; c < anim.channels_count; ++c) {
            const cgltf_animation_channel& ch = anim.channels[c];
            if (!ch.target_node || !ch.sampler) continue;
            auto it = jointOf.find(ch.target_node);
            if (it == jointOf.end()) continue; // ignores non-joint targets
            AnimationClip::JointTrack& track = clip.tracks[it->second];

            if (!ch.sampler->input || !ch.sampler->output) continue;
            if (ch.target_path == cgltf_animation_path_type_translation) readTrack(*ch.sampler, track.t);
            else if (ch.target_path == cgltf_animation_path_type_rotation) readTrack(*ch.sampler, track.r);
            else if (ch.target_path == cgltf_animation_path_type_scale) readTrack(*ch.sampler, track.s);
            for (const auto* times : {&track.t.times, &track.r.times, &track.s.times})
                if (!times->empty()) clip.duration = std::max(clip.duration, times->back());
        }
        clips_.push_back(std::move(clip));
    }

    // ---- GPU upload --------------------------------------------------------
    auto upload = [&](const auto& data, VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory) {
        ctx_.createDeviceBuffer(data.data(), sizeof(data[0]) * data.size(), usage, buffer, memory);
    };
    upload(vertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, vertexBuffer_, vertexMemory_);
    upload(skinVerts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, skinBuffer_, skinMemory_);
    upload(indices, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, indexBuffer_, indexMemory_);
    if (geometry.textured()) {
        for (size_t i = 0; i < vertices.size(); ++i) vertices[i].color = geometry.flatColors[i];
        upload(vertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, flatBuffer_, flatMemory_);
    }
}

SkinnedModel::~SkinnedModel() {
    vkDestroyBuffer(ctx_.device, indexBuffer_, nullptr);
    vkFreeMemory(ctx_.device, indexMemory_, nullptr);
    vkDestroyBuffer(ctx_.device, skinBuffer_, nullptr);
    vkFreeMemory(ctx_.device, skinMemory_, nullptr);
    vkDestroyBuffer(ctx_.device, flatBuffer_, nullptr);
    vkFreeMemory(ctx_.device, flatMemory_, nullptr);
    vkDestroyBuffer(ctx_.device, vertexBuffer_, nullptr);
    vkFreeMemory(ctx_.device, vertexMemory_, nullptr);
}

void SkinnedModel::bind(VkCommandBuffer cmd, bool flatColors) const {
    const VkBuffer buffers[2] = {flatColors && flatBuffer_ ? flatBuffer_ : vertexBuffer_, skinBuffer_};
    const VkDeviceSize offsets[2] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
    vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT32);
}

int SkinnedModel::jointIndex(const std::string& name) const {
    for (size_t j = 0; j < jointNames_.size(); ++j)
        if (jointNames_[j] == name) return static_cast<int>(j);
    return -1;
}

int SkinnedModel::clipIndex(const std::string& name) const {
    for (size_t c = 0; c < clips_.size(); ++c)
        if (clips_[c].name == name) return static_cast<int>(c);
    return -1;
}

float SkinnedModel::clipDuration(int clip) const {
    if (clip < 0 || clip >= static_cast<int>(clips_.size())) return 0.0f;
    return clips_[clip].duration;
}

void SkeletonPose::blend(const SkeletonPose& over, float weight) {
    for (int j = 0; j < MAX_JOINTS; ++j) {
        t[j] = glm::mix(t[j], over.t[j], weight);
        r[j] = glm::slerp(r[j], over.r[j], weight);
        s[j] = glm::mix(s[j], over.s[j], weight);
    }
}

SkeletonPose SkinnedModel::pose(int clip, float time) const {
    SkeletonPose out;
    out.r.fill(glm::quat(1, 0, 0, 0));
    std::copy(baseT_.begin(), baseT_.end(), out.t.begin());
    std::copy(baseR_.begin(), baseR_.end(), out.r.begin());
    std::copy(baseS_.begin(), baseS_.end(), out.s.begin());
    if (clip < 0 || clip >= static_cast<int>(clips_.size())) return out;
    const AnimationClip& c = clips_[clip];
    time = glm::clamp(time, 0.0f, c.duration);
    for (int j = 0; j < jointCount(); ++j) {
        out.t[j] = sample(c.tracks[j].t, time, out.t[j]);
        out.r[j] = sample(c.tracks[j].r, time, out.r[j]);
        out.s[j] = sample(c.tracks[j].s, time, out.s[j]);
    }
    return out;
}

void SkinnedModel::globals(const SkeletonPose& pose, glm::mat4* out) const {
    for (int j : evalOrder_) {
        const glm::mat4 local = glm::translate(glm::mat4{1.0f}, pose.t[j]) * glm::mat4_cast(pose.r[j]) *
                                glm::scale(glm::mat4{1.0f}, pose.s[j]);
        out[j] = (parents_[j] < 0 ? rootPre_[j] : out[parents_[j]]) * local;
    }
}

void SkinnedModel::computePalette(const SkeletonPose& pose, glm::mat4* palette) const {
    glm::mat4 joints[MAX_JOINTS];
    globals(pose, joints);
    const int count = jointCount();
    for (int j = 0; j < count; ++j) palette[j] = joints[j] * inverseBind_[j];
    for (int j = count; j < MAX_JOINTS; ++j) palette[j] = glm::mat4{1.0f};
}

void SkinnedModel::computePalette(int clip, float time, glm::mat4* palette) const {
    computePalette(pose(clip, time), palette);
}

// A vertex is a mix of where its joints would put it, so it lies within the
// boxes of all of them.
void SkinnedModel::poseBounds(const glm::mat4* palette, glm::vec3& min, glm::vec3& max) const {
    min = glm::vec3(std::numeric_limits<float>::max());
    max = -min;
    for (const auto& box : jointBounds_) {
        const glm::mat4& m = palette[box.joint];
        const glm::vec3 center = m * glm::vec4((box.min + box.max) * .5f, 1), size = (box.max - box.min) * .5f;
        const glm::vec3 half = glm::abs(glm::vec3(m[0])) * size.x + glm::abs(glm::vec3(m[1])) * size.y +
                               glm::abs(glm::vec3(m[2])) * size.z;
        min = glm::min(min, center - half);
        max = glm::max(max, center + half);
    }
}

glm::mat4 SkinnedModel::jointGlobal(const SkeletonPose& pose, int joint) const {
    if (joint < 0 || joint >= jointCount()) return glm::mat4{1.0f};
    glm::mat4 joints[MAX_JOINTS];
    globals(pose, joints);
    return joints[joint];
}

glm::mat4 SkinnedModel::jointGlobal(int clip, float time, int joint) const {
    return jointGlobal(pose(clip, time), joint);
}

} // namespace vke
