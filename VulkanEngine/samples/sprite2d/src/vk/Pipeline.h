#pragma once

#include "render/SpritePipeline.h"
#include "vk/VulkanContext.h"

// Backwards-compatible constructor for the standalone 2D sample.
using PipelineConfig = SpritePipelineConfig;

class Pipeline : public SpritePipeline {
public:
    Pipeline(const std::string& vertSpvPath, const std::string& fragSpvPath,
             VkRenderPass renderPass, const PipelineConfig& config = {})
        : SpritePipeline(VulkanContext::Get()->GetDevice(), VulkanContext::Get()->GetTextureSetLayout(),
                         vertSpvPath, fragSpvPath, renderPass, config) {}
};
