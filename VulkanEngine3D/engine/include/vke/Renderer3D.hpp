#pragma once

#include "Core.hpp"
#include "Mesh.hpp"
#include "Scene.hpp"
#include "SkinnedModel.hpp"
#include "Texture.hpp"
#include "vulkan/Context.hpp"
#include "vulkan/Pipeline.hpp"
#include "vulkan/PostProcess.hpp"
#include "vulkan/ShadowMap.hpp"
#include "vulkan/Swapchain.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace vke {

class Window;

// GPU-side light, std140-compatible with the GLSL Light struct.
struct GpuLight {
    glm::vec4 position{0.0f};            // xyz = position, w = type (0 dir, 1 point, 2 spot)
    glm::vec4 color{1.0f};               // rgb = color, w = intensity
    glm::vec4 direction{0, -1, 0, 10};   // xyz = forward, w = range
    glm::vec4 cone{0.0f};                // x = cos(innerAngle), y = cos(outerAngle) (spot only)
};

struct GlobalUBO {
    glm::mat4 view{1.0f};
    glm::mat4 proj{1.0f};
    glm::vec4 camPos{0.0f};
    glm::vec4 ambient{0.05f, 0.05f, 0.07f, 1.0f};
    GpuLight  lights[MAX_LIGHTS];
    alignas(16) int lightCount = 0;
    alignas(16) glm::mat4 shadowViewProj{1.0f};
    // x = shadow light index (-1 disables), y = texel size,
    // z = depth bias, w = normal bias.
    alignas(16) glm::vec4 shadowParams{-1.0f, 0.0f, 0.0f, 0.0f};
};

struct PushData {
    glm::mat4 model{1.0f};
    glm::vec4 albedo{1.0f};
    glm::vec4 params{32.0f, 0.5f, 1.0f, 1.0f};   // x = shininess, y = specular,
                                                  // z = uv scale, w = receive shadows
    glm::vec4 emissive{0.0f, 0.0f, 0.0f, 1.0f};  // rgb = emissive color * intensity,
                                                 // w = normal-map strength
};

static_assert(sizeof(GpuLight) == 64, "GpuLight must match GLSL std140");
static_assert(offsetof(GlobalUBO, shadowViewProj) == 688,
              "GlobalUBO shadow matrix must match GLSL std140");
static_assert(offsetof(GlobalUBO, shadowParams) == 752,
              "GlobalUBO shadow parameters must match GLSL std140");
static_assert(sizeof(GlobalUBO) == 768, "GlobalUBO must match GLSL std140");
static_assert(sizeof(PushData) == 112, "PushData exceeds its shader ABI");

enum class Primitive { Cube, Sphere, Plane };

// Forward renderer with depth buffering. Hides the swapchain, command buffers
// and pipelines; exposes beginFrame / renderScene / endFrame plus resource
// creation (meshes, custom shaders).
class Renderer3D {
public:
    explicit Renderer3D(Window& window);
    ~Renderer3D();

    Renderer3D(const Renderer3D&) = delete;
    Renderer3D& operator=(const Renderer3D&) = delete;

    // Returns VK_NULL_HANDLE when the frame must be skipped (swapchain rebuild).
    // Passing the scene records its shadow pass before opening the main pass.
    // The no-argument overload preserves manual-rendering compatibility but
    // cannot prepare shadows before renderScene() is called.
    VkCommandBuffer beginFrame();
    VkCommandBuffer beginFrame(Scene& scene);
    void renderScene(Scene& scene);
    void endFrame();
    void waitIdle() const;

    // ---- resources -----------------------------------------------------
    std::shared_ptr<Mesh> primitive(Primitive p);
    // Loads a Wavefront .obj or binary glTF .glb model (chosen by extension).
    // Paths are relative to assets/ unless absolute. Loaded models are cached
    // by path, so repeated loads share one GPU mesh.
    std::shared_ptr<Mesh> loadModel(const std::string& modelPath);

    // Loads a rigged .glb (skin + animation clips) for use with
    // SkinnedMeshRendererComponent. Path rules as loadModel; cached by path
    // (the filter only applies on first load). nodeFilter may return false
    // to drop mesh nodes by name (e.g. bundled weapon variants).
    std::shared_ptr<SkinnedModel> loadSkinnedModel(
        const std::string& modelPath,
        const std::function<bool(const std::string& nodeName)>& nodeFilter = {});

    // Loads a texture (png/jpg/... via stb_image) for one of the Material
    // texture slots. Path rules as loadModel; cached by path + settings. The
    // defaults (sRGB, mipmapped, bilinear, repeat) suit color maps; pass
    // {.srgb = false} for normal/specular maps, {.nearest = true} for pixel
    // art, {.clamp = true} for non-tiling decals.
    std::shared_ptr<Texture> loadTexture(const std::string& texturePath,
                                         const TextureSettings& settings = {});

    // Builds a texture from raw RGBA8 pixels (row-major, 4 bytes/texel) —
    // procedural gradients, noise, generated normal maps. Not cached; the
    // returned pointer is the only handle (materials using it keep it alive).
    std::shared_ptr<Texture> createTexture(const unsigned char* rgba,
                                           uint32_t width, uint32_t height,
                                           const TextureSettings& settings = {});

    // Extra root for relative asset paths (a project directory). When set,
    // relative paths are tried against it first, then fall back to the
    // build-time asset dir. Empty string disables it.
    void setAssetRoot(const std::string& dir) { assetRoot_ = dir; }
    const std::string& assetRoot() const { return assetRoot_; }

    // Renders the scene from this entity's camera instead of primaryCamera()
    // (0 = off). Lets an editor fly its own camera without touching which
    // scene camera is "primary" — i.e. without dirtying serialized data.
    void setCameraOverride(uint32_t entityId) { cameraOverride_ = entityId; }
    uint32_t cameraOverride() const { return cameraOverride_; }

    // Registers a custom shader pair (compiled SPIR-V). Paths are relative to the
    // asset directory unless absolute. Materials reference the shader by name.
    void registerShader(const std::string& name,
                        const std::string& vertSpvPath,
                        const std::string& fragSpvPath);
    std::vector<std::string> shaderNames() const;

    // Same, but for skinned meshes: the pipeline gets the SkinVertex binding
    // and the bone-palette set (set 1). Copy the declarations from
    // skinned.vert when writing a custom one. SkinnedMeshRendererComponent
    // materials look their shader up here, falling back to "skinned".
    void registerSkinnedShader(const std::string& name,
                               const std::string& vertSpvPath,
                               const std::string& fragSpvPath);

    // ---- post-processing -------------------------------------------------
    // Registers a fullscreen post-process shader pair (compiled SPIR-V, paths
    // resolved like registerShader) and enables it. While enabled the scene
    // renders into an offscreen texture which the shader composites onto the
    // swapchain; ImGui always draws on top, unfiltered.
    void setPostProcessShader(const std::string& vertSpvPath,
                              const std::string& fragSpvPath);
    void setPostProcessEnabled(bool enabled) { postEnabled_ = enabled; }
    bool postProcessEnabled() const { return postEnabled_ && post_ != nullptr; }

    // Ends the offscreen scene pass and draws the fullscreen quad into the
    // swapchain pass. Application::run calls this between renderScene and the
    // ImGui render; endFrame also invokes it as a safety net. No-op while
    // post-processing is disabled.
    void applyPostProcess();

    float postProcessTime     = 0.0f;  // seconds; drive from the game loop
    float postProcessStrength = 1.0f;  // 0 = clean image, 1 = full effect
    glm::vec4 postProcessParams{0.0f}; // extra shader-defined tuning values

    glm::vec4 clearColor{0.045f, 0.05f, 0.07f, 1.0f};
    glm::vec3 ambientLight{0.06f, 0.06f, 0.08f};

    bool shadowsEnabled = true;
    float shadowDepthBiasConstant = 1.25f;
    float shadowDepthBiasSlope = 1.75f;
    uint32_t shadowMapResolution() const { return shadowMap_->resolution(); }

    // ---- advanced access (custom passes, ImGui, ...) --------------------
    VulkanContext& context() { return *ctx_; }
    Swapchain&     swapchain() { return *swapchain_; }
    VkCommandBuffer currentCommandBuffer() const { return commandBuffers_[frameIndex_]; }
    VkPipelineLayout pipelineLayout() const { return pipelineLayout_; }

private:
    VkCommandBuffer beginFrameInternal(Scene* shadowScene);
    void beginScenePass(VkCommandBuffer cmd);
    void updateGlobalData(Scene& scene, bool prepareShadows);
    void recordShadowPass(Scene& scene);
    void createDescriptorResources();
    void recreateSwapchain();
    std::string resolvePath(const std::string& path) const;
    void recordScreenshotCopy(VkCommandBuffer cmd);
    void writeScreenshot();

    Window& window_;
    std::unique_ptr<VulkanContext> ctx_;
    std::unique_ptr<Swapchain> swapchain_;
    std::unique_ptr<ShadowMap> shadowMap_;
    std::unique_ptr<Pipeline> shadowPipeline_;
    std::unique_ptr<Pipeline> skinnedShadowPipeline_;

    // Set 0: binding 0 GlobalUBO, binding 1 comparison shadow sampler.
    VkDescriptorSetLayout globalSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      descriptorPool_  = VK_NULL_HANDLE;
    // One layout for every pipeline: set 0 globals, set 1 bone palette
    // (skinned shaders only), set 2 material textures (bindings 0-3: albedo,
    // normal, specular, emissive) — identical layouts keep all sets bound
    // across pipeline switches.
    VkPipelineLayout      pipelineLayout_  = VK_NULL_HANDLE;

    std::vector<VkBuffer>        uboBuffers_;
    std::vector<VkDeviceMemory>  uboMemory_;
    std::vector<void*>           uboMapped_;
    std::vector<VkDescriptorSet> globalSets_;
    std::vector<VkCommandBuffer> commandBuffers_;

    // Skinned rendering: set 1 is one dynamic-offset UBO holding a bone
    // palette (mat4[MAX_JOINTS]) per skinned draw, sub-allocated from a
    // per-frame buffer of kMaxSkinnedDraws aligned blocks.
    static constexpr uint32_t kMaxSkinnedDraws = 256;
    static constexpr uint32_t kMaxTextures = 128;     // loaded/created Texture objects
    static constexpr uint32_t kMaxMaterialSets = 256; // distinct texture combinations
    VkDescriptorSetLayout boneSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout textureSetLayout_ = VK_NULL_HANDLE;
    VkDeviceSize boneBlockSize_ = 0;
    std::vector<VkBuffer>        boneBuffers_;
    std::vector<VkDeviceMemory>  boneMemory_;
    std::vector<void*>           boneMapped_;
    std::vector<VkDescriptorSet> boneSets_;

    std::unordered_map<std::string, std::unique_ptr<Pipeline>> pipelines_;
    std::unordered_map<std::string, std::unique_ptr<Pipeline>> skinnedPipelines_;
    std::unordered_map<int, std::shared_ptr<Mesh>> primitives_;
    std::unordered_map<std::string, std::shared_ptr<Mesh>> models_; // keyed by unresolved path
    std::unordered_map<std::string, std::shared_ptr<SkinnedModel>> skinnedModels_;
    std::unordered_map<std::string, std::shared_ptr<Texture>> textures_; // key: path + settings
    uint32_t textureCount_ = 0; // loaded + created, against kMaxTextures

    // Neutral 1x1 fallbacks for unset material slots: white (albedo,
    // specular, emissive) and the flat tangent-space normal (128,128,255).
    std::shared_ptr<Texture> whiteTexture_;
    std::shared_ptr<Texture> flatNormalTexture_;

    // Set 2 is allocated per distinct (albedo, normal, specular, emissive)
    // texture tuple, written once and reused; the shared_ptrs pin the
    // textures so a set never outlives what it references.
    struct MaterialKey {
        const Texture* maps[4];
        bool operator==(const MaterialKey&) const = default;
    };
    struct MaterialKeyHash {
        size_t operator()(const MaterialKey& k) const {
            size_t h = 0;
            for (const Texture* t : k.maps)
                h = h * 1099511628211ull + reinterpret_cast<size_t>(t);
            return h;
        }
    };
    struct MaterialSet {
        VkDescriptorSet set = VK_NULL_HANDLE; // freed with the pool
        std::shared_ptr<Texture> pins[4];
    };
    std::unordered_map<MaterialKey, MaterialSet, MaterialKeyHash> materialSets_;
    VkDescriptorSet materialSet(const Material& m);

    std::string assetRoot_;
    uint32_t cameraOverride_ = 0;

    std::unique_ptr<PostProcess> post_;
    bool postEnabled_    = false;
    bool postPassActive_ = false; // this frame's scene pass renders offscreen

    uint32_t frameIndex_ = 0;
    uint32_t imageIndex_ = 0;
    bool frameStarted_ = false;
    bool shadowActiveThisFrame_ = false;
    Scene* preparedScene_ = nullptr;

    // $VKE_SCREENSHOT=<file.ppm> dumps one rendered frame (HUD included) to
    // disk — rendering is verifiable in scripted/headless-ish runs. The
    // frame is grabbed after $VKE_SCREENSHOT_FRAME frames (default 90).
    std::string screenshotPath_;
    int screenshotAtFrame_ = 90;
    long frameCounter_ = 0;
    VkBuffer       shotBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory shotMemory_ = VK_NULL_HANDLE;
    bool shotRecorded_ = false;
};

} // namespace vke
