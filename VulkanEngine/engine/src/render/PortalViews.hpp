#pragma once

#include "vke/vulkan/Context.hpp"
#include "vke/vulkan/Pipeline.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <vector>

namespace vke {

struct GlobalUBO;

// The GPU side of portals: textures that hold what is seen through them, one
// set of globals (camera, lights) per view, and the pipeline that draws the
// openings. Renderer3D decides what to draw.
//
// Views are recorded into a command buffer of their own that runs before the
// frame's, so textures can be reused as soon as the view that needed them has
// been recorded. Everything runs on one queue, with a barrier in between.
class PortalViews {
public:
    static constexpr int maxViews = 16; // per frame

    PortalViews(VulkanContext& ctx, VkRenderPass scenePass, VkPipelineLayout layout, VkDescriptorSetLayout globals,
                VkDescriptorSetLayout texture, VkFormat colorFormat, VkExtent2D extent);
    ~PortalViews();
    PortalViews(const PortalViews&) = delete;
    PortalViews& operator=(const PortalViews&) = delete;

    void resize(VkExtent2D extent); // the device must be idle

    // Starts a frame. All textures are free again.
    void begin(uint32_t frame);
    // Ends recording. Null when no view was drawn.
    VkCommandBuffer end();

    // The next view's globals, or null when the budget is used up.
    VkDescriptorSet globals(const GlobalUBO& ubo);
    int acquire(); // a texture to draw into
    void release(int target) { free_.push_back(target); }
    VkDescriptorSet texture(int target) const { return targets_[target].set; }

    // Between these, draw the view into the returned command buffer.
    VkCommandBuffer beginView(int target, const VkRect2D& area, const glm::vec4& clear);
    void endView();

    const Pipeline& pipeline() const { return *pipeline_; }

private:
    struct Target {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    static constexpr int maxTargets = 32;

    void createPass();
    void createDepth();
    void destroyTargets();

    VulkanContext& ctx_;
    VkFormat colorFormat_, depthFormat_;
    VkExtent2D extent_;
    VkRenderPass pass_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout textureLayout_;
    std::unique_ptr<Pipeline> pipeline_;

    VkImage depth_ = VK_NULL_HANDLE; // shared: views are drawn one after another
    VkDeviceMemory depthMemory_ = VK_NULL_HANDLE;
    VkImageView depthView_ = VK_NULL_HANDLE;
    std::vector<Target> targets_;
    std::vector<int> free_;

    VkBuffer buffer_ = VK_NULL_HANDLE; // maxViews blocks for each frame in flight
    VkDeviceMemory bufferMemory_ = VK_NULL_HANDLE;
    char* mapped_ = nullptr;
    VkDeviceSize block_ = 0;
    std::vector<VkDescriptorSet> sets_;
    std::vector<VkCommandBuffer> commands_;

    uint32_t frame_ = 0;
    int views_ = 0;
    bool recording_ = false;
};

} // namespace vke
