#pragma once

#include <vulkan/vulkan.h>

#include <string>

namespace vke {

class VulkanContext;

// A sampled 2D albedo texture: sRGB image with a full mip chain, its view,
// sampler and the set-2 descriptor the renderer binds per draw. Load through
// Renderer3D::loadTexture (cached by path) and put the shared_ptr in
// Material::texture; materials without one use the renderer's 1x1 white.
class Texture {
public:
    // Loads any stb_image-supported file (png/jpg/...). Throws on failure.
    Texture(VulkanContext& ctx, VkDescriptorPool pool, VkDescriptorSetLayout layout,
            const std::string& path);
    // Builds from raw RGBA8 pixels (e.g. the default white).
    Texture(VulkanContext& ctx, VkDescriptorPool pool, VkDescriptorSetLayout layout,
            const unsigned char* rgba, uint32_t width, uint32_t height);
    ~Texture();

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    VkDescriptorSet descriptorSet() const { return set_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }

    // Where this texture came from ("file:<path>"); empty for raw uploads.
    std::string source;

private:
    void upload(const unsigned char* rgba, VkDescriptorPool pool,
                VkDescriptorSetLayout layout);

    VulkanContext& ctx_;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t mipLevels_ = 1;

    VkImage         image_   = VK_NULL_HANDLE;
    VkDeviceMemory  memory_  = VK_NULL_HANDLE;
    VkImageView     view_    = VK_NULL_HANDLE;
    VkSampler       sampler_ = VK_NULL_HANDLE;
    VkDescriptorSet set_     = VK_NULL_HANDLE; // freed with the pool
};

} // namespace vke
