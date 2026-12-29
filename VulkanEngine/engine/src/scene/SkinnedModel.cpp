#include "vke/SkinnedModel.hpp"

#include "vke/vulkan/Context.hpp"

#include "GltfBake.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cstring>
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

// Same staging-buffer upload as Mesh.cpp (file-local there too).
void uploadDeviceLocal(VulkanContext& ctx, const void* data, VkDeviceSize size,
                       VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory) {
    VkBuffer staging;
    VkDeviceMemory stagingMemory;
    ctx.createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     staging, stagingMemory);

    void* mapped = nullptr;
    vkMapMemory(ctx.device, stagingMemory, 0, size, 0, &mapped);
    std::memcpy(mapped, data, static_cast<size_t>(size));
    vkUnmapMemory(ctx.device, stagingMemory);

    ctx.createBuffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT | usage,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, buffer, memory);
    ctx.copyBuffer(staging, buffer, size);

    vkDestroyBuffer(ctx.device, staging, nullptr);
    vkFreeMemory(ctx.device, stagingMemory, nullptr);
}

glm::mat4 nodeLocal(const cgltf_node& node) {
    float m[16];
    cgltf_node_transform_local(&node, m);
    return glm::make_mat4(m);
}

// Interpolated lookup in a key track; `vals` may hold 3 entries per key
// (CUBICSPLINE in/value/out triplets — we read the middle one as linear).
template <typename T, typename Mix>
T sampleTrack(const std::vector<float>& times, const std::vector<T>& vals,
              float t, const T& fallback, Mix mix) {
    if (times.empty() || vals.empty()) return fallback;
    const size_t stride = vals.size() == times.size() * 3 ? 3 : 1;
    const size_t pick = stride == 3 ? 1 : 0; // middle of a cubic triplet
    auto at = [&](size_t i) { return vals[std::min(i * stride + pick, vals.size() - 1)]; };

    if (t <= times.front()) return at(0);
    if (t >= times.back()) return at(times.size() - 1);
    size_t hi = static_cast<size_t>(
        std::upper_bound(times.begin(), times.end(), t) - times.begin());
    size_t lo = hi - 1;
    const float span = times[hi] - times[lo];
    const float f = span > 1e-8f ? (t - times[lo]) / span : 0.0f;
    return mix(at(lo), at(hi), f);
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
                           const std::function<bool(const std::string&)>& nodeFilter)
    : ctx_(ctx) {
    cgltf_options options{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&options, path.c_str(), &data) != cgltf_result_success ||
        cgltf_load_buffers(&options, data, path.c_str()) != cgltf_result_success)
        throw std::runtime_error("Failed to load skinned GLB '" + path + "'");

    struct DataGuard {
        cgltf_data* d;
        ~DataGuard() { cgltf_free(d); }
    } guard{data};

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
    std::vector<Vertex> vertices;
    std::vector<SkinVertex> skinVerts;
    std::vector<uint32_t> indices;
    const std::filesystem::path modelDir = std::filesystem::path(path).parent_path();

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
        const glm::mat3 normalMat = glm::mat3(glm::transpose(glm::inverse(world)));

        for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p) {
            const cgltf_primitive& prim = node.mesh->primitives[p];
            if (prim.type != cgltf_primitive_type_triangles) continue;

            const cgltf_accessor* pos = nullptr;
            const cgltf_accessor* nrm = nullptr;
            const cgltf_accessor* uv = nullptr;
            const cgltf_accessor* col = nullptr;
            const cgltf_accessor* jts = nullptr;
            const cgltf_accessor* wts = nullptr;
            for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
                const cgltf_attribute& attr = prim.attributes[a];
                if (attr.index != 0) continue;
                switch (attr.type) {
                case cgltf_attribute_type_position: pos = attr.data; break;
                case cgltf_attribute_type_normal:   nrm = attr.data; break;
                case cgltf_attribute_type_texcoord: uv  = attr.data; break;
                case cgltf_attribute_type_color:    col = attr.data; break;
                case cgltf_attribute_type_joints:   jts = attr.data; break;
                case cgltf_attribute_type_weights:  wts = attr.data; break;
                default: break;
                }
            }
            if (!pos) continue;

            const gltfbake::DecodedImage baseColorTexture =
                gltfbake::loadBaseColorTexture(prim, modelDir);
            const float defaultBaseColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
            const float* baseColorFactor = prim.material
                ? prim.material->pbr_metallic_roughness.base_color_factor
                : defaultBaseColor;

            const uint32_t base = static_cast<uint32_t>(vertices.size());
            for (cgltf_size i = 0; i < pos->count; ++i) {
                Vertex v{};
                SkinVertex sv{};
                float f[4] = {0, 0, 0, 1};
                cgltf_accessor_read_float(pos, i, f, 3);
                glm::vec3 p3{f[0], f[1], f[2]};
                v.position = skinned ? p3 : glm::vec3(world * glm::vec4(p3, 1.0f));
                if (nrm) {
                    cgltf_accessor_read_float(nrm, i, f, 3);
                    glm::vec3 n3{f[0], f[1], f[2]};
                    v.normal = glm::normalize(skinned ? n3 : normalMat * n3);
                }
                if (uv) {
                    cgltf_accessor_read_float(uv, i, f, 2);
                    v.uv = {f[0], f[1]};
                }
                if (col) {
                    cgltf_accessor_read_float(col, i, f, 4);
                    v.color = {f[0], f[1], f[2]};
                }
                v.color *= gltfbake::sampleBaseColor(baseColorTexture, v.uv, baseColorFactor);

                if (skinned && jts && wts) {
                    cgltf_uint ji[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_uint(jts, i, ji, 4);
                    float w[4] = {0, 0, 0, 0};
                    cgltf_accessor_read_float(wts, i, w, 4);
                    const float sum = w[0] + w[1] + w[2] + w[3];
                    if (sum > 1e-6f) {
                        for (int k = 0; k < 4; ++k) {
                            sv.joints[k] = std::min<uint32_t>(ji[k], jointCount - 1);
                            sv.weights[k] = w[k] / sum;
                        }
                    } else {
                        sv.joints = {static_cast<uint32_t>(jointCount), 0, 0, 0};
                        sv.weights = {1.0f, 0.0f, 0.0f, 0.0f};
                    }
                } else {
                    const uint32_t j = rigidJoint >= 0 ? static_cast<uint32_t>(rigidJoint)
                                                       : static_cast<uint32_t>(jointCount);
                    sv.joints = {j, 0, 0, 0};
                    sv.weights = {1.0f, 0.0f, 0.0f, 0.0f};
                }

                vertices.push_back(v);
                skinVerts.push_back(sv);
            }

            if (prim.indices) {
                for (cgltf_size i = 0; i < prim.indices->count; ++i)
                    indices.push_back(base + static_cast<uint32_t>(
                                                 cgltf_accessor_read_index(prim.indices, i)));
            } else {
                for (cgltf_size i = 0; i < pos->count; ++i)
                    indices.push_back(base + static_cast<uint32_t>(i));
            }
        }
    }

    if (vertices.empty() || indices.empty())
        throw std::runtime_error("Skinned GLB '" + path + "' has no triangles left to draw");

    boundsMin_ = boundsMax_ = vertices.front().position;
    for (const Vertex& v : vertices) {
        boundsMin_ = glm::min(boundsMin_, v.position);
        boundsMax_ = glm::max(boundsMax_, v.position);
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

            const cgltf_accessor* input = ch.sampler->input;
            const cgltf_accessor* output = ch.sampler->output;
            if (!input || !output) continue;

            std::vector<float> times(input->count);
            for (cgltf_size i = 0; i < input->count; ++i)
                cgltf_accessor_read_float(input, i, &times[i], 1);
            if (!times.empty())
                clip.duration = std::max(clip.duration, times.back());

            if (ch.target_path == cgltf_animation_path_type_translation) {
                track.tTimes = std::move(times);
                track.tVals.resize(output->count);
                for (cgltf_size i = 0; i < output->count; ++i)
                    cgltf_accessor_read_float(output, i, glm::value_ptr(track.tVals[i]), 3);
            } else if (ch.target_path == cgltf_animation_path_type_rotation) {
                track.rTimes = std::move(times);
                track.rVals.resize(output->count);
                for (cgltf_size i = 0; i < output->count; ++i) {
                    float q[4];
                    cgltf_accessor_read_float(output, i, q, 4);
                    track.rVals[i] = glm::quat(q[3], q[0], q[1], q[2]);
                }
            } else if (ch.target_path == cgltf_animation_path_type_scale) {
                track.sTimes = std::move(times);
                track.sVals.resize(output->count);
                for (cgltf_size i = 0; i < output->count; ++i)
                    cgltf_accessor_read_float(output, i, glm::value_ptr(track.sVals[i]), 3);
            }
        }
        clips_.push_back(std::move(clip));
    }

    // ---- GPU upload --------------------------------------------------------
    indexCount_ = static_cast<uint32_t>(indices.size());
    uploadDeviceLocal(ctx_, vertices.data(), sizeof(Vertex) * vertices.size(),
                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, vertexBuffer_, vertexMemory_);
    uploadDeviceLocal(ctx_, skinVerts.data(), sizeof(SkinVertex) * skinVerts.size(),
                      VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, skinBuffer_, skinMemory_);
    uploadDeviceLocal(ctx_, indices.data(), sizeof(uint32_t) * indices.size(),
                      VK_BUFFER_USAGE_INDEX_BUFFER_BIT, indexBuffer_, indexMemory_);
}

SkinnedModel::~SkinnedModel() {
    vkDestroyBuffer(ctx_.device, indexBuffer_, nullptr);
    vkFreeMemory(ctx_.device, indexMemory_, nullptr);
    vkDestroyBuffer(ctx_.device, skinBuffer_, nullptr);
    vkFreeMemory(ctx_.device, skinMemory_, nullptr);
    vkDestroyBuffer(ctx_.device, vertexBuffer_, nullptr);
    vkFreeMemory(ctx_.device, vertexMemory_, nullptr);
}

void SkinnedModel::bind(VkCommandBuffer cmd) const {
    const VkBuffer buffers[2] = {vertexBuffer_, skinBuffer_};
    const VkDeviceSize offsets[2] = {0, 0};
    vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
    vkCmdBindIndexBuffer(cmd, indexBuffer_, 0, VK_INDEX_TYPE_UINT32);
}

void SkinnedModel::draw(VkCommandBuffer cmd) const {
    vkCmdDrawIndexed(cmd, indexCount_, 1, 0, 0, 0);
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

void SkinnedModel::sampleGlobals(int clip, float time, glm::mat4* globals) const {
    const AnimationClip* c =
        clip >= 0 && clip < static_cast<int>(clips_.size()) ? &clips_[clip] : nullptr;
    if (c) time = glm::clamp(time, 0.0f, c->duration);

    for (int j : evalOrder_) {
        glm::vec3 t = baseT_[j];
        glm::quat r = baseR_[j];
        glm::vec3 s = baseS_[j];
        if (c) {
            const AnimationClip::JointTrack& track = c->tracks[j];
            t = sampleTrack(track.tTimes, track.tVals, time, t,
                            [](const glm::vec3& a, const glm::vec3& b, float f) {
                                return glm::mix(a, b, f);
                            });
            r = sampleTrack(track.rTimes, track.rVals, time, r,
                            [](const glm::quat& a, const glm::quat& b, float f) {
                                return glm::slerp(a, b, f);
                            });
            s = sampleTrack(track.sTimes, track.sVals, time, s,
                            [](const glm::vec3& a, const glm::vec3& b, float f) {
                                return glm::mix(a, b, f);
                            });
        }
        const glm::mat4 local = glm::translate(glm::mat4{1.0f}, t) * glm::mat4_cast(r) *
                                glm::scale(glm::mat4{1.0f}, s);
        globals[j] = (parents_[j] < 0 ? rootPre_[j] : globals[parents_[j]]) * local;
    }
}

void SkinnedModel::computePalette(int clip, float time, glm::mat4* palette) const {
    glm::mat4 globals[MAX_JOINTS];
    sampleGlobals(clip, time, globals);
    const int count = jointCount();
    for (int j = 0; j < count; ++j) palette[j] = globals[j] * inverseBind_[j];
    for (int j = count; j < MAX_JOINTS; ++j) palette[j] = glm::mat4{1.0f};
}

glm::mat4 SkinnedModel::jointGlobal(int clip, float time, int joint) const {
    if (joint < 0 || joint >= jointCount()) return glm::mat4{1.0f};
    glm::mat4 globals[MAX_JOINTS];
    sampleGlobals(clip, time, globals);
    return globals[joint];
}

} // namespace vke
