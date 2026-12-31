#pragma once

#include <vulkan/vulkan.h>

#include <string>
#include <vector>

// Graphics pipeline for 2D rendering. This is the advanced-user entry point
// for custom shaders: build one from your own SPIR-V files and hand it to
// Renderer2D::SetCustomPipeline(). The vertex layout (QuadVertex), descriptor
// set 0 (one combined image sampler) and the 64-byte vertex-stage push
// constant (view-projection matrix) are fixed contracts; everything else in
// the fragment shader is yours.
struct SpritePipelineConfig {
    VkPrimitiveTopology Topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    bool AlphaBlend = true;
    VkSampleCountFlagBits Samples = VK_SAMPLE_COUNT_1_BIT; // as in the render pass
    uint32_t Textures = 1; // up to 2, each in a descriptor set of its own
};

class SpritePipeline {
public:
    SpritePipeline(VkDevice device, VkDescriptorSetLayout textureLayout,
                   const std::string& vertSpvPath, const std::string& fragSpvPath,
                   VkRenderPass renderPass, const SpritePipelineConfig& config = {});
    ~SpritePipeline();

    SpritePipeline(const SpritePipeline&) = delete;
    SpritePipeline& operator=(const SpritePipeline&) = delete;

    VkPipeline       GetHandle() const { return m_Pipeline; }
    VkPipelineLayout GetLayout() const { return m_Layout; }

private:
    static std::vector<char> ReadFile(const std::string& path);
    VkShaderModule CreateShaderModule(const std::vector<char>& code) const;

    VkDevice         m_Device;
    VkPipeline       m_Pipeline = VK_NULL_HANDLE;
    VkPipelineLayout m_Layout = VK_NULL_HANDLE;
};
