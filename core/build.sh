#!/bin/sh
# Build the EFOS core for the browser (WebAssembly) and its plain-JavaScript copy.
# Needs clang with the wasm32 target, wasm-ld (lld) and, for the JavaScript copy, binaryen's wasm2js.
set -e
cd "$(dirname "$0")"
clang --target=wasm32 -O3 -nostdlib -ffreestanding -fno-builtin-memset \
  -Wl,--no-entry -Wl,--export-all -Wl,--strip-all \
  -o efs_core.wasm efs_core.c efs_wasm_libc.c thump/*.c
echo "efs_core.wasm: $(wc -c < efs_core.wasm) bytes"
# plain-JavaScript copy for browsers that block WebAssembly
if command -v wasm2js >/dev/null 2>&1; then
  T="${TMPDIR:-/tmp}/efs_core.mjs"
  wasm2js efs_core.wasm -O2 -o "$T"
  python3 -c "import sys;s=open(sys.argv[1]).read();i=s.index('var retasmFunc');open('efs_core_js.js','w').write('function EFS_CORE_JS(){\n'+s[:i]+'return asmFunc({});}\n')" "$T"
  echo "efs_core_js.js written"
fi
