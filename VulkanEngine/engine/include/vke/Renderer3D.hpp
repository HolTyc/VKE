#pragma once

#include "Core.hpp"
#include "Mesh.hpp"
#include "Scene.hpp"
#include "SkinnedModel.hpp"
#include "Texture.hpp"
#include "vulkan/Context.hpp"
#include "vulkan/Pipeline.hpp"
#include "vulkan/PostProcess.hpp"
#include "vulkan/Swapchain.hpp"

#include <glm/glm.hpp>

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class SpriteBatch;
class SpritePipeline;

namespace vke {

class PortalViews;
class ShadowMaps;
class SpriteLights;
class Window;

// GPU-side light, std140-compatible with the GLSL Light struct.
struct GpuLight {
    glm::vec4 position{0.0f};            // xyz = position, w = type (0 dir, 1 point, 2 spot)
    glm::vec4 color{1.0f};               // rgb = color, w = intensity
    glm::vec4 direction{0, -1, 0, 10};   // xyz = forward, w = range
    glm::vec4 cone{0.0f};                // x = cos(innerAngle), y = cos(outerAngle) (spot only),
                                         // z = first shadow map + 1 (0 = none), w = number of maps
};

struct GlobalUBO {
    glm::mat4 view{1.0f};
    glm::mat4 proj{1.0f};
    glm::vec4 camPos{0.0f};
    glm::vec4 ambient{0.05f, 0.05f, 0.07f, 1.0f};
    GpuLight  lights[MAX_LIGHTS];
    alignas(16) int lightCount = 0;
    alignas(16) glm::mat4 shadows[MAX_SHADOW_LAYERS]; // world to shadow map
};

struct PushData {
    glm::mat4 model{1.0f};
    glm::vec4 albedo{1.0f};
    glm::vec4 params{32.0f, 0.5f, 1.0f, 0.0f}; // x = shininess, y = specular, z = uv scale, w = alpha cutoff
};

enum class Primitive { Cube, Sphere, Plane };

// Forward renderer with shadow maps and 4x MSAA. Hides the swapchain, command
// buffers and pipelines; exposes beginFrame / renderScene / endFrame plus
// resource creation (meshes, custom shaders).
class Renderer3D {
public:
    explicit Renderer3D(Window& window);
    ~Renderer3D();

    Renderer3D(const Renderer3D&) = delete;
    Renderer3D& operator=(const Renderer3D&) = delete;

    // Returns VK_NULL_HANDLE when the frame must be skipped (swapchain rebuild).
    VkCommandBuffer beginFrame();
    // Optional subregion in framebuffer pixels. Resets on each beginFrame.
    void setSceneViewport(VkRect2D rect);
    VkRect2D sceneViewport() const { return sceneRect_; }
    void renderScene(Scene& scene);
    void endFrame();
    void waitIdle() const;
    // Writes the next frame, UI included, to a .ppm file.
    void screenshot(const std::string& path) {
        screenshotPath_ = path;
        screenshotAtFrame_ = static_cast<int>(frameCounter_) + 1;
    }

    // ---- resources -----------------------------------------------------
    std::shared_ptr<Mesh> primitive(Primitive p);
    // Loads a Wavefront .obj or binary glTF .glb model (chosen by extension).
    // Paths are relative to assets/ unless absolute. Loaded models are cached
    // by path, so repeated loads share one GPU mesh.
    std::shared_ptr<Mesh> loadModel(const std::string& modelPath);

    // Turns a Mesh::source ("primitive:cube", "model:<path>") back into its mesh.
    std::shared_ptr<Mesh> loadMesh(const std::string& source);

    // Loads a rigged .glb (skin + animation clips) for use with
    // SkinnedMeshRendererComponent. Path rules as loadModel; cached by path
    // (the filter only applies on first load). nodeFilter may return false
    // to drop mesh nodes by name (e.g. bundled weapon variants).
    std::shared_ptr<SkinnedModel> loadSkinnedModel(
        const std::string& modelPath,
        const std::function<bool(const std::string& nodeName)>& nodeFilter = {});

    // Loads an albedo texture (png/jpg/... via stb_image; sRGB + mips) for
    // Material::texture. Path rules as loadModel; cached by path.
    std::shared_ptr<Texture> loadTexture(const std::string& texturePath);
    // ImGui uses the original color bytes instead of linear sRGB samples.
    std::shared_ptr<Texture> loadUITexture(const std::string& texturePath);

    // Extra root for relative asset paths (a project directory). When set,
    // relative paths are tried against it first, then fall back to the
    // build-time asset dir. Empty string disables it.
    void setAssetRoot(const std::string& dir) { assetRoot_ = dir; }
    const std::string& assetRoot() const { return assetRoot_; }
    // Drop the cache entries for changed project files. Existing scenes keep
    // their resources alive until the replacement scene is ready.
    void invalidateAssets(const std::vector<std::string>& paths = {});
    void removeShader(const std::string& name);
    // Where a relative asset path leads: the asset root if the file exists
    // there, else the engine's own assets.
    std::string resolvePath(const std::string& path) const;

    // Renders the scene from this entity's camera instead of primaryCamera()
    // (0 = off). Lets an editor fly its own camera without touching which
    // scene camera is "primary" — i.e. without dirtying serialized data.
    void setCameraOverride(uint32_t entityId) { cameraOverride_ = entityId; }
    uint32_t cameraOverride() const { return cameraOverride_; }

    // Registers a custom shader pair (compiled SPIR-V). Paths are relative to the
    // asset directory unless absolute. Materials reference the shader by name.
    // With "shaders/instanced.vert.spv" as the vertex shader, copies of a mesh
    // are drawn together; tints then arrive in the vertex color. Throws when a
    // file is missing or is not SPIR-V, and keeps what was registered before.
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

    // What the last frame took, over all views, shadow maps and 2D lights.
    struct Stats {
        uint32_t objects = 0; // drawn, one for each view they are in
        uint32_t draws = 0;   // sent to the GPU, copies of a mesh together
        uint64_t triangles = 0;
    };
    const Stats& stats() const { return stats_; }

    // Milliseconds. `waited` is the part of the last frame in which the CPU
    // only waited for the GPU or the screen. `gpu` belongs to the frame
    // MAX_FRAMES_IN_FLIGHT before it, and stays -1 where drivers cannot tell.
    struct Timing {
        float waited = 0, gpu = -1;
    };
    void measureTime(); // from the next frame on
    const Timing& timing() const { return timing_; }

    // Seconds, for effects such as the rims of portals. Moved on by Application.
    float time = 0;

    // How many portals deep a view through portals goes. Deeper ones look closed.
    int portalDepth = 5;

    // ---- post-processing -------------------------------------------------
    // Registers a fullscreen post-process shader pair (compiled SPIR-V, paths
    // resolved like registerShader) and enables it. While enabled the scene
    // renders into an offscreen texture which the shader composites onto the
    // swapchain; ImGui always draws on top, unfiltered.
    void setPostProcessShader(const std::string& vertSpvPath,
                              const std::string& fragSpvPath, bool data = false);
    VkRenderPass activeDataPass() const {
        return postPassActive_ && post_->hasData() ? post_->scenePass() : VK_NULL_HANDLE;
    }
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

    // ---- advanced access (custom passes, ImGui, ...) --------------------
    VulkanContext& context() { return *ctx_; }
    Swapchain&     swapchain() { return *swapchain_; }
    VkCommandBuffer currentCommandBuffer() const { return commandBuffers_[frameIndex_]; }
    VkPipelineLayout pipelineLayout() const { return pipelineLayout_; }

private:
    struct Shader; // Shader.hpp
    std::unique_ptr<Shader> makeShader(const std::string& vertSpvPath, const std::string& fragSpvPath,
                                       PipelineOptions options);
    const Pipeline& pipeline(Shader& shader, int pass, bool cull = false, bool reversed = false);
    TextureFactory modelTextures();

    // Drawing a 3D scene, in Scene3D.cpp.
    struct DrawList; // everything in the scene
    struct View;
    struct Visible;
    struct SeenPortal {
        const Entity* portal;
        int target; // texture with the view through it, -1 = closed
    };
    DrawList collect(Scene& scene, glm::vec3 eye);
    void drawShadows(DrawList& list, View& main, float nearClip, float farClip);
    std::vector<SeenPortal> drawPortalViews(Scene& scene, DrawList& list, const View& view, int depth);
    void drawView(VkCommandBuffer cmd, const DrawList& list, View& view, const std::vector<SeenPortal>& portals);
    void draw(VkCommandBuffer cmd, const DrawList& list, const View& view, const std::vector<Visible>& order, int pass);
    void drawPortals(VkCommandBuffer cmd, const DrawList& list, View& view, const std::vector<SeenPortal>& portals);
    uint32_t globalsFor(const DrawList& list, View& view, int item);
    Instance* allocateInstances(uint32_t count, VkBuffer& buffer, VkDeviceSize& offset);
    VkCommandBuffer earlyCommands(); // run before the frame's own
    void renderSprites(Scene& scene, Entity* camera);
    bool drawSpriteLights(Scene& scene, const glm::mat4& viewProjection, const glm::vec2& center, const glm::vec2& halfView);
    std::shared_ptr<Texture> cachedTexture(const std::string& path, bool srgb);
    void createDescriptorResources();
    void recreateSwapchain();
    void recordScreenshotCopy(VkCommandBuffer cmd);
    void writeScreenshot();

    Window& window_;
    std::unique_ptr<VulkanContext> ctx_;
    std::unique_ptr<Swapchain> swapchain_;

    VkDescriptorSetLayout globalSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      descriptorPool_  = VK_NULL_HANDLE;
    // One layout for every pipeline: set 0 globals, set 1 bone palette
    // (skinned shaders only), set 2 albedo texture, set 3 shadow maps, set 4
    // normal texture — identical layouts keep all sets bound across pipeline
    // switches.
    VkPipelineLayout      pipelineLayout_  = VK_NULL_HANDLE;

    std::vector<VkBuffer>        uboBuffers_;
    std::vector<VkDeviceMemory>  uboMemory_;
    std::vector<void*>           uboMapped_;
    std::vector<VkDescriptorSet> globalSets_;
    static constexpr uint32_t kMaxGlobals = 1024; // blocks per frame, one for each view and set of lights
    uint32_t globalBlockSize_ = 0;
    uint32_t globalsUsed_ = 0;
    std::vector<VkCommandBuffer> commandBuffers_; // the frames' own, then those that run before them
    bool earlyStarted_ = false;

    // Poses for instanced draws. A frame that needs more gets another chunk.
    struct InstanceChunk {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        Instance* mapped = nullptr;
    };
    static constexpr uint32_t kChunkInstances = 8192;
    std::vector<InstanceChunk> instances_[MAX_FRAMES_IN_FLIGHT];
    Stats stats_;
    glm::vec4 postCamera_{0};
    Timing timing_;
    VkQueryPool timestamps_ = VK_NULL_HANDLE; // per frame: start of its own commands, end, start of the early ones
    bool timed_[MAX_FRAMES_IN_FLIGHT] = {}, timedEarly_[MAX_FRAMES_IN_FLIGHT] = {};
    uint32_t instancesUsed_ = 0; // in this frame, over all chunks

    // Skinned rendering: set 1 is one dynamic-offset UBO holding a bone
    // palette (mat4[MAX_JOINTS]) per skinned draw, sub-allocated from a
    // per-frame buffer of kMaxSkinnedDraws aligned blocks.
    static constexpr uint32_t kMaxSkinnedDraws = 256;
    static constexpr uint32_t kMaxTextures = 1024;
    VkDescriptorSetLayout boneSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout textureSetLayout_ = VK_NULL_HANDLE;
    VkDeviceSize boneBlockSize_ = 0;
    std::vector<VkBuffer>        boneBuffers_;
    std::vector<VkDeviceMemory>  boneMemory_;
    std::vector<void*>           boneMapped_;
    std::vector<VkDescriptorSet> boneSets_;

    std::unordered_map<std::string, std::unique_ptr<Shader>> shaders_;
    std::unordered_map<std::string, std::unique_ptr<Shader>> skinnedShaders_;
    std::unique_ptr<Shader> particles_;
    Spirv cutout_; // fragment shader for the shadows of cut-out textures
    VkRenderPass colorOnlyPass_ = VK_NULL_HANDLE;
    VkRenderPass shadowPass_ = VK_NULL_HANDLE;
    std::unique_ptr<ShadowMaps> shadows_;
    std::unordered_map<int, std::shared_ptr<Mesh>> primitives_;
    std::unordered_map<std::string, std::shared_ptr<Mesh>> models_; // keyed by resolved path
    std::unordered_map<std::string, std::shared_ptr<SkinnedModel>> skinnedModels_;
    std::unordered_map<std::string, std::shared_ptr<Texture>> textures_;
    std::shared_ptr<Texture> whiteTexture_; // bound for materials without one

    std::string assetRoot_;
    uint32_t cameraOverride_ = 0;

    // Allocated on the first 2D frame. Uses the same device, render pass,
    // texture descriptors and frame fences as the mesh renderer.
    std::unique_ptr<SpriteBatch> spriteBatch_;
    std::unique_ptr<SpritePipeline> spritePipeline_, litSprites_;
    std::unique_ptr<SpriteLights> spriteLights_; // made for the first scene that has any
    std::unique_ptr<PostProcess> post_, nextPost_; // hot reload can arrive inside a frame
    std::unique_ptr<PortalViews> portals_; // made for the first scene that has any
    VkRect2D sceneRect_{};
    bool postEnabled_    = false;
    bool postPassActive_ = false; // this frame's scene pass renders offscreen

    uint32_t frameIndex_ = 0;
    uint32_t imageIndex_ = 0;
    bool frameStarted_ = false;
    float sceneAspect_ = 1.0f;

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
