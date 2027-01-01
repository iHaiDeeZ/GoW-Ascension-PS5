#!/usr/bin/env bash
# The loops of ../pt1_particles.h against the lifted code, in the module as shipped with its hooks (under a minute).
#   run_pt1.sh [trials a seed] [seeds]
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; OUT="${TMPDIR:-/tmp}/gowa-edge-test"; mkdir -p "$OUT"; N="${1:-10000}"; SEEDS="${2:-1 2 3 4}"
SRC="${SPU_SRC:-$HERE/../../../../src/spu}/spu_0000_at_00671880"
# the module with a stop at the loops' exits, so that they can jump directly as in the game
sed -E 's/^(void spu_0000_at_00671880_spu_func_0000(9CE8|6E30|9788|68D8|5B40|5AD8|566C|64B8|6A48|66D0|4BB0|4C40|4C98)\(spu_context\* ctx\) \{)/\1 if (t_exit(ctx)) return;/' "$SRC/spu_recomp.c" > "$OUT/pt1_module.c"
[ "$(grep -c 't_exit(ctx)' "$OUT/pt1_module.c")" = 13 ] || { echo "the exits are not where they were" >&2; exit 2; }
EXTRA="${EXTRA:-} -DEDGE_NATIVE_CHECK=1 -I$SRC" RJ_MODSRC="$OUT/pt1_module.c" bash "$HERE/rj_cc.sh" spu_0000_at_00671880 test_pt1.c "$OUT/pt1"
p=()
for s in $SEEDS; do "$OUT/pt1" all "$N" "$s" > "$OUT/pt1.$s.txt" & p+=($!); done
rc=0; for i in "${p[@]}"; do wait "$i" || rc=1; done
for s in $SEEDS; do cat "$OUT/pt1.$s.txt"; done
echo "the times, on ordinary numbers"; "$OUT/pt1" all 3000 77 plain || rc=1
exit $rc
