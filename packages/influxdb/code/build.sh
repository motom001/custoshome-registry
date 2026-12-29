#!/usr/bin/env bash
# Builds the module from source with the WASI SDK (the registry's CI sets WASI_SDK). Run in the package folder.
set -euo pipefail
"$WASI_SDK/bin/clang" --target=wasm32-wasip1 -O2 -mexec-model=reactor -std=gnu11 -Wall -Wextra -Werror \
  -Wl,--import-memory -Wl,--allow-undefined -Wl,--strip-all \
  -o code/influxdb.wasm code/main.c code/change.c code/json.c
