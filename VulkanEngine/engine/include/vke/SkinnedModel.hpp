#pragma once

#include "Mesh.hpp"

#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vke {

class VulkanContext;

// Bone palette slots per skinned draw (UBO `mat4 joints[MAX_JOINTS]` in
// skinned.vert — keep the two in sync). The slot at index jointCount() is
// pinned to identity; rigid vertices with no joint ancestor weight to it.
inline constexpr int MAX_JOINTS = 64;

// Second vertex buffer binding for skinned meshes: joint indices + weights.
// Static pipelines never see this — only pipelines built with skinned = true.
struct SkinVertex {
    glm::uvec4 joints{0};
    glm::vec4  weights{0.0f};

    static VkVertexInputBindingDescription bindingDescription();
    static std::array<VkVertexInputAttributeDescription, 2> attributeDescriptions();
};

// Where all joints are, each relative to its parent.
struct SkeletonPose {
    std::array<glm::vec3, MAX_JOINTS> t;
    std::array<glm::quat, MAX_JOINTS> r;
    std::array<glm::vec3, MAX_JOINTS> s;

    void blend(const SkeletonPose& over, float weight); // 1 = replaced by `over`
};

// The keys of one channel. A CUBICSPLINE track holds three values per key and
// is read as linear.
template <class T>
struct Track {
    std::vector<float> times;
    std::vector<T> values;
    bool step = false; // hold each key until the next one instead of blending
};

// One animation clip: per-joint translation, rotation and scale keys.
struct AnimationClip {
    struct JointTrack {
        Track<glm::vec3> t;
        Track<glm::quat> r;
        Track<glm::vec3> s;
    };
    std::string name;
    float duration = 0.0f;
    std::vector<JointTrack> tracks; // one per joint, same order as the skeleton
};

// A rigged glTF (.glb) model: one GPU mesh with a submesh for each material
// (rigid child meshes become parts that follow a single joint), the skeleton, and
// every animation clip in the file. Rendered via SkinnedMeshRendererComponent;
// the renderer uploads computePalette() results to the bone UBO each draw.
// Load through Renderer3D::loadSkinnedModel (cached by path).
class SkinnedModel {
public:
    SkinnedModel(VulkanContext& ctx, const std::string& path,
                 const std::function<bool(const std::string& nodeName)>& nodeFilter = {},
                 const TextureFactory& textures = {});
    ~SkinnedModel();

    // Whether a file has a skeleton. Reads only its structure, not the meshes.
    static bool isRigged(const std::string& path);

    SkinnedModel(const SkinnedModel&) = delete;
    SkinnedModel& operator=(const SkinnedModel&) = delete;

    void bind(VkCommandBuffer cmd, bool flatColors = false) const; // see Mesh::bind
    const std::vector<Submesh>& submeshes() const { return submeshes_; }

    // ---- skeleton & clips ------------------------------------------------
    int jointCount() const { return static_cast<int>(parents_.size()); }
    const std::vector<std::string>& jointNames() const { return jointNames_; }
    int jointIndex(const std::string& name) const;         // -1 if unknown
    const std::vector<AnimationClip>& clips() const { return clips_; }
    int clipIndex(const std::string& name) const;          // -1 if unknown
    float clipDuration(int clip) const;                    // 0 for bad index

    // The pose of `clip` at `time` seconds (clamped to the clip; a clip out of
    // range gives the bind pose).
    SkeletonPose pose(int clip, float time) const;
    void computePalette(const SkeletonPose& pose, glm::mat4* palette) const;
    glm::mat4 jointGlobal(const SkeletonPose& pose, int joint) const;

    // Writes MAX_JOINTS matrices (jointGlobal * inverseBind, identity-padded)
    // for the pose of `clip` at `time` seconds (clamped to the clip; clip out
    // of range gives the bind pose). `palette` must hold MAX_JOINTS mat4s.
    void computePalette(int clip, float time, glm::mat4* palette) const;

    // Model-space transform of one joint at a clip time — attach props by
    // multiplying with the entity's transform().matrix().
    glm::mat4 jointGlobal(int clip, float time, int joint) const;

    // Bind-pose bounds of the baked mesh (for scaling characters to size).
    const glm::vec3& boundsMin() const { return boundsMin_; }
    const glm::vec3& boundsMax() const { return boundsMax_; }
    // The same for a pose, a bit too large rather than too small.
    void poseBounds(const glm::mat4* palette, glm::vec3& min, glm::vec3& max) const;

private:
    void globals(const SkeletonPose& pose, glm::mat4* out) const;

    VulkanContext& ctx_;

    VkBuffer       vertexBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory vertexMemory_ = VK_NULL_HANDLE;
    VkBuffer       flatBuffer_   = VK_NULL_HANDLE;
    VkDeviceMemory flatMemory_   = VK_NULL_HANDLE;
    VkBuffer       skinBuffer_   = VK_NULL_HANDLE;
    VkDeviceMemory skinMemory_   = VK_NULL_HANDLE;
    VkBuffer       indexBuffer_  = VK_NULL_HANDLE;
    VkDeviceMemory indexMemory_  = VK_NULL_HANDLE;
    std::vector<Submesh> submeshes_;

    // Skeleton, kept in the skin's native joint order (JOINTS_0 maps 1:1);
    // evalOrder_ visits parents before children.
    std::vector<int>         parents_;      // -1 = root
    std::vector<int>         evalOrder_;
    std::vector<glm::vec3>   baseT_;
    std::vector<glm::quat>   baseR_;
    std::vector<glm::vec3>   baseS_;
    std::vector<glm::mat4>   inverseBind_;
    std::vector<glm::mat4>   rootPre_;      // parent-of-root world transform (identity elsewhere)
    std::vector<std::string> jointNames_;

    std::vector<AnimationClip> clips_;

    struct JointBounds {
        int joint;
        glm::vec3 min, max; // of the vertices that follow it, in the bind pose
    };
    std::vector<JointBounds> jointBounds_;
    glm::vec3 boundsMin_{0.0f};
    glm::vec3 boundsMax_{0.0f};
};

} // namespace vke
