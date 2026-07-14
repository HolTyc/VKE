#pragma once

#include <vulkan/vulkan.h>

#include <memory>
#include <string>

namespace vke {

class VulkanContext;

// How a texture is decoded and sampled. The defaults suit color (albedo,
// emissive) images; data maps must be loaded linear:
//   renderer().loadTexture("t/rock_n.png", {.srgb = false})   // normal map
struct TextureSettings {
    bool srgb    = true;  // decode as sRGB; false = linear (normal/specular maps)
    bool mipmaps = true;  // full mip chain (ignored where blits are unsupported)
    bool nearest = false; // point filtering, e.g. pixel art (default bilinear)
    bool clamp   = false; // clamp-to-edge instead of repeat

    bool operator==(const TextureSettings&) const = default;
};

// A sampled 2D texture: image + mip chain, view and sampler. Load through
// Renderer3D::loadTexture (cached by path+settings) or build procedurally with
// Renderer3D::createTexture, then assign to one of the Material texture slots
// (texture / normalMap / specularMap / emissiveMap). Unset slots fall back to
// neutral 1x1 built-ins.
class Texture {
public:
    // Loads any stb_image-supported file (png/jpg/...). Throws on failure.
    Texture(VulkanContext& ctx, const std::string& path,
            const TextureSettings& settings = {});
    // Builds from raw RGBA8 pixels (row-major, 4 bytes per texel).
    Texture(VulkanContext& ctx, const unsigned char* rgba, uint32_t width,
            uint32_t height, const TextureSettings& settings = {});
    ~Texture();

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    VkImageView view() const { return view_; }
    VkSampler   sampler() const { return sampler_; }
    uint32_t    width() const { return width_; }
    uint32_t    height() const { return height_; }
    const TextureSettings& settings() const { return settings_; }

    // Where this texture came from: "texture:<path as passed to loadTexture>"
    // (used by scene serialization and network replication to reload it on
    // the other side); empty for raw/procedural uploads.
    std::string source;

    // The unresolved load path of a texture, or "" when it has none (null
    // pointer or procedural). Helper for serializers.
    static std::string pathOf(const std::shared_ptr<Texture>& t);

private:
    void upload(const unsigned char* rgba);

    VulkanContext& ctx_;
    TextureSettings settings_;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t mipLevels_ = 1;

    VkImage        image_   = VK_NULL_HANDLE;
    VkDeviceMemory memory_  = VK_NULL_HANDLE;
    VkImageView    view_    = VK_NULL_HANDLE;
    VkSampler      sampler_ = VK_NULL_HANDLE;
};

} // namespace vke
