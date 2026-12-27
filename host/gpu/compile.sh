#!/bin/sh
# Compile one vertex, fragment or compute shader for this platform. It may include bindings.glsl.
set -eu
if [ "$#" -lt 3 ]; then
    echo "Usage: sh compile.sh GPU_SOURCE_DIR SHADER OUTPUT [GLSLC_ARGUMENT...]" >&2
    echo "OUTPUT is the path without .spv or .metal, such as target/surface.frag" >&2
    exit 2
fi
src=$1
source=$2
out=$3
shift 3
mkdir -p "$(dirname "$out")"
msl=
if [ "$(uname -s)" = Darwin ]; then
    set -- "$@" -DMSL
    # An invariant position needs a newer Metal language than spirv-cross assumes.
    if grep -q '^ *invariant gl_Position' "$source"; then msl="--msl-version 20100"; fi
fi
glslc -I "$src" "$@" "$source" -o "$out.spv"
if [ "$(uname -s)" = Darwin ]; then
    spirv-cross "$out.spv" --msl $msl --msl-decoration-binding --output "$out.metal"
fi
