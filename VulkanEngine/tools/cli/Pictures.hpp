#pragma once

#include <filesystem>
#include <string>

namespace vke { class Application; }
namespace tools {

// One capture at the current simulation tick. The optional temporary camera
// never becomes the game camera and is excluded from the returned state.
void picture(vke::Application& game, const std::filesystem::path& output,
             const std::string& entity = {}, const std::string& view = {});
void overlay(vke::Application& game);
} // namespace tools
