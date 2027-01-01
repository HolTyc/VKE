#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

namespace vke { class Application; }
namespace tools {

struct Shot {
    std::string entity; // what to frame, empty = everything
    std::string view;   // front, side or top, empty = the game's camera
    // Where to cut the level open, on the axis of the view. Null chooses a
    // place, false leaves it closed.
    nlohmann::json cut;
    bool ids = false;   // a flat color for each entity
    nlohmann::json camera; // optional world-space from, to and vertical fov
};

// One capture at the current simulation tick. The optional temporary camera
// never becomes the game camera and is excluded from the returned state.
// Returns how to measure in the picture, and the list of colors.
nlohmann::json picture(vke::Application& game, const std::filesystem::path& output, const Shot& shot = {});
void overlay(vke::Application& game);
} // namespace tools
