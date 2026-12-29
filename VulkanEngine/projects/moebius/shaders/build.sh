#!/bin/sh
# The editor does not compile project shaders. Run this after changing one, then
# reopen the project.
cd "$(dirname "$0")" && for f in *.vert *.frag; do glslangValidator -V "$f" -o "$f.spv" > /dev/null || glslangValidator -V "$f"; done
