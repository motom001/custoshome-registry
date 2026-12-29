#!/usr/bin/env bash
# Builds the module from source with the WASI SDK and the code kit of @basis-app/packages (BASIS_KIT). Run in the package folder.
set -euo pipefail
"$WASI_SDK/bin/clang" --target=wasm32-wasip1 -O2 -mexec-model=reactor -std=gnu11 -Wall -Wextra -Werror \
  -Wl,--import-memory -Wl,--strip-all -Wl,-z,stack-size=1048576 -I "$BASIS_KIT" \
  -o code/actual_budget.wasm code/*.c "$BASIS_KIT"/*.c
