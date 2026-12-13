#!/bin/bash
# Runs build_wasm.sh with emsdk environment inside WSL.
export HOME=/mnt/c/Users/drika
source /mnt/c/Users/drika/emsdk/emsdk_env.sh >/dev/null 2>&1
export PATH="/mnt/c/Users/drika/emsdk/upstream/emscripten:/mnt/c/Users/drika/emsdk/node/24.19.0_64bit/bin:$PATH"
cd "$(dirname "$0")"
exec "$@"
