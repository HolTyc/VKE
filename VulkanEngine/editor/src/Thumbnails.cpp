#include "Thumbnails.hpp"

#include <vke/vulkan/Context.hpp>

#include <imgui.h>

#include <algorithm>
#include <chrono>

Thumbnails::Thumbnails(vke::VulkanContext& context) : context_(context) {
    // Matches the layout Dear ImGui draws with.
    const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                               VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout.bindingCount = 1;
    layout.pBindings = &binding;
    VK_CHECK(vkCreateDescriptorSetLayout(context_.device, &layout, nullptr, &layout_));

    const VkDescriptorPoolSize sizes{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, capacity};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool.maxSets = capacity;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &sizes;
    VK_CHECK(vkCreateDescriptorPool(context_.device, &pool, nullptr, &pool_));
}

Thumbnails::~Thumbnails() {
    if (image_.valid()) image_.wait();
    context_.waitIdle();
    entries_.clear();
    vkDestroyDescriptorPool(context_.device, pool_, nullptr);
    vkDestroyDescriptorSetLayout(context_.device, layout_, nullptr);
}

void Thumbnails::update() {
    const int frame = ImGui::GetFrameCount();
    if (image_.valid() && image_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const vke::Image image = image_.get();
        Entry& entry = entries_[loading_];
        const auto count = std::count_if(entries_.begin(), entries_.end(), [](auto& e) { return e.second.texture != nullptr; });
        if (entry.texture || count >= capacity) {
            context_.waitIdle();
            entry.texture.reset();
            if (count >= capacity)
                std::erase_if(entries_, [&](auto& e) { return e.first != loading_ && e.second.lastFrame < frame - 1; });
        }
        // A folder that shows more images than fit keeps its icons for the rest.
        const auto left = std::count_if(entries_.begin(), entries_.end(), [](auto& e) { return e.second.texture != nullptr; });
        if (!image.rgba.empty() && left < capacity)
            entries_[loading_].texture = std::make_unique<vke::Texture>(context_, pool_, layout_, image.rgba.data(),
                                                                       image.width, image.height, false);
        entries_[loading_].loaded = loadingTime_;
    }
    if (image_.valid()) return;
    for (auto& [file, entry] : entries_) {
        if (entry.wanted == entry.loaded || entry.lastFrame < frame - 1) continue;
        loading_ = file;
        loadingTime_ = entry.wanted;
        image_ = std::async(std::launch::async, vke::loadImage, file, size);
        break;
    }
}

const vke::Texture* Thumbnails::get(const std::filesystem::path& file) {
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(file, ec);
    if (ec) return nullptr;
    Entry& entry = entries_[file.string()];
    entry.wanted = time;
    entry.lastFrame = ImGui::GetFrameCount();
    return entry.texture.get();
}
