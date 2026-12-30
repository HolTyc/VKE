#pragma once

// The editor and CLI share the native game worker protocol. The parent never
// needs a Vulkan device or a dlopen of the library it is inspecting.
#include <filesystem>
#include <nlohmann/json_fwd.hpp>

namespace vke {
nlohmann::json runGame(const std::filesystem::path& project, nlohmann::json request,
                       double timeoutSeconds = 15);
// Runs one test with a process for each of request["players"], all in step.
// "delay" (milliseconds, one way) and "loss" (percent) apply to every packet.
// A failure of one player ends the test for all.
nlohmann::json runPlayers(const std::filesystem::path& project, nlohmann::json request,
                          double timeoutSeconds = 15);
namespace detail {
// In the worker only. Sets up a shared crash record and returns the request.
nlohmann::json openRun(const std::filesystem::path& scratch);
void registerLibrary(const std::filesystem::path& library, const void* symbol);
void workerTime(double seconds);
} // namespace detail
} // namespace vke
