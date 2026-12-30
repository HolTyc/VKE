#include "vke/Paths.hpp"

// A library of its own, so that an executable can define buildPaths() itself.
// The player does: games must not contain the folders of whoever built them.
namespace vke {

const BuildPaths& buildPaths() {
    static const BuildPaths paths{VKE_ASSET_DIR, VKE_ENGINE_INCLUDE_DIR, VKE_GLM_INCLUDE_DIR};
    return paths;
}

} // namespace vke
