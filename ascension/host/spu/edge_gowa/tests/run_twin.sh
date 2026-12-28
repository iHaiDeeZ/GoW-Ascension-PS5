#!/usr/bin/env bash
# ../edge_twin.h alone (EDGE_TWIN: a character's second copy): test_twin.c, some seconds.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; K="$HERE/../../../../../ps3kit"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"
"${CC:-clang}" -std=gnu17 -O2 -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover -mavx2 -I"$K/runtime/spu" -I"$K/include" -I"$K/runtime/ppu" \
    -I"$K/runtime/memory" -I"$K/runtime/platform" "$HERE/test_twin.c" -o "$OUT/twin"
"$OUT/twin"
