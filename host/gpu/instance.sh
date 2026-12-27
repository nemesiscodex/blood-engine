#!/bin/sh
# Compile one vertex shader that includes instance.glsl for rigid and for skinned meshes.
set -eu
if [ "$#" -lt 4 ] || { [ "$2" != surface ] && [ "$2" != shadow ]; }; then
    echo "Usage: sh instance.sh GPU_SOURCE_DIR surface|shadow VERTEX_SHADER EXECUTABLE_DIR [GLSLC_ARGUMENT...]" >&2
    exit 2
fi
src=$1
prefix=
if [ "$2" = shadow ]; then prefix=shadow_; fi
source=$3
out=$4
shift 4
mkdir -p "$out"
msl=
if [ "$(uname -s)" = Darwin ]; then
    set -- "$@" -DMSL
    # An invariant position needs a newer Metal language than spirv-cross assumes.
    if grep -q '^ *invariant gl_Position' "$source"; then msl="--msl-version 20100"; fi
fi
for name in instanced skinned; do
    spv=$out/$prefix$name.vert.spv
    if [ "$name" = skinned ]; then set -- "$@" -DSKINNED; fi
    glslc -I "$src" "$@" "$source" -o "$spv"
    if [ "$(uname -s)" = Darwin ]; then
        spirv-cross "$spv" --msl $msl --msl-decoration-binding --output "$out/$prefix$name.vert.metal"
    fi
done
