#include "SpriteBatch.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstdio>
#include <stdexcept>

glm::mat4 Camera2D::GetViewProjection(float aspectRatio) const {
    float halfH = OrthoSize / Zoom;
    float halfW = halfH * aspectRatio;
    glm::mat4 proj = glm::ortho(-halfW, halfW, -halfH, halfH, -1.0f, 1.0f);
    proj[1][1] *= -1.0f; // Vulkan clip space is Y-down; flip so world Y is up
    glm::mat4 view = glm::translate(glm::mat4(1.0f), glm::vec3(-Position, 0.0f));
    return proj * view;
}

SpriteBatch::SpriteBatch(VkDevice device, uint32_t framesInFlight, const CreateBuffer& createBuffer)
    : m_Vertices(framesInFlight) {
    auto allocate = [&](Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage) {
        buffer.device = device;
        createBuffer(size, usage, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                         VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, buffer.handle, buffer.memory);
        if (vkMapMemory(device, buffer.memory, 0, size, 0, &buffer.mapped) != VK_SUCCESS)
            throw std::runtime_error("Failed to map sprite buffer");
    };
    for (Buffer& buffer : m_Vertices)
        allocate(buffer, MaxQuads * 4 * sizeof(QuadVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    allocate(m_Indices, MaxQuads * 6 * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    auto* indices = static_cast<uint32_t*>(m_Indices.mapped);
    constexpr uint32_t pattern[] = {0, 1, 2, 2, 3, 0};
    for (uint32_t q = 0; q < MaxQuads; ++q)
        for (auto index : pattern) *indices++ = q * 4 + index;
}

SpriteBatch::Buffer::~Buffer() {
    if (mapped) vkUnmapMemory(device, memory);
    if (handle) vkDestroyBuffer(device, handle, nullptr);
    if (memory) vkFreeMemory(device, memory, nullptr);
}

void SpriteBatch::Begin(VkCommandBuffer cmd, uint32_t frame, VkPipelineLayout layout,
                        const Camera2D& camera, float aspect) {
    m_Cmd = cmd;
    m_Layout = layout;
    m_Mapped = static_cast<QuadVertex*>(m_Vertices[frame].mapped);
    glm::mat4 viewProj = camera.GetViewProjection(aspect);
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(viewProj), &viewProj);
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_Vertices[frame].handle, &offset);
    vkCmdBindIndexBuffer(cmd, m_Indices.handle, 0, VK_INDEX_TYPE_UINT32);
    m_BatchStartQuad = 0;
    m_Texture = m_Second = VK_NULL_HANDLE;
    m_WarnedFull = false;
    m_Stats = {};
}

void SpriteBatch::DrawQuad(glm::vec2 position, glm::vec2 size, float rotationRadians,
                           const glm::vec4& color, VkDescriptorSet texture) {
    const float c = std::cos(rotationRadians), s = std::sin(rotationRadians);
    glm::mat4 model(1.0f);
    model[0] = {c * size.x, s * size.x, 0, 0};
    model[1] = {-s * size.y, c * size.y, 0, 0};
    model[3] = {position, 0, 1};
    DrawQuad(model, color, texture);
}

void SpriteBatch::DrawQuad(const glm::mat4& model, const glm::vec4& color, VkDescriptorSet texture,
                           const glm::vec4& uv) {
    if (!m_Cmd) return;
    if (m_Stats.QuadCount >= MaxQuads) {
        if (!m_WarnedFull)
            std::fprintf(stderr, "Sprite limit (%u) reached, extra quads dropped\n", MaxQuads);
        m_WarnedFull = true;
        return;
    }

    if (texture != m_Texture) {
        Flush();
        m_Texture = texture;
    }

    static constexpr glm::vec2 kCorners[4] = { {-.5f,-.5f}, {.5f,-.5f}, {.5f,.5f}, {-.5f,.5f} };
    const glm::vec2 uvs[4] = { {uv.x,uv.w}, {uv.z,uv.w}, {uv.z,uv.y}, {uv.x,uv.y} };
    const glm::vec2 x(model[0]), y(model[1]), origin(model[3]);
    QuadVertex* v = m_Mapped + (size_t)m_Stats.QuadCount * 4;
    for (int i = 0; i < 4; i++) {
        v[i].Position = origin + x * kCorners[i].x + y * kCorners[i].y;
        v[i].UV = uvs[i];
        v[i].Color = color;
    }
    m_Stats.QuadCount++;
}

void SpriteBatch::Flush() {
    uint32_t count = m_Stats.QuadCount - m_BatchStartQuad;
    if (!count) return;
    vkCmdBindDescriptorSets(m_Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_Layout,
                            0, 1, &m_Texture, 0, nullptr);
    vkCmdDrawIndexed(m_Cmd, count * 6, 1, m_BatchStartQuad * 6, 0, 0);
    ++m_Stats.DrawCalls;
    m_BatchStartQuad = m_Stats.QuadCount;
}

void SpriteBatch::SetSecondTexture(VkDescriptorSet texture) {
    if (!m_Cmd || texture == m_Second) return;
    Flush();
    m_Second = texture;
    vkCmdBindDescriptorSets(m_Cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_Layout, 1, 1, &m_Second, 0, nullptr);
}

void SpriteBatch::End() {
    Flush();
    m_Cmd = VK_NULL_HANDLE;
}
