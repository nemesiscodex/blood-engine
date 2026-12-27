#!/bin/sh
set -eu
case "$#:${3:-}" in
    2:) stages= ;;
    3:overlay) stages="overlay.vert overlay.frag" ;;
    3:half) stages="half.vert distance_depth.frag half_depth.frag half_over.frag" ;;
    3:depth) stages="depth.frag cover.vert" ;;
    3:upscale) stages="cover.vert easu.frag rcas.frag" ;;
    *)
        echo "Usage: sh shaders.sh GPU_SOURCE_DIR EXECUTABLE_DIR [overlay|half|depth|upscale]" >&2
        exit 2
        ;;
esac
src=$1
out=$2
mkdir -p "$out"
if [ "$#" -eq 3 ]; then
    for stage in $stages; do
        glslc "$src/$stage" -o "$out/$stage.spv"
        if [ "$(uname -s)" = Darwin ]; then
            spirv-cross "$out/$stage.spv" --msl --msl-decoration-binding --output "$out/$stage.metal"
        fi
    done
    exit 0
fi
case "$(uname -s)" in
    Darwin) install -m 644 "$src/solid.metal" "$out/solid.metal" ;;
    Linux)
        glslc "$src/solid.vert" -o "$out/solid.vert.spv"
        glslc "$src/solid.frag" -o "$out/solid.frag.spv"
        ;;
    *) echo "Expected macOS or Linux" >&2; exit 1 ;;
esac
