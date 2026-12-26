#!/bin/sh
set -eu
cd "$(dirname "$0")"
sh gpu/shaders.sh gpu target
blood build viewer.main --release -o target/viewer
