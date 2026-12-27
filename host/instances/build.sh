#!/bin/sh
# Build the instance example and its shaders in host/target/scene.
set -eu
cd "$(dirname "$0")/.."
out=target/scene
mkdir -p "$out"
compile() {
    glslc -DLIST "instances/$1" -o "$out/$2.spv"
    if [ "$(uname -s)" = Darwin ]; then
        spirv-cross "$out/$2.spv" --msl --msl-decoration-binding --output "$out/$2.metal"
    fi
}
compile scene.vert surface.vert
compile scene.frag surface.frag
compile shadow.vert shadow.vert
compile shadow.frag shadow.frag
sh gpu/instance.sh gpu surface instances/scene.vert "$out"
sh gpu/instance.sh gpu shadow instances/shadow.vert "$out"
blood build instances.main --release -o "$out/instances"
