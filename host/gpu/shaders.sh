#!/bin/sh
set -eu
if [ "$#" -ne 2 ]; then
    echo "Usage: sh shaders.sh GPU_SOURCE_DIR EXECUTABLE_DIR" >&2
    exit 2
fi
src=$1
out=$2
mkdir -p "$out"
case "$(uname -s)" in
    Darwin) install -m 644 "$src/solid.metal" "$out/solid.metal" ;;
    Linux)
        glslc "$src/solid.vert" -o "$out/solid.vert.spv"
        glslc "$src/solid.frag" -o "$out/solid.frag.spv"
        ;;
    *) echo "Expected macOS or Linux" >&2; exit 1 ;;
esac
