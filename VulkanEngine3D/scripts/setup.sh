#!/usr/bin/env bash
# Install VKE dependencies on Debian/Ubuntu-based distributions.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

sudo apt update
sudo apt install -y \
    build-essential cmake git pkg-config \
    libvulkan-dev vulkan-tools vulkan-validationlayers \
    glslang-tools spirv-tools \
    libglfw3-dev \
    libglm-dev

echo
echo "Verifying installation..."
vulkaninfo --summary | sed -n '1,20p' ||
    echo "WARNING: vulkaninfo failed; check the installed Vulkan driver."
glslangValidator --version | sed -n '1p'
echo
echo "Done. Build with:"
echo "  $ROOT/scripts/build.sh"
echo "Open the example editor project with:"
echo "  $ROOT/build/vke-editor $ROOT/projects/first_game"
