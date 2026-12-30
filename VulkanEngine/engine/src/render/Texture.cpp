#include "vke/Texture.hpp"

#include "vke/vulkan/Context.hpp"

#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace vke {

namespace {

// Staging upload + blit-chain mip generation, one-shot on the graphics queue.
void fillImage(VulkanContext& ctx, VkImage image, const unsigned char* rgba,
               uint32_t width, uint32_t height, uint32_t mipLevels) {
    const VkDeviceSize size = VkDeviceSize(width) * height * 4;
    VkBuffer staging;
    VkDeviceMemory stagingMemory;
    ctx.createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     staging, stagingMemory);
    void* mapped = nullptr;
    vkMapMemory(ctx.device, stagingMemory, 0, size, 0, &mapped);
    std::memcpy(mapped, rgba, static_cast<size_t>(size));
    vkUnmapMemory(ctx.device, stagingMemory);

    VkCommandBuffer cmd = ctx.beginSingleTimeCommands();

    auto barrier = [&](uint32_t baseMip, uint32_t mipCount, VkImageLayout from,
                       VkImageLayout to, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                       VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, baseMip, mipCount, 0, 1};
        b.srcAccessMask = srcAccess;
        b.dstAccessMask = dstAccess;
        vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    };

    barrier(0, mipLevels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    vkCmdCopyBufferToImage(cmd, staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                           &region);

    // Each level: previous level TRANSFER_SRC, blit down, then mark it ready.
    int32_t mipW = static_cast<int32_t>(width);
    int32_t mipH = static_cast<int32_t>(height);
    for (uint32_t i = 1; i < mipLevels; ++i) {
        barrier(i - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT);

        const int32_t nextW = std::max(mipW / 2, 1);
        const int32_t nextH = std::max(mipH / 2, 1);
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1};
        blit.srcOffsets[1] = {mipW, mipH, 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1};
        blit.dstOffsets[1] = {nextW, nextH, 1};
        vkCmdBlitImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);

        barrier(i - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT,
                VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        mipW = nextW;
        mipH = nextH;
    }
    barrier(mipLevels - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

    ctx.endSingleTimeCommands(cmd);

    vkDestroyBuffer(ctx.device, staging, nullptr);
    vkFreeMemory(ctx.device, stagingMemory, nullptr);
}

} // namespace

Texture::Texture(VulkanContext& ctx, VkDescriptorPool pool, VkDescriptorSetLayout layout,
                 const std::string& path, bool srgb)
    : ctx_(ctx) {
    int w = 0, h = 0, channels = 0;
    stbi_uc* pixels = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (!pixels)
        throw std::runtime_error("Failed to load texture '" + path + "'");
    width_ = static_cast<uint32_t>(w);
    height_ = static_cast<uint32_t>(h);
    upload(pixels, pool, layout, srgb);
    stbi_image_free(pixels);
    source = "file:" + path;
}

Texture::Texture(VulkanContext& ctx, VkDescriptorPool pool, VkDescriptorSetLayout layout,
                 const unsigned char* rgba, uint32_t width, uint32_t height, bool srgb)
    : ctx_(ctx), width_(width), height_(height) {
    upload(rgba, pool, layout, srgb);
}

void Texture::upload(const unsigned char* rgba, VkDescriptorPool pool,
                     VkDescriptorSetLayout layout, bool srgb) {
    // Albedo inputs are sRGB-encoded; an SRGB view makes sampling linear.
    const VkFormat format = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;

    // Mip chain only where linear blits are supported (they are on desktop
    // drivers and lavapipe; anything exotic just gets one level).
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(ctx_.physicalDevice, format, &props);
    const bool canBlit =
        (props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) &&
        (props.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) &&
        (props.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT);
    mipLevels_ = canBlit ? static_cast<uint32_t>(
                               std::floor(std::log2(std::max(width_, height_)))) + 1
                         : 1;

    ctx_.createImage(width_, height_, format, VK_IMAGE_TILING_OPTIMAL,
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                         VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, image_, memory_, mipLevels_);
    fillImage(ctx_, image_, rgba, width_, height_, mipLevels_);
    view_ = ctx_.createImageView(image_, format, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels_);

    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.maxLod = static_cast<float>(mipLevels_);
    sampler.anisotropyEnable = ctx_.anisotropy > 1;
    sampler.maxAnisotropy = ctx_.anisotropy;
    VK_CHECK(vkCreateSampler(ctx_.device, &sampler, nullptr, &sampler_));

    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = pool_ = pool;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &layout;
    VK_CHECK(vkAllocateDescriptorSets(ctx_.device, &alloc, &set_));

    VkDescriptorImageInfo imageInfo{sampler_, view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set_;
    write.dstBinding = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.descriptorCount = 1;
    write.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(ctx_.device, 1, &write, 0, nullptr);
}

Texture::~Texture() {
    vkDestroySampler(ctx_.device, sampler_, nullptr);
    vkDestroyImageView(ctx_.device, view_, nullptr);
    vkDestroyImage(ctx_.device, image_, nullptr);
    vkFreeMemory(ctx_.device, memory_, nullptr);
    if (set_) vkFreeDescriptorSets(ctx_.device, pool_, 1, &set_);
}

Image loadImage(const std::string& path, uint32_t maxSize) {
    int w = 0, h = 0, channels = 0;
    stbi_uc* pixels = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (!pixels) return {};
    Image out;
    const uint32_t largest = static_cast<uint32_t>(std::max(w, h));
    const float scale = maxSize && largest > maxSize ? float(maxSize) / largest : 1.f;
    out.width = std::max(1u, static_cast<uint32_t>(w * scale));
    out.height = std::max(1u, static_cast<uint32_t>(h * scale));
    out.rgba.resize(size_t(out.width) * out.height * 4);
    // Average the source pixels below each target pixel.
    for (uint32_t y = 0; y < out.height; ++y)
        for (uint32_t x = 0; x < out.width; ++x) {
            const uint64_t x0 = uint64_t(x) * w / out.width, x1 = std::max(x0 + 1, uint64_t(x + 1) * w / out.width);
            const uint64_t y0 = uint64_t(y) * h / out.height, y1 = std::max(y0 + 1, uint64_t(y + 1) * h / out.height);
            uint64_t sum[4] = {};
            for (uint64_t sy = y0; sy < y1; ++sy)
                for (uint64_t sx = x0; sx < x1; ++sx)
                    for (int c = 0; c < 4; ++c) sum[c] += pixels[(sy * w + sx) * 4 + c];
            for (int c = 0; c < 4; ++c)
                out.rgba[(size_t(y) * out.width + x) * 4 + c] =
                    static_cast<unsigned char>(sum[c] / ((x1 - x0) * (y1 - y0)));
        }
    stbi_image_free(pixels);
    return out;
}

} // namespace vke
