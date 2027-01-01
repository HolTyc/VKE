#include "vke/vulkan/Pipeline.hpp"

#include "vke/Mesh.hpp"
#include "vke/SkinnedModel.hpp"

#include <array>
#include <fstream>

namespace vke {

Spirv readSpirv(const std::string& path) {
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file) throw std::runtime_error("Missing shader file " + path);
    const auto size = static_cast<size_t>(file.tellg());
    Spirv code(size / sizeof(uint32_t));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(code.data()), static_cast<std::streamsize>(code.size() * sizeof(uint32_t)));
    if (!file || size % sizeof(uint32_t) || code.size() < 5 || code[0] != 0x07230203) // the header
        throw std::runtime_error("Not a SPIR-V file: " + path);
    return code;
}

VkShaderModule createShaderModule(const VulkanContext& ctx, const Spirv& code) {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = code.size() * sizeof(uint32_t);
    info.pCode = code.data();
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(ctx.device, &info, nullptr, &module));
    return module;
}

Pipeline::Pipeline(const VulkanContext& ctx, VkRenderPass renderPass, VkPipelineLayout layout,
                   const Spirv& vert, const Spirv& frag, PipelineOptions options)
    : ctx_(ctx) {
    VkShaderModule vertModule = createShaderModule(ctx_, vert);
    VkShaderModule fragModule = frag.empty() ? VK_NULL_HANDLE : createShaderModule(ctx_, frag);

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertModule;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragModule;
    stages[1].pName = "main";

    std::vector<VkVertexInputBindingDescription> bindings = {Vertex::bindingDescription()};
    auto baseAttrs = Vertex::attributeDescriptions();
    std::vector<VkVertexInputAttributeDescription> attributes(baseAttrs.begin(),
                                                              baseAttrs.end());
    if (options.positionOnly) attributes.resize(1);
    if (options.skinned) {
        bindings.push_back(SkinVertex::bindingDescription());
        for (const auto& attr : SkinVertex::attributeDescriptions())
            attributes.push_back(attr);
    }
    if (options.instanced) {
        bindings.push_back({1, sizeof(Instance), VK_VERTEX_INPUT_RATE_INSTANCE});
        for (uint32_t i = 0; i < 5; ++i) // four columns and the tint
            attributes.push_back({4 + i, 1, VK_FORMAT_R32G32B32A32_SFLOAT, i * uint32_t(sizeof(glm::vec4))});
    }

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = static_cast<uint32_t>(bindings.size());
    vertexInput.pVertexBindingDescriptions = bindings.data();
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
    vertexInput.pVertexAttributeDescriptions = attributes.data();

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    // No culling: keeps arbitrary OBJ files and generated meshes visible without
    // winding-order headaches. Tighten to BACK_BIT for production scenes.
    rasterizer.cullMode = options.cullBackFaces ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    if (options.overlay) {
        rasterizer.depthClampEnable = ctx_.depthClamp;
        rasterizer.depthBiasEnable = VK_TRUE;
        rasterizer.depthBiasConstantFactor = options.reversedDepth ? 4 : -4;
        rasterizer.depthBiasSlopeFactor = options.reversedDepth ? 2 : -2;
    } else if (options.shadow) {
        // Things in front of the map's near side still cast shadows.
        rasterizer.depthClampEnable = ctx_.depthClamp;
        rasterizer.depthBiasEnable = VK_TRUE;
        rasterizer.depthBiasConstantFactor = 2;
        rasterizer.depthBiasSlopeFactor = 2;
    }

    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = options.shadow ? VK_SAMPLE_COUNT_1_BIT : SCENE_SAMPLES;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = !options.transparent;
    depthStencil.depthCompareOp = options.reversedDepth
        ? (options.overlay ? VK_COMPARE_OP_GREATER_OR_EQUAL : VK_COMPARE_OP_GREATER)
        : (options.overlay ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS);

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
        VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blendAttachment.blendEnable = options.transparent;
    blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;

    VkPipelineColorBlendStateCreateInfo colorBlend{};
    colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    VkPipelineColorBlendAttachmentState blends[2]{blendAttachment, {}};
    if (options.writeData) blends[1].colorWriteMask = blendAttachment.colorWriteMask;
    if (options.unusedOutput) blends[1] = blendAttachment;
    colorBlend.attachmentCount = options.shadow ? 0 : (options.dataPass || options.unusedOutput) ? 2 : 1;
    colorBlend.pAttachments = blends;

    std::array<VkDynamicState, 2> dynamicStates = {VK_DYNAMIC_STATE_VIEWPORT,
                                                   VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.stageCount = frag.empty() ? 1 : 2;
    info.pStages = stages;
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &inputAssembly;
    info.pViewportState = &viewportState;
    info.pRasterizationState = &rasterizer;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depthStencil;
    info.pColorBlendState = &colorBlend;
    info.pDynamicState = &dynamicState;
    info.layout = layout;
    info.renderPass = renderPass;
    info.subpass = 0;

    VK_CHECK(vkCreateGraphicsPipelines(ctx_.device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline_));

    vkDestroyShaderModule(ctx_.device, vertModule, nullptr);
    vkDestroyShaderModule(ctx_.device, fragModule, nullptr);
}

Pipeline::~Pipeline() {
    vkDestroyPipeline(ctx_.device, pipeline_, nullptr);
}

void Pipeline::bind(VkCommandBuffer cmd) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
}

} // namespace vke
