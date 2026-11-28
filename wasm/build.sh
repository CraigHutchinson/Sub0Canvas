#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
output="out/wasm"
mkdir -p "$output"
"${EMXX:-em++}" -std=c++23 -O3 -flto -Wall -Wextra -Werror \
    -Ilib/include -Iprotocol/include wasm/reader.cpp lib/src/read_native_block_table.cpp protocol/frame.cpp \
    --no-entry -sMODULARIZE -sEXPORT_ES6 -sENVIRONMENT=web,node -sFILESYSTEM=0 \
    -sALLOW_MEMORY_GROWTH -sMAXIMUM_MEMORY=134217728 \
    -sEXPORTED_FUNCTIONS=_prepareFrame,_openFrame,_readWindow,_releaseFrame \
    -sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAPU32 -o "$output/reader.mjs"
