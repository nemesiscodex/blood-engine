#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
out=target/stone
mkdir -p "$out"
sh gpu/compile.sh gpu stone/stone.vert "$out/surface.vert" -DLIST
sh gpu/compile.sh gpu stone/stone.frag "$out/surface.frag"
sh gpu/instance.sh gpu surface stone/stone.vert "$out"

# Blood requires real directories under one workspace root. Keep the GPU
# dependency out of core builds and check both packages together here.
work=$(mktemp -d "$out/build.XXXXXX")
trap 'rm -rf "$work"' EXIT
cp -R ../engine gpu stone "$work"
printf '%s\n' 'Workspace { toolchain: "0.0.23", members: ["engine", "gpu", "stone"] }' >"$work/workspace.blood"
(
    cd "$work"
    blood check stone
    blood --json lint >lint.json
    jq -e '.count == 0' lint.json >/dev/null || { cat lint.json; exit 1; }
    blood test stone --release
    blood build stone.main --release -o ../stone
)
