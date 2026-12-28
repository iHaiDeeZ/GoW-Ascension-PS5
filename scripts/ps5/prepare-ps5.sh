#!/usr/bin/env bash
# The game-specific sources of the PS5 build, all made from YOUR decrypted EBOOT.ELF (after scripts/setup.sh). Nothing made
# here may be shared: it is the game's own code in another form, and it is git-ignored.
#
#   bash scripts/ps5/prepare-ps5.sh [--jobs N]        (WSL or Linux; some 2-3 GB a job)
#
#   scripts/prepare.sh        the patch table, the PPU code as C++ (src/recomp), the SPU programs as C with their native hooks
#   scripts/relift-ppu-wb.sh  the PPU code in its write-back form (src/recomp-wb), then the passes over it, in this order:
#     deadflags    condition flags as plain locals            refpoll      the one read of the gcm reference word by its name
#     tailcall     hand-offs between fragments as jumps       vmx_native   vector registers in host registers
#   ipra_patch.py             src/recomp-ipra: registers nobody reads no longer go through memory (GOWA_PPU_IPRA=ON)
#   start_shortcut_patch.py   GOWA_START_SHORTCUT's call, in src/recomp-ipra
#   levelorder_patch.py       PS3_LEVEL_GUARD's calls, in src/recomp-ipra
#   make_regions.py, gen_ibloop.py, gen_nz.py   whole SPU functions made again as native code (host/spu/edge_gowa/*_gen.h, ibl_*.h)
set -euo pipefail
JOBS=4; [ "${1:-}" = --jobs ] && JOBS="$2"
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; ASC="$REPO/ascension"; T="$ASC/tools"; EG="$ASC/host/spu/edge_gowa"
ELF="$HOME/gowa-build/work/pristine/EBOOT.ELF"; L="$HOME/gowa-build/logs"; mkdir -p "$L"
[ -f "$ELF" ] || { echo "no $ELF: scripts/setup.sh first" >&2; exit 2; }
step() { local n="$1"; shift; local t=$SECONDS; if "$@" > "$L/ps5-$n.log" 2>&1; then echo "$n: done in $((SECONDS - t)) s"; else echo "$n FAILED (log: $L/ps5-$n.log)"; tail -15 "$L/ps5-$n.log"; exit 1; fi; }
step prepare bash "$REPO/scripts/prepare.sh" --jobs "$JOBS"
step policy-module python3 "$T/pollsoon_patch.py" "$ASC/src/spu/spu_wws_pm_at_0077CA80/spu_recomp.c"
WB="$ASC/src/recomp-wb"
step write-back bash "$REPO/scripts/relift-ppu-wb.sh" --jobs "$JOBS"
rm -rf "$WB.flags"; step deadflags python3 "$T/deadflags_patch.py" "$WB" "$WB.flags"
for f in "$WB.flags"/*; do mv -f "$f" "$WB/"; done; rm -rf "$WB.flags"
for p in refpoll tailcall vmx_native; do step $p python3 "$T/${p}_patch.py" "$WB"; done
step ipra python3 "$T/ipra_patch.py" --src "$WB" --out "$ASC/src/recomp-ipra" --elf "$ELF"
step start_shortcut python3 "$T/start_shortcut_patch.py" "$ASC/src/recomp-ipra"
step levelorder python3 "$T/levelorder_patch.py" "$ASC/src/recomp-ipra"
step regions python3 "$T/make_regions.py" "$ELF"
ibl() { python3 "$EG/tests/gen_ibloop.py" header "$ASC/src/spu/$1/spu_recomp.c" "$1" "$2" "${@:4}" > "$EG/$3.tmp"; mv "$EG/$3.tmp" "$EG/$3"; }
step mixer-loops ibl jobmod_31107645db58_e16A80 ibl_sa ibl_31107645db58.h 00019E80 0001A300 0001F000 0001F140 0001A100 0001A740 00019340 0001EE40 00019500 000196C0
step decoder-loops ibl jobmod_3a88c1cb87a9_e11A08 ibl_sm ibl_3a88c1cb87a9.h 00014500 00014080 00014E40 00013F00 0001A1C0 0001A080 00014B80 00014280 00019EC0
step noise python3 "$EG/tests/gen_nz.py" "$ASC/src/spu/jobmod_0be5cb89a80c_e41E8/spu_recomp.c" "$EG/nz_0be5cb89a80c_gen.h"
echo "ready: bash scripts/ps5/build-gowa-ps5.sh build"
