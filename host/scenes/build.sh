#!/bin/sh
# Build the scene switching example and its shaders in host/target/scenes.
set -eu
cd "$(dirname "$0")/.."
out=target/scenes
mkdir -p "$out"
compile() {
    glslc "scenes/$1" -o "$out/$2.spv"
    if [ "$(uname -s)" = Darwin ]; then
        spirv-cross "$out/$2.spv" --msl --msl-decoration-binding --output "$out/$2.metal"
    fi
}
compile scene.vert surface.vert
compile scene.frag surface.frag
blood build scenes.main --release -o "$out/scenes"
