#pragma once

#include <vulkan/vulkan.h>
#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vke {

class Texture;
class VulkanContext;

struct Vertex {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    glm::vec3 color{1.0f};
    glm::vec2 uv{0.0f};

    static VkVertexInputBindingDescription bindingDescription();
    static std::array<VkVertexInputAttributeDescription, 4> attributeDescriptions();
};

// The part of a model that uses one of the materials in its file. The
// material's color is already in the vertices. A mesh always has at least one.
struct Submesh {
    uint32_t first = 0, count = 0; // range in the index buffer
    std::string material;          // its name in the file
    std::shared_ptr<Texture> texture, normalTexture; // null = none
    float cutoff = 0;              // pixels with less alpha are left out
    float alpha = 1;
    bool transparent = false;
};

// Uploads RGBA8 pixels. srgb is off for data such as normals.
using TextureFactory = std::function<std::shared_ptr<Texture>(const unsigned char* rgba, uint32_t width,
                                                              uint32_t height, bool srgb)>;

// GPU mesh: device-local vertex and index buffers uploaded through a staging buffer.
class Mesh {
public:
    Mesh(VulkanContext& ctx,
         const std::vector<Vertex>& vertices,
         const std::vector<uint32_t>& indices);
    ~Mesh();

    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;

    // With flatColors, textures of the model are part of the vertex colors, for
    // shaders that do not read them.
    void bind(VkCommandBuffer cmd, bool flatColors = false) const;
    void draw(VkCommandBuffer cmd) const; // all submeshes
    const std::vector<Submesh>& submeshes() const { return submeshes_; }

    uint32_t indexCount() const { return indexCount_; }
    uint32_t vertexCount() const { return vertexCount_; }

    // Local bounds for editor picking and framing, including imported meshes.
    glm::vec3 boundsMin() const { return min_; }
    glm::vec3 boundsMax() const { return max_; }

    // CPU copy of an imported model's triangles (three indices each), so the
    // editor can pick its actual surface. Empty for other meshes.
    const std::vector<glm::vec3>& positions() const { return positions_; }
    const std::vector<uint32_t>& triangles() const { return triangles_; }

    // Where this mesh came from, for scene serialization: "primitive:cube",
    // "primitive:sphere", "primitive:plane" or "model:<path as passed to
    // loadModel>". Set by Renderer3D; empty for meshes built by hand.
    std::string source;

    // Loads a Wavefront .obj file (triangulated; normals computed if missing).
    static std::shared_ptr<Mesh> loadOBJ(VulkanContext& ctx, const std::string& path);

    // Loads a binary glTF (.glb) file: every mesh primitive of every node goes
    // into one static Mesh, with a submesh for each material. Skins and
    // animations are ignored, so rigged models come in at bind pose.
    static std::shared_ptr<Mesh> loadGLB(VulkanContext& ctx, const std::string& path,
                                         const TextureFactory& textures = {});

    // Built-in primitives (unit-sized, centered at the origin).
    static std::shared_ptr<Mesh> createCube(VulkanContext& ctx);
    static std::shared_ptr<Mesh> createPlane(VulkanContext& ctx);
    static std::shared_ptr<Mesh> createSphere(VulkanContext& ctx, int stacks = 24, int slices = 32);

private:
    static std::shared_ptr<Mesh> imported(VulkanContext& ctx, const std::vector<Vertex>& vertices,
                                          std::vector<uint32_t> indices);

    std::vector<Submesh> submeshes_;
    std::vector<glm::vec3> positions_;
    std::vector<uint32_t> triangles_;
    glm::vec3 min_{}, max_{};
    VulkanContext& ctx_;

    VkBuffer       vertexBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory vertexMemory_ = VK_NULL_HANDLE;
    VkBuffer       flatBuffer_   = VK_NULL_HANDLE; // the same with flat colors, only for textured models
    VkDeviceMemory flatMemory_   = VK_NULL_HANDLE;
    VkBuffer       indexBuffer_  = VK_NULL_HANDLE;
    VkDeviceMemory indexMemory_  = VK_NULL_HANDLE;

    uint32_t vertexCount_ = 0;
    uint32_t indexCount_  = 0;
};

} // namespace vke
