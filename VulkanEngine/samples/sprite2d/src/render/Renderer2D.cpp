#include "render/Renderer2D.h"
#include "vk/VulkanContext.h"
#include "core/Window.h"

Renderer2D::Renderer2D(VulkanContext& context, Window& window)
    : m_Context(context), m_Window(window) {
    m_Swapchain = std::make_unique<Swapchain>(context, window);

    m_DefaultPipeline = std::make_unique<Pipeline>(
        "shaders/sprite.vert.spv", "shaders/sprite.frag.spv", m_Swapchain->GetRenderPass());

    uint32_t white = 0xFFFFFFFF;
    m_WhiteTexture = Texture::Create(1, 1, &white, "white");

    VkCommandBufferAllocateInfo alloc{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    alloc.commandPool = m_Context.GetCommandPool();
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = FramesInFlight;
    VK_CHECK(vkAllocateCommandBuffers(m_Context.GetDevice(), &alloc, m_CommandBuffers));

    CreateSyncObjects();
    m_Batch = std::make_unique<SpriteBatch>(context.GetDevice(), FramesInFlight,
        [&context](auto size, auto usage, auto flags, auto& buffer, auto& memory) {
            context.CreateBuffer(size, usage, flags, buffer, memory);
        });
}

Renderer2D::~Renderer2D() {
    m_Context.WaitIdle();
    DestroySyncObjects();
}

void Renderer2D::CreateSyncObjects() {
    VkDevice device = m_Context.GetDevice();
    VkSemaphoreCreateInfo semInfo{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo fenceInfo{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (uint32_t i = 0; i < FramesInFlight; i++) {
        VK_CHECK(vkCreateSemaphore(device, &semInfo, nullptr, &m_ImageAvailable[i]));
        VK_CHECK(vkCreateFence(device, &fenceInfo, nullptr, &m_InFlightFences[i]));
    }
    m_RenderFinished.resize(m_Swapchain->GetImageCount());
    for (auto& sem : m_RenderFinished)
        VK_CHECK(vkCreateSemaphore(device, &semInfo, nullptr, &sem));
}

void Renderer2D::DestroySyncObjects() {
    VkDevice device = m_Context.GetDevice();
    for (uint32_t i = 0; i < FramesInFlight; i++) {
        vkDestroySemaphore(device, m_ImageAvailable[i], nullptr);
        vkDestroyFence(device, m_InFlightFences[i], nullptr);
    }
    for (auto sem : m_RenderFinished)
        vkDestroySemaphore(device, sem, nullptr);
    m_RenderFinished.clear();
}

void Renderer2D::RecreateSwapchain() {
    // If minimized, block until the window has a size again.
    VkExtent2D extent = m_Window.GetFramebufferExtent();
    while (extent.width == 0 || extent.height == 0) {
        m_Window.WaitEvents(0.5);
        extent = m_Window.GetFramebufferExtent();
        if (m_Window.ShouldClose())
            return;
    }
    m_Swapchain->Recreate();
    m_Window.ResetResized();

    // Image count may have changed; rebuild the per-image semaphores.
    m_Context.WaitIdle();
    DestroySyncObjects();
    CreateSyncObjects();
}

bool Renderer2D::BeginFrame() {
    VkDevice device = m_Context.GetDevice();
    vkWaitForFences(device, 1, &m_InFlightFences[m_CurrentFrame], VK_TRUE, UINT64_MAX);

    VkResult result = m_Swapchain->AcquireNextImage(m_ImageAvailable[m_CurrentFrame], &m_ImageIndex);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        RecreateSwapchain();
        return false;
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        ENGINE_ERROR("vkAcquireNextImageKHR failed (%d)", (int)result);
        std::abort();
    }

    vkResetFences(device, 1, &m_InFlightFences[m_CurrentFrame]);

    VkCommandBuffer cmd = m_CommandBuffers[m_CurrentFrame];
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    VK_CHECK(vkBeginCommandBuffer(cmd, &begin));

    VkClearValue clear{};
    clear.color = {{ m_ClearColor.r, m_ClearColor.g, m_ClearColor.b, m_ClearColor.a }};

    VkRenderPassBeginInfo rp{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rp.renderPass = m_Swapchain->GetRenderPass();
    rp.framebuffer = m_Swapchain->GetFramebuffer(m_ImageIndex);
    rp.renderArea.extent = m_Swapchain->GetExtent();
    rp.clearValueCount = 1;
    rp.pClearValues = &clear;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

    VkExtent2D extent = m_Swapchain->GetExtent();
    VkViewport viewport{ 0.0f, 0.0f, (float)extent.width, (float)extent.height, 0.0f, 1.0f };
    VkRect2D scissor{ { 0, 0 }, extent };
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    m_FrameActive = true;
    return true;
}

void Renderer2D::EndFrame() {
    if (!m_FrameActive)
        return;
    VkCommandBuffer cmd = m_CommandBuffers[m_CurrentFrame];
    vkCmdEndRenderPass(cmd);
    VK_CHECK(vkEndCommandBuffer(cmd));

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &m_ImageAvailable[m_CurrentFrame];
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &m_RenderFinished[m_ImageIndex];
    VK_CHECK(vkQueueSubmit(m_Context.GetGraphicsQueue(), 1, &submit, m_InFlightFences[m_CurrentFrame]));

    VkResult result = m_Swapchain->Present(m_RenderFinished[m_ImageIndex], m_ImageIndex);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR || m_Window.WasResized()) {
        RecreateSwapchain();
    } else if (result != VK_SUCCESS) {
        ENGINE_ERROR("vkQueuePresentKHR failed (%d)", (int)result);
        std::abort();
    }

    m_FrameActive = false;
    m_CurrentFrame = (m_CurrentFrame + 1) % FramesInFlight;
}

void Renderer2D::BeginScene(const Camera2D& camera) {
    VkCommandBuffer cmd = m_CommandBuffers[m_CurrentFrame];
    auto& pipeline = m_CustomPipeline ? *m_CustomPipeline : *m_DefaultPipeline;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.GetHandle());
    VkExtent2D extent = m_Swapchain->GetExtent();
    m_Batch->Begin(cmd, m_CurrentFrame, pipeline.GetLayout(), camera,
                   static_cast<float>(extent.width) / extent.height);
}

void Renderer2D::DrawQuad(const glm::vec2& position, const glm::vec2& size, float rotationRadians,
                          const glm::vec4& color, const std::shared_ptr<Texture>& texture) {
    m_Batch->DrawQuad(position, size, rotationRadians, color,
                      (texture ? texture : m_WhiteTexture)->GetDescriptorSet());
}

void Renderer2D::EndScene() {
    m_Batch->End();
}
