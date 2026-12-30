#include "vke/Paths.hpp"

namespace vke {

namespace {
std::string& assetDir() {
    static std::string dir = buildPaths().assets;
    return dir;
}
} // namespace

std::string assetPath(const std::string& relative) {
    return assetDir().empty() ? relative : assetDir() + "/" + relative;
}

void setAssetDir(const std::string& dir) { assetDir() = dir; }

} // namespace vke
