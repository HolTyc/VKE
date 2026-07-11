// Headless golden test for vke::SkinnedModel: compiles the real
// SkinnedModel.cpp against stubbed Vulkan entry points (no GPU, no window)
// and checks the skeleton/palette math on a real character glb.
//
// Not wired into CMake (it must NOT link the real VulkanContext) — build by
// hand from the repo root, pointing the -I flags at any Vulkan-headers /
// glm / cgltf+stb+tinyobj checkouts (build/_deps works after a configure):
//
//   g++ -std=c++20 -O1 -o /tmp/skintest engine/tests/skintest.cpp \
//       engine/src/scene/SkinnedModel.cpp engine/src/scene/Mesh.cpp \
//       -Iengine/include -Iengine/src/scene \
//       -I<vulkan-headers>/include -I<glm> -I<dir with cgltf.h/stb_image.h/tiny_obj_loader.h> \
//       -DGLM_FORCE_RADIANS -DGLM_FORCE_DEPTH_ZERO_TO_ONE
//   /tmp/skintest projects/shooter/assets/models/kaykit/Knight.glb   # or any of the 9
//
// The strongest check: for a well-formed export, every joint's bind-pose
// global transform times its inverseBindMatrix must be ~identity — this
// exercises IBM reading, parent wiring, rootPre, TRS composition and
// evaluation order in one go.

#include <vke/SkinnedModel.hpp>
#include <vke/vulkan/Context.hpp>

// Mesh.cpp normally gets the tinyobj implementation from the CMake target.
#define TINYOBJLOADER_IMPLEMENTATION
#include <tiny_obj_loader.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

using namespace vke;

// ---- Vulkan + VulkanContext stubs (only what uploadDeviceLocal touches) ---
extern "C" {
VKAPI_ATTR VkResult VKAPI_CALL vkMapMemory(VkDevice, VkDeviceMemory, VkDeviceSize,
                                           VkDeviceSize size, VkMemoryMapFlags,
                                           void** ppData) {
    *ppData = std::malloc(size == VK_WHOLE_SIZE ? 1 : (size_t)size);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkUnmapMemory(VkDevice, VkDeviceMemory) {}
VKAPI_ATTR void VKAPI_CALL vkDestroyBuffer(VkDevice, VkBuffer, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL vkFreeMemory(VkDevice, VkDeviceMemory, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL vkCmdBindVertexBuffers(VkCommandBuffer, uint32_t, uint32_t,
                                                  const VkBuffer*, const VkDeviceSize*) {}
VKAPI_ATTR void VKAPI_CALL vkCmdBindIndexBuffer(VkCommandBuffer, VkBuffer, VkDeviceSize,
                                                VkIndexType) {}
VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndexed(VkCommandBuffer, uint32_t, uint32_t, uint32_t,
                                            int32_t, uint32_t) {}
}

namespace vke {
void VulkanContext::createBuffer(VkDeviceSize, VkBufferUsageFlags, VkMemoryPropertyFlags,
                                 VkBuffer& buffer, VkDeviceMemory& memory) const {
    buffer = reinterpret_cast<VkBuffer>(0x1);
    memory = reinterpret_cast<VkDeviceMemory>(0x1);
}
void VulkanContext::copyBuffer(VkBuffer, VkBuffer, VkDeviceSize) const {}
} // namespace vke

static int failures = 0;
#define CHECK(cond, ...)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            std::printf("FAIL %s:%d  ", __FILE__, __LINE__);                  \
            std::printf(__VA_ARGS__);                                         \
            std::printf("\n");                                                \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

static bool nearIdentity(const glm::mat4& m, float eps) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            const float want = c == r ? 1.0f : 0.0f;
            if (std::fabs(m[c][r] - want) > eps) return false;
        }
    return true;
}

int main(int argc, char** argv) {
    alignas(VulkanContext) static char ctxBuf[sizeof(VulkanContext)] = {};
    VulkanContext& ctx = *reinterpret_cast<VulkanContext*>(ctxBuf);

    const char* path = argc > 1
        ? argv[1]
        : "/home/vakhaib/Desktop/VKE/VulkanEngine3D/projects/shooter/assets/models/kaykit/Knight.glb";

    auto filter = [](const std::string& name) {
        static const char* drop[] = {"Sword", "Shield", "Axe", "Crossbow", "Dagger",
                                     "Staff", "Wand", "Arrow", "Quiver", "Bow",
                                     "Blade", "Mug", "Smokebomb", "Spellbook"};
        for (const char* d : drop)
            if (name.find(d) != std::string::npos) return false;
        return true;
    };

    SkinnedModel model(ctx, path, filter);

    std::printf("joints: %d, clips: %zu, bounds y: [%.3f, %.3f]\n", model.jointCount(),
                model.clips().size(), model.boundsMin().y, model.boundsMax().y);

    CHECK(model.jointCount() == 41, "expected 41 joints, got %d", model.jointCount());
    CHECK(model.clips().size() >= 60, "expected 60+ clips, got %zu", model.clips().size());
    for (const char* name : {"Idle", "Running_A", "Running_Strafe_Left",
                             "Running_Strafe_Right", "Walking_Backwards", "Jump_Idle",
                             "Cheer", "Death_A"})
        CHECK(model.clipIndex(name) >= 0, "clip %s missing", name);
    CHECK(model.jointIndex("handslot.r") >= 0, "handslot.r joint missing");

    // Character stands on the ground, head ~2.3 units up, weapons filtered
    // out (they'd widen X far beyond the body).
    CHECK(model.boundsMin().y > -0.15f && model.boundsMax().y > 1.8f &&
              model.boundsMax().y < 3.0f,
          "odd height range [%.3f, %.3f]", model.boundsMin().y, model.boundsMax().y);

    // ---- bind pose: global(j) * inverseBind(j) == identity ---------------
    glm::mat4 palette[MAX_JOINTS];
    model.computePalette(-1, 0.0f, palette);
    for (int j = 0; j < model.jointCount(); ++j)
        CHECK(nearIdentity(palette[j], 1e-3f), "bind palette[%d] not identity", j);
    for (int j = model.jointCount(); j < MAX_JOINTS; ++j)
        CHECK(nearIdentity(palette[j], 0.0f), "padding palette[%d] not identity", j);

    // ---- posed sanity ------------------------------------------------------
    const int idle = model.clipIndex("Idle");
    const int run = model.clipIndex("Running_A");
    const int head = model.jointIndex("head");
    const int hips = model.jointIndex("hips");

    const glm::vec3 headPos = glm::vec3(model.jointGlobal(idle, 0.2f, head)[3]);
    const glm::vec3 hipsPos = glm::vec3(model.jointGlobal(idle, 0.2f, hips)[3]);
    std::printf("idle t=0.2: head y=%.3f, hips y=%.3f\n", headPos.y, hipsPos.y);
    CHECK(headPos.y > hipsPos.y + 0.3f, "head (%.2f) should sit above hips (%.2f)",
          headPos.y, hipsPos.y);
    CHECK(headPos.y > 1.2f && headPos.y < 2.6f, "head height odd: %.3f", headPos.y);

    // A run cycle actually moves: the pose at t=0 differs from t=0.4.
    glm::mat4 pal0[MAX_JOINTS], pal1[MAX_JOINTS];
    model.computePalette(run, 0.0f, pal0);
    model.computePalette(run, 0.4f, pal1);
    float diff = 0.0f;
    for (int j = 0; j < model.jointCount(); ++j)
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) diff += std::fabs(pal1[j][c][r] - pal0[j][c][r]);
    std::printf("run pose delta(t=0 vs t=0.4): %.3f\n", diff);
    CHECK(diff > 1.0f, "run clip looks static (delta %.4f)", diff);

    // Palette stays finite over a whole loop (no NaNs from slerp etc.).
    for (float t = 0.0f; t < model.clipDuration(run) + 0.1f; t += 0.05f) {
        model.computePalette(run, t, pal0);
        for (int j = 0; j < model.jointCount(); ++j)
            for (int c = 0; c < 4; ++c)
                for (int r = 0; r < 4; ++r)
                    if (!std::isfinite(pal0[j][c][r])) {
                        CHECK(false, "non-finite palette at t=%.2f joint %d", t, j);
                        t = 1e9f;
                    }
    }

    std::printf(failures ? "\n%d FAILURES\n" : "\nALL OK\n", failures);
    return failures ? 1 : 0;
}
