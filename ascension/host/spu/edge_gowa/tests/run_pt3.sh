#!/usr/bin/env bash
# The particle loops of ../pt3_particles.h against the lifted code, in the module as shipped with its hooks (test_pt3.c; a minute).
#   run_pt3.sh [trials a seed] [functions...]     SPU_SRC: another src/spu folder; SEEDS: the seeds
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"; N="${1:-8000}"; shift || true
M=spu_0002_at_00689000; SRC="${SPU_SRC:-$HERE/../../../../src/spu}/$M/spu_recomp.c"
# the loops' exits stop there (this copy only)
python3 - "$SRC" "$OUT/pt3_recomp.c" "$M" <<'P'
import sys
src, dst, mod = sys.argv[1:]
t = open(src, encoding="utf-8").read()
for a in "4018 40E0 4310 4348 5080 5198 6050 6290 6318 6324 7858 86B8 8B98".split():
    head = f"\nvoid {mod}_spu_func_0000{a}(spu_context* ctx) {{\n"
    assert t.count(head) == 1, a
    t = t.replace(head, head + f"    PT3_STOP(0x{a}u)\n")
open(dst, "w", encoding="utf-8").write(t)
P
EXTRA="${EXTRA:-} -I$(dirname "$SRC")" RJ_MODSRC="$OUT/pt3_recomp.c" bash "$HERE/rj_cc.sh" "$M" test_pt3.c "$OUT/pt3"
[ $# -gt 0 ] || set -- 6118 6330 61E8 7708 41F0 48D8 89E0 50D8 5030 40C0 4328 45D8 4000 5E9C 8520
bad=0; for f in "$@"; do for s in ${SEEDS:-1 2 3}; do "$OUT/pt3" "$f" "$N" "$s" || bad=1; done; done; exit $bad
