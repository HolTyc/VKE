#pragma once

#include "vke/vulkan/Context.hpp"

#include <glm/glm.hpp>

#include <vector>

namespace vke {

struct SpriteLight {
    glm::vec2 position{0};
    float range = 10;
    glm::vec3 color{1};             // times its intensity
    glm::vec2 direction{1, 0};
    glm::vec2 cone{-2, -2};         // cosines of the inner and outer angle, -2 = shines all around
    std::vector<glm::vec3> shadows; // see spriteShadows()
};

// How much light falls on each place of a 2D scene, in a texture with half the
// resolution of the screen. It is drawn before the scene, whose sprites are
// multiplied with it.
class SpriteLights {
public:
    SpriteLights(VulkanContext& ctx, VkDescriptorSetLayout textureLayout);
    ~SpriteLights();
    SpriteLights(const SpriteLights&) = delete;
    SpriteLights& operator=(const SpriteLights&) = delete;

    // Records a pass of its own. `area` is the part of the screen that shows
    // the scene. Returns the number of triangles.
    uint32_t draw(VkCommandBuffer cmd, uint32_t frame, VkExtent2D screen, VkRect2D area, const glm::mat4& viewProjection,
                  const glm::vec3& ambient, const std::vector<SpriteLight>& lights);
    VkDescriptorSet texture() const { return set_; }

private:
    void createPass();
    void createPipelines();
    void createTarget(VkExtent2D size);
    void destroyTarget();

    VulkanContext& ctx_;
    VkRenderPass pass_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline mask_ = VK_NULL_HANDLE;  // writes only alpha: 1 where the next light arrives
    VkPipeline light_ = VK_NULL_HANDLE; // adds a light where alpha is 1

    VkExtent2D size_{};
    VkImage colorImage_ = VK_NULL_HANDLE, image_ = VK_NULL_HANDLE; // multisampled, and what sprites read
    VkDeviceMemory colorMemory_ = VK_NULL_HANDLE, memory_ = VK_NULL_HANDLE;
    VkImageView colorView_ = VK_NULL_HANDLE, view_ = VK_NULL_HANDLE;
    VkFramebuffer framebuffer_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet set_ = VK_NULL_HANDLE;

    struct Vertices { // of one frame in flight
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        glm::vec3* mapped = nullptr;
        size_t capacity = 0;
    };
    Vertices vertices_[MAX_FRAMES_IN_FLIGHT];
};

} // namespace vke
