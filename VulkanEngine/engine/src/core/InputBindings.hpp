#pragma once
#include <string>
#include <vector>
namespace vke {
struct Binding {
    enum class Device { Key, Mouse, PadButton, PadAxis } device;
    int code;
    float sign = 1;
};

const std::vector<std::pair<std::string, Binding>>& table();
} // namespace vke
