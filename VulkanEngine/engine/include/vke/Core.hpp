#pragma once

#include "Paths.hpp"
#include <vulkan/vulkan.h>

#include <cstdint>
#include <stdexcept>
#include <string>

#define VK_CHECK(call)                                                          \
    do {                                                                        \
        VkResult vk_check_result_ = (call);                                     \
        if (vk_check_result_ != VK_SUCCESS) {                                   \
            throw std::runtime_error(std::string("Vulkan error ") +             \
                                     std::to_string(vk_check_result_) +         \
                                     " at " #call);                             \
        }                                                                       \
    } while (0)

namespace vke {

inline constexpr int MAX_FRAMES_IN_FLIGHT = 2;
inline constexpr int MAX_LIGHTS = 8;          // that reach one object
inline constexpr int MAX_SHADOW_LAYERS = 8;   // four for the sun, one for each spot light
// Anti-aliasing of everything on screen. Every device supports four samples.
inline constexpr VkSampleCountFlagBits SCENE_SAMPLES = VK_SAMPLE_COUNT_4_BIT;

} // namespace vke
