#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p target
case "$(uname -s)" in
    Darwin) cp viewer/solid.metal target/ ;;
    Linux)
        glslc viewer/solid.vert -o target/solid.vert.spv
        glslc viewer/solid.frag -o target/solid.frag.spv
        ;;
    *) echo "Expected macOS or Linux" >&2; exit 1 ;;
esac
blood build viewer.main --release -o target/viewer
