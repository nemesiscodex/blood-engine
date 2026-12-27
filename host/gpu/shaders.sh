#!/bin/sh
set -eu
if [ "$#" -ne 2 ] && { [ "$#" -ne 3 ] || { [ "$3" != overlay ] && [ "$3" != half ]; }; }; then
    echo "Usage: sh shaders.sh GPU_SOURCE_DIR EXECUTABLE_DIR [overlay | half]" >&2
    exit 2
fi
src=$1
out=$2
mkdir -p "$out"
if [ "$#" -eq 3 ]; then
    if [ "$3" = half ]; then set -- half.vert distance_depth.frag half_depth.frag half_over.frag; else set -- overlay.vert overlay.frag; fi
    for stage in "$@"; do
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
