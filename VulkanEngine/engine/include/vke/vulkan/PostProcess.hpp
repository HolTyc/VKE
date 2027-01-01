#pragma once

#include "Context.hpp"
#include "Pipeline.hpp"
#include "Swapchain.hpp"

#include <glm/glm.hpp>

#include <vector>

namespace vke {

// Push constants for the post-process fragment shader (mirror in GLSL).
struct PostFXPush {
    glm::vec4 timeRes; // x = time (s), y = strength 0..1, z = width, w = height
    glm::vec4 params;  // free per-effect tuning values (shader-defined)
    glm::vec4 camera;  // near, far, vertical FOV in degrees, reversed depth (1 or 0)
};

// Offscreen scene target + fullscreen composite pipeline.
//
// While enabled, Renderer3D draws the scene into a texture (one per frame in
// flight) via scenePass(), then samples it with a fullscreen pipeline inside
// the swapchain's pass.
class PostProcess {
public:
    PostProcess(VulkanContext& ctx, const Swapchain& swapchain, const Spirv& vert, const Spirv& frag, bool data = false);
    ~PostProcess();

    PostProcess(const PostProcess&) = delete;
    PostProcess& operator=(const PostProcess&) = delete;

    // Follows a recreated swapchain. The device must be idle.
    void resize();

    bool hasData() const { return data_; }
    VkRenderPass  scenePass() const { return scenePass_; }
    VkFramebuffer framebuffer(uint32_t frame) const { return framebuffers_[frame]; }

    // Binds the fullscreen pipeline + the frame's scene texture and draws.
    void draw(VkCommandBuffer cmd, uint32_t frame, const PostFXPush& push) const;

private:
    void destroy();
    void createTargets();
    void destroyTargets();
    void createDescriptors();
    void updateDescriptors();
    void createPipeline(const Spirv& vert, const Spirv& frag);

    VulkanContext& ctx_;
    const Swapchain& swapchain_;

    bool data_;
    struct Attachment {
        VkImage image{};
        VkDeviceMemory memory{};
        VkImageView view{};
    };
    struct Extra { Attachment depth, data; };
    std::vector<Extra> extra_;
    VkSampler nearest_{};
    VkRenderPass scenePass_ = VK_NULL_HANDLE;

    // One target per frame in flight: two frames may be in the pipe at once,
    // so frame N+1 must not scribble over the image frame N is still sampling.
    std::vector<VkImage>        colorImages_;
    std::vector<VkDeviceMemory> colorMemory_;
    std::vector<VkImageView>    colorViews_;
    std::vector<VkFramebuffer>  framebuffers_;

    VkSampler             sampler_   = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_      = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> sets_;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline       pipeline_       = VK_NULL_HANDLE;
};

} // namespace vke
