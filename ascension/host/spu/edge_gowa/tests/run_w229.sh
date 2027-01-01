#!/usr/bin/env bash
# The loops of ../w229_scan.h and ../ls_fill.h against the lifted code, in the modules as shipped with their hooks (some seconds).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"; N="${1:-40000}"
b() { RJ_MODSRC="${SPU_SRC:-$HERE/../../../../src/spu}/$1/spu_recomp.c" bash "$HERE/rj_cc.sh" "$1" test_w229.c "$OUT/$2"; }
b jobmod_e9f3f00d551e_e12D8 w229 & b jobmod_31107645db58_e16A80 wsa & b jobmod_3a88c1cb87a9_e11A08 wsm & b jobmod_94e481bc4862_e0A00 ws3 & for j in $(jobs -p); do wait "$j"; done   # one that does not compile ends the test
"$OUT/w229" 45E0 45E0 469C T229/45E0 "$N" 1; "$OUT/w229" 45E0 45E0 469C T229/45E0 "$N" 2; "$OUT/w229" fill 53CC 5324 T229/53CC "$N" 3
"$OUT/wsa" fill 1AB74 1AACC SA/1AB74 "$N" 4; "$OUT/wsa" store 1D300 1D290 SA/1D300 "$N" 5
"$OUT/wsm" fill 15AFC 15A54 SM/15AFC "$N" 6; "$OUT/ws3" fill 4AF4 4A4C S3/4AF4 "$N" 7
