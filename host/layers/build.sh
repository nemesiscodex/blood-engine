#!/bin/sh
# Build the layer example, its shaders and its texture files in host/target/layers.
set -eu
cd "$(dirname "$0")/.."
out=target/layers
mkdir -p "$out/materials"
compile() {
    glslc "layers/$1" -o "$out/$2.spv"
    if [ "$(uname -s)" = Darwin ]; then
        spirv-cross "$out/$2.spv" --msl --msl-decoration-binding --output "$out/$2.metal"
    fi
}
compile scene.vert surface.vert
compile scene.frag surface.frag
blood build compress.main --release -o target/compress
blood build layers.main --release -o "$out/layers"
"$out/layers" --make "$out/materials"
# Color as BC7 and normals as BC5. The packed heights stay as raw RGBA8.
for file in "$out"/materials/color-*.rgba; do
    target/compress --size 256x256 "$file" "${file%.rgba}.dds"
done >"$out/compress.json"
for file in "$out"/materials/normal-*.rgba; do
    target/compress --size 256x256 --format bc5 "$file" "${file%.rgba}.dds"
done >>"$out/compress.json"
