#!/bin/sh
# Builds Liodas to WebAssembly (Emscripten) for the browser playground.
#
# Usage: ./build_wasm.sh
# Requires emsdk on PATH (see https://emscripten.org/docs/getting_started).
set -e
cd "$(dirname "$0")"

EMCC=${EMCC:-emcc}
OUT=web
mkdir -p "$OUT"

"$EMCC" -O2 -DNDEBUG -std=c99 \
  -I src/include -I src/vm -I src/optional \
  src/vm/*.c src/optional/*.c wasm/liodas_wasm.c \
  -o "$OUT/liodas.js" \
  -s WASM=1 \
  -s MODULARIZE=1 \
  -s EXPORT_NAME=createLiodas \
  -s EXPORTED_FUNCTIONS=_liodasWasmInit,_liodasWasmRun,_liodasWasmFree,_malloc,_free \
  -s EXPORTED_RUNTIME_METHODS=ccall,cwrap \
  -s ALLOW_MEMORY_GROWTH=1 \
  -s SINGLE_FILE=1 \
  -s ENVIRONMENT=web,worker

echo "Done. Open $OUT/index.html in a browser (needs a static file server)."
