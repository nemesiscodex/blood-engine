#!/bin/sh
# Build the effects example and its shaders in host/target/fx.
set -eu
cd "$(dirname "$0")/.."
out=target/fx
compile() {
    source=$1
    name=$2
    shift 2
    sh gpu/compile.sh gpu "effects/$source" "$out/$name" "$@"
}
compile scene.vert surface.vert
compile scene.frag surface.frag -DFOG=1
compile flame.frag surface_1.frag
compile scene.frag surface_2.frag -DFOG=0
compile scene.frag surface_3.frag -DFOG=2
compile table.frag surface_4.frag -DCONSTANT
compile table.frag surface_5.frag
compile post.vert post.vert
compile post.frag post.frag
for name in fog_fill fog_sum bloom_down bloom_up; do compile $name.comp $name.comp; done
sh gpu/shaders.sh gpu "$out" half
blood build effects.main --release -o "$out/effects"
