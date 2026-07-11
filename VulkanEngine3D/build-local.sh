#!/usr/bin/env bash
# Build on THIS machine (solek) without sudo: system packages for cmake,
# glslang, Vulkan/GLFW/GLM dev files are absent, so everything comes from the
# user-local toolchain a Claude session bootstrapped on 2026-07-10 under
# ~/Desktop/claudeTemp/deps/toolchain (cmake tarball, extracted Debian dev
# .debs incl. glslang + the Khronos validation layer, locally-built GLFW 3.4
# and GLM 1.0.1 in ./prefix). With setup.sh run once (needs sudo), plain
# `cmake -S . -B build && cmake --build build` works instead and this file
# can be deleted.
set -e
cd "$(dirname "$0")"

T=$HOME/Desktop/claudeTemp/deps/toolchain
D=$HOME/Desktop/claudeTemp/deps
export PATH=$T/cmake/bin:$T/xroot/usr/bin:$PATH

if [ ! -f build/CMakeCache.txt ]; then
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_PREFIX_PATH="$T/prefix;$T/xroot/usr" \
        -DVulkan_INCLUDE_DIR=$D/Vulkan-Headers-1.3.290/include \
        -DVulkan_LIBRARY=/usr/lib/x86_64-linux-gnu/libvulkan.so.1 \
        -DCMAKE_CXX_FLAGS="-I$D/glm-1.0.1 -DGLFW_INCLUDE_NONE"
fi
cmake --build build -j"$(nproc)"

echo
echo "Run with validation layers (no system package):"
echo "  VK_LAYER_PATH=$T/xroot/usr/share/vulkan/explicit_layer.d \\"
echo "  LD_LIBRARY_PATH=$T/xroot/usr/lib/x86_64-linux-gnu \\"
echo "  VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation ./build/<app>"
echo "NOTE: no NVIDIA Vulkan driver installed -> lavapipe (software, slow)."
