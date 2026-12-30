#pragma once

#include <vulkan/vulkan.h>

#include <string>
#include <vector>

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
            const std::string& path, bool srgb = true);
    // Builds from raw RGBA8 pixels (e.g. the default white). srgb = false
    // samples the bytes unconverted, which is what Dear ImGui expects.
    Texture(VulkanContext& ctx, VkDescriptorPool pool, VkDescriptorSetLayout layout,
            const unsigned char* rgba, uint32_t width, uint32_t height, bool srgb = true);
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
                VkDescriptorSetLayout layout, bool srgb = true);

    VulkanContext& ctx_;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t mipLevels_ = 1;

    VkImage         image_   = VK_NULL_HANDLE;
    VkDeviceMemory  memory_  = VK_NULL_HANDLE;
    VkImageView     view_    = VK_NULL_HANDLE;
    VkSampler       sampler_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_   = VK_NULL_HANDLE; // needs FREE_DESCRIPTOR_SET
    VkDescriptorSet set_     = VK_NULL_HANDLE;
};

// Pixels in memory, without any GPU state. Safe to load on another thread.
struct Image {
    uint32_t width = 0, height = 0;
    std::vector<unsigned char> rgba; // empty when loading failed
};
// maxSize > 0 shrinks the image to fit, for previews.
Image loadImage(const std::string& path, uint32_t maxSize = 0);

} // namespace vke
