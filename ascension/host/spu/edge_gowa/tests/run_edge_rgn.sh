#!/usr/bin/env bash
# Builds and runs test_edge_rgn (x86-64 with AVX2 and FMA, WSL): the EDGE job's regions against the lifted module 218 on
# recorded states, through the real SPU runtime.
#   CAP=<folder of cap_*.bin> ELF=<the game's decrypted EBOOT.ELF> bash run_edge_rgn.sh <args of the test>
#   GPU=1: with edge_gpu_light.c itself and its hooks as GOWA_EDGE_GPU=2, _BIN=1, _NT=1 have them (gpu_shim.c), else stubs.
#     mesh [seed] [rounds]: GOWA_EDGE_MESH's kept meshes against the job without (test_mesh.h); move: the same with another matrix in every frame (GOWA_EDGE_MOVE)
#     states | time | turn [entry] [rounds] | fuzz [seed] [rounds] [entry] | irq [seed] [rounds] | copy [rounds] | idx [seed] [rounds]
# The module's spu_recomp.c must have its hooks (tools/edge_hooks.py apply). REGEN=1 first makes ../edge_rgn_gen.h again
# (from cap_128.bin, any state with the module in it) and compares.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; ASC="$(cd "$HERE/../../../.." && pwd)"; KIT="$(cd "$ASC/../ps3kit" && pwd)"
OUT="${OUT:-${TMPDIR:-/tmp}/gowa-edge-rgn}"; mkdir -p "$OUT"; CC="${CC:-clang-22}"
CAP="${CAP:-$HOME/gowa-build/agents/w101/cap}"; ELF="${ELF:-$HOME/gowa-build/work/pristine/EBOOT.ELF}"
if [ -n "${REGEN:-}" ]; then
  python3 "$ASC/tools/spu_region.py" "$CAP/cap_128.bin" 44E0 ergn --consts F790-FA00 --lift jobmod_7868e9b847d1_e6D98_spu_func_ \
    --direct E550=3,4,5,6 --direct A880=3,4,86,87,92 --direct 73E0=3,4,5,6,7,8,9,10,11,12,13,14 --direct F538=3,4,5,6,81,84,86,89 \
    --direct BBC8=3,4 --direct D618=3,4,5,6,7 --direct DCB0=3,4 --direct CC98=3,4,5,6,7 --direct 9A60=3,4,5,6,7 \
    --idirect 4554,4594,461C,467C,4A4C,4F7C,53A4=3,4,5,6 --idirect 887C,8844,86B4,993C,98EC,984C,9974,98B4,B00C=3,4 --idirect D1E0=3,4,5,6 \
    --idirect 5D8C=3,4,5,6,7,8,9,10,79 --idirect D124=3,4 --idirect DBF4=3,4,5,6,7 --test-putback --insert 'C340:AF38=EDGE_IDX_OUT(ls,r3_1,r83,spu_xw(r4));' \
    --tail 8694=B028 --entry 51D0=edge_gpu_nt_51d0 --entry 9080=edge_gpu_nt_9080 | cmp - "$HERE/../edge_rgn_gen.h"
  echo "the generated header comes out the same"
fi
BASE=(-std=gnu17 -march=x86-64-v3 -msse4.1 -mfma -ffp-contract=off -frounding-math -w -fno-strict-aliasing -g -D_GNU_SOURCE -DPS3RECOMP_NO_SDL
      -I"$KIT/runtime/spu" -I"$ASC/host/spu" -I"$KIT/include" -I"$KIT/runtime/ppu" -I"$KIT/runtime/memory" -I"$KIT/runtime/syscalls"
      -I"$KIT/runtime/platform" -I"$KIT/libs/video" -I"$ASC" -include "$KIT/runtime/platform/ps3_declspec.h")
SPU=(-DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LIFTED_TU -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT)
build() { local o="$OUT/$1" s="$2" d="$3"; shift 3; if [ ! -f "$o" ] || [ -n "$(find "$s" $d -newer "$o" 2>/dev/null | head -1)" ]; then echo "  cc $(basename "$o")"; "$CC" -c "${BASE[@]}" "$@" "$s" -o "$o"; fi; }
G="$ASC/host/spu/edge_gowa"
build mod218.o "$ASC/src/spu/jobmod_7868e9b847d1_e6D98/spu_recomp.c" "$G/edge_rgn.h $G/edge_rgn_gen.h $G/edge_idx.h $ASC/host/spu/spu_region.h" -O2 "${SPU[@]}" -DSPU_XFLOAT_APPROX &
build pm.o "$ASC/src/spu/spu_wws_pm_at_0077CA80/spu_recomp.c" "" -O2 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK &
build pmn.o "$ASC/host/spu/pm_native.c" "$G/pm_native.h" -O2 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK &
wait
if [ ! -f "$OUT/pic.a" ]; then for d in "$ASC"/src/spu/pic_*/; do n=$(basename "$d"); build "$n.o" "$d/spu_recomp.c" "" -O2 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK; done; build pic_register.o "$ASC/src/spu/pic_register.c" "" -O1; ar rcs "$OUT/pic.a" "$OUT"/pic_*.o; fi
for f in spu_channels spu_drain spu_coherency spu_interp spu_dispatch_mt; do
  build rt_$f.o "$KIT/runtime/spu/$f.c" "$KIT/runtime/spu/spu_dma.h $KIT/runtime/spu/spu_context.h $KIT/runtime/spu/spu_lazy.h" -O2 -DSPU_ASSUME_SPU_FP -DSPU_HELPERS2 -DSPU_LS_NO_HOOKS -DSPU_USE_DISPATCH_MT
done
build edge_mesh.o "$ASC/host/spu/edge_mesh.c" "$KIT/runtime/spu/spu_lazy.h $G/gpu_light_ref.h $G/edge_mesh.h $KIT/include/ps3emu/ld_mesh.h" -O2 -DEM_TEST -Dedge_mesh_begin=real_mesh_begin
build edge_native.o "$ASC/host/spu/edge_native.c" "" -O1 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK
build win32_compat.o "$KIT/runtime/platform/win32_compat.c" "" -O1
T=test_edge_rgn; X=(); D=()
if [ -n "${GPU:-}" ]; then T=test_edge_rgn_gpu; X=("$OUT/gpu_shim.o"); D=(-DEDGE_GPU); build gpu_shim.o "$HERE/gpu_shim.c" "$ASC/host/spu/edge_gpu_light.c" -O2 "${SPU[@]}" -DSPU_XFLOAT_RESULT_CHECK; fi
build $T.o "$HERE/test_edge_rgn.c" "$HERE/edge_rt_host.h $HERE/test_mesh.h $G/edge_mesh.h $G/edge_rgn.h $G/edge_rgn_gen.h $G/edge_idx.h" -O2 "${SPU[@]}" -DSPU_XFLOAT_APPROX "${D[@]}"
"$CC" "$OUT"/{mod218,pm,pmn,edge_mesh,edge_native,win32_compat,$T}.o "${X[@]}" "$OUT"/rt_*.o "$OUT/pic.a" -Wl,--wrap=spu_wrch,--wrap=spu_rdch,--wrap=spu_indirect_branch,--wrap=spu_interp_run_until -o "$OUT/$T" -lpthread -lm
timeout "${LIMIT:-60}" "$OUT/$T" "$ELF" "$CAP" "$@"
