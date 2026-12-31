#pragma once

#include "SpriteVertex.h"

#include <functional>
#include <vector>

// The standalone sample and VKE editor both record sprites into their
// current render pass. The host owns the pipeline, textures and frame fences.
struct Camera2D {
    glm::vec2 Position{0.0f};
    float Zoom = 1.0f;
    float OrthoSize = 5.0f; // half the visible height at unit zoom

    glm::mat4 GetViewProjection(float aspectRatio) const;
};

class SpriteBatch {
public:
    static constexpr uint32_t MaxQuads = 20000;
    struct Stats {
        uint32_t DrawCalls = 0;
        uint32_t QuadCount = 0;
    };

    using CreateBuffer = std::function<void(VkDeviceSize, VkBufferUsageFlags,
                                            VkMemoryPropertyFlags, VkBuffer&, VkDeviceMemory&)>;
    SpriteBatch(VkDevice device, uint32_t framesInFlight, const CreateBuffer& createBuffer);
    SpriteBatch(const SpriteBatch&) = delete;
    SpriteBatch& operator=(const SpriteBatch&) = delete;

    void Begin(VkCommandBuffer cmd, uint32_t frame, VkPipelineLayout layout,
               const Camera2D& camera, float aspect);
    void DrawQuad(glm::vec2 position, glm::vec2 size, float rotationRadians,
                  const glm::vec4& color, VkDescriptorSet texture);
    // Unit quad through an arbitrary matrix, for sprites below a parent.
    void DrawQuad(const glm::mat4& model, const glm::vec4& color, VkDescriptorSet texture,
                  const glm::vec4& uv = {0, 0, 1, 1});
    // Set 1 of what is drawn from now on, for pipelines with two textures.
    void SetSecondTexture(VkDescriptorSet texture);
    void End();
    const Stats& GetStats() const { return m_Stats; }

private:
    struct Buffer {
        Buffer() = default;
        ~Buffer();
        Buffer(const Buffer&) = delete;
        Buffer& operator=(const Buffer&) = delete;

        VkDevice device{};
        VkBuffer handle{};
        VkDeviceMemory memory{};
        void* mapped{};
    };
    void Flush();

    std::vector<Buffer> m_Vertices;
    Buffer m_Indices;
    QuadVertex* m_Mapped = nullptr;
    VkCommandBuffer m_Cmd{};
    VkPipelineLayout m_Layout{};
    VkDescriptorSet m_Texture{}, m_Second{};
    uint32_t m_BatchStartQuad = 0;
    bool m_WarnedFull = false;
    Stats m_Stats;
};
