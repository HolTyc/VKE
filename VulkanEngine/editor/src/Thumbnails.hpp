#pragma once

#include <vke/Texture.hpp>

#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <unordered_map>

// Small previews of the project's images. They live apart from the renderer's
// textures, whose budget belongs to the scene. Files are decoded one at a time
// on another thread so that opening a folder of large images stays smooth.
class Thumbnails {
public:
    explicit Thumbnails(vke::VulkanContext& context);
    ~Thumbnails();

    // Call once per frame before the first get().
    void update();
    // The preview, or null while it loads and for files that are not images.
    // Valid for the current frame.
    const vke::Texture* get(const std::filesystem::path& file);

private:
    static constexpr uint32_t capacity = 200, size = 128;

    struct Entry {
        std::unique_ptr<vke::Texture> texture;
        std::filesystem::file_time_type loaded{}, wanted{};
        int lastFrame = 0;
    };

    vke::VulkanContext& context_;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout layout_ = VK_NULL_HANDLE;
    std::unordered_map<std::string, Entry> entries_;
    std::string loading_;
    std::filesystem::file_time_type loadingTime_{};
    std::future<vke::Image> image_;
};
