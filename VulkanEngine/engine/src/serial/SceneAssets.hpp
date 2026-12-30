#pragma once

// The renderer constructor supplies these operations. The core serializer
// neither includes Vulkan headers nor links to the rendering library.
#include <nlohmann/json_fwd.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace vke {
class Entity;
class Renderer3D;

struct SceneAssetHooks {
    void (*waitIdle)(Renderer3D&);
    std::filesystem::path (*resolve)(Renderer3D&, const std::string&);
    void (*load)(Renderer3D&, Entity&, std::vector<std::string>& warnings);
    void (*capture)(const Entity&, nlohmann::json&);
};
} // namespace vke
