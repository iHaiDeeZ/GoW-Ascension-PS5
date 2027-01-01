#!/usr/bin/env bash
# God of War: Ascension for the PS5: the game built for the x86_64-sie-ps5 target (Zen 2: AVX2 and FMA3 on) in
# ~/gowa-build/build-ps5, then the title folder out/ps5/PPSA98200. WSL, after scripts/ps5/setup-ps5.sh,
# build-vkd3d-ps5.sh and build-ffmpeg-ps5.sh:
#
#   source ~/ps5-build/env.sh
#   GOWA_VERSION=00.01 bash scripts/ps5/build-gowa-ps5.sh          # build, then the title folder
#   bash scripts/ps5/build-gowa-ps5.sh build | title                # one step
#   py -3 scripts/ps5/ftp-deploy.py out/ps5/PPSA98200 <ps5 ip> 2120 (Windows: eboot.bin made executable)
#
# Profile-guided and link-time optimisation (all off by default; scripts/ps5/pgo-merge.sh):
#   GOWA_PGO=gen                     the instrumented title (ASCENSION_PGO=GEN): its counters go to
#                                    /data/GOWA/pgo/gowa-<boot time>.profraw (the lab's "pgo dump", every 120 s)
#   GOWA_PGO=use GOWA_PGO_PROFILE=<merged .profdata>   optimised with that profile (ASCENSION_PGO=USE)
#   GOWA_PGO=csgen GOWA_PGO_PROFILE=<it>                optional: context-sensitive training on top of it
#   GOWA_PS5_LTO=thin                ThinLTO (ps5.cmake; GOWA_PS5_LTO_JOBS backends at the link, 3 by default)
#   GOWA_PPU_WB=ON|OFF               ASCENSION_PPU_WB for a new build folder (else the folder's cache decides)
#   GOWA_PPU_IPRA=ON|OFF             ASCENSION_PPU_IPRA likewise (src/recomp-ipra, made by ascension/tools/ipra_patch.py)
#   GOWA_PPU_IPRA_POISON=ON|OFF      ASCENSION_PPU_IPRA_POISON likewise: its checking build
#   GOWA_SRC, GOWA_PS5_PROJ, GOWA_PS5_OUT, GOWA_PS5_LOGS, GOWA_PS5_OELF: another tree, project (ps5/cmake), title
#                                    folder, log folder, ELF folder (a build that is not the usual one)
#   GOWA_PS5_HFR=1                   the title declares high-frame-rate output (param.json attribute3 0x80040, as
#                                    PS5_Vulkan's param-runner-hfr.json): VideoOut runs at 119.88 Hz where the TV takes it
#                                    at the console's output (FSR 3 frame generation needs it; ps5/gpu/ps5_d3d12.c)
#   GOWA_PS5_EMUTLS=0                native thread-locals instead of emulated ones. No console is known to lay them out the way
#                                    this needs (the title then stops at its start and says so), so the default is 1.
#   GOWA_PS5_SHADERS_EXTRA=<dir>     more d3dcompiler_47 shaders (<dir>/dxbc/*.dxbc) into the title's shader pack
# Use a build folder of its own for each (GOWA_PS5_BUILD): the instrumented objects are not the optimised ones.
#
# The game's own files stay in /data/GOWA/game (scripts/upload-game.py --dest /data/GOWA/game, as on the PS4), or
# in the title folder's game/ when the title cannot see /data. The linked ELF is kept as
# ~/gowa-build/oelf/ps5-vXX.YY.elf for the crash log's addresses.
set -euo pipefail
MODE="${1:-all}"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
PROJ="${GOWA_PS5_PROJ:-$HERE}"   # ps5/cmake (toolchain, ps5.cmake, link) from here
PS4_KIT="${PS4_KIT:-$HOME/ps4-kit}"
B="$HOME/gowa-build"
SRC="${GOWA_SRC:-$HERE/ascension}"
BUILD="${GOWA_PS5_BUILD:-$B/build-ps5}"   # GOWA_PS5_BUILD: another build folder (an emulated-TLS one, say)
JOBS="${JOBS:-6}"   # the lifted PPU files are ~10 MB of C++ each: 2-3 GB a compiler
FF="${PS5_FFMPEG:-$HOME/ps5-build/ffmpeg-ps5}"
V="$HOME/ps5-build/PS5_Vulkan"
TITLE=PPSA98200
[ -n "${PS5_PAYLOAD_SDK:-}" ] || { echo "source ~/ps5-build/env.sh first" >&2; exit 2; }
LOGS="${GOWA_PS5_LOGS:-$B/logs}"
OELF="${GOWA_PS5_OELF:-$B/oelf}"
mkdir -p "$LOGS" "$OELF"
export GOWA_PS5_EMUTLS="${GOWA_PS5_EMUTLS:-1}"   # ps5-toolchain.cmake and ps5-link.sh read it

build() {
    [ -f "$FF/lib/libavcodec.a" ] || { echo "no PS5 FFmpeg in $FF (scripts/ps5/build-ffmpeg-ps5.sh)" >&2; exit 2; }
    # As the PS4 build (GOWA_PS4=ON), but the SPU code's FMA3 paths and the PPU's AVX2 on: the PS5's
    # CPU has both (the Jaguar had neither).
    local lean=OFF
    [ -f "$SRC/src/recomp-lean/ppu_recomp.h" ] && lean=ON
    local opt=()
    # What prepare-ps5.sh made: the write-back PPU code, and its register-allocated form (the fastest) when it is there
    if [ -f "$SRC/src/recomp-wb/ppu_recomp.h" ]; then lean=ON; GOWA_PPU_WB="${GOWA_PPU_WB:-ON}"; opt+=(-DASCENSION_PPU_VM_FAST=ON); GOWA_PPU_BARE="${GOWA_PPU_BARE:-ON}"; fi
    if [ -f "$SRC/src/recomp-ipra/ppu_recomp.h" ]; then GOWA_PPU_IPRA="${GOWA_PPU_IPRA:-ON}"; fi
    if [ "${GOWA_PPU_CLASSIC:-0}" = 1 ]; then lean=OFF; GOWA_PPU_WB=OFF; GOWA_PPU_IPRA=OFF; GOWA_PPU_BARE=OFF; opt=(); fi
    case "${GOWA_PGO:-}" in
    gen) opt+=(-DASCENSION_PGO=GEN) ;;
    use | csgen)
         [ -f "${GOWA_PGO_PROFILE:-}" ] || { echo "GOWA_PGO=$GOWA_PGO: GOWA_PGO_PROFILE=<merged .profdata>" >&2; exit 2; }
         opt+=(-DASCENSION_PGO="${GOWA_PGO^^}" -DASCENSION_PGO_PROFILE="$(realpath "$GOWA_PGO_PROFILE")") ;;
    "") opt+=(-DASCENSION_PGO=) ;;
    *) echo "GOWA_PGO: gen, use or csgen" >&2; exit 2 ;;
    esac
    opt+=(-DGOWA_PS5_LTO="${GOWA_PS5_LTO:-OFF}" -DGOWA_PS5_LTO_JOBS="${GOWA_PS5_LTO_JOBS:-3}")
    [ -n "${GOWA_PPU_WB:-}" ] && opt+=(-DASCENSION_PPU_WB="$GOWA_PPU_WB")
    [ -n "${GOWA_PPU_IPRA:-}" ] && opt+=(-DASCENSION_PPU_IPRA="$GOWA_PPU_IPRA")
    [ -n "${GOWA_PPU_IPRA_POISON:-}" ] && opt+=(-DASCENSION_PPU_IPRA_POISON="$GOWA_PPU_IPRA_POISON")
    [ -n "${GOWA_PPU_BARE:-}" ] && opt+=(-DASCENSION_PPU_VM_BARE="$GOWA_PPU_BARE")
    # The flag sits in the folder's cache since its first configure: a folder made with the other kind is configured afresh.
    local other=-fno-emulated-tls
    [ "$GOWA_PS5_EMUTLS" = 1 ] || other=-femulated-tls
    if [ -f "$BUILD/CMakeCache.txt" ] && grep -q -- "CMAKE_C_FLAGS:.* $other" "$BUILD/CMakeCache.txt"; then
        echo "$BUILD was made with $other: configuring it again, everything is compiled anew"
        rm -f "$BUILD/CMakeCache.txt"
    fi
    cmake -S "$SRC" -B "$BUILD" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$PROJ/ps5/cmake/ps5-toolchain.cmake" \
        -DCMAKE_BUILD_TYPE=Release -DGOWA_PS5=ON -DGOWA_PS5_CMAKE="$PROJ/ps5/cmake/ps5.cmake" "${opt[@]}" \
        -DPS4_KIT_DIR="$PS4_KIT" \
        -DPS5_RADV_DIR="${GOWA_RADV_DIR:-$HOME/ps5-build/radv-gowa}" \
        -DPS3RECOMP_FFMPEG_RUNTIME=ON -DPS3RECOMP_FFMPEG_STATIC=ON \
        -DPS3RECOMP_FFMPEG_INCLUDE_DIR="$FF/include" -DPS3RECOMP_FFMPEG_LIB_DIR="$FF/lib" \
        -DPS3RECOMP_NO_SDL=ON -DASCENSION_SPU_FMA=ON -DASCENSION_PPU_AVX2=ON \
        -DASCENSION_PPU_LEAN_STORES=$lean -DASCENSION_SPU_CODEGEN2=ON -DASCENSION_SPU_LINE_TABLES=ON \
        > "$LOGS/configure-ps5.log" 2>&1 || { tail -40 "$LOGS/configure-ps5.log"; exit 1; }
    echo "configured: PPU lean stores $lean, $(grep -o 'FFmpeg: .*linked in[^,]*' "$LOGS/configure-ps5.log" | head -1 || echo 'FFmpeg NOT linked')"
    grep -E "PGO: |GOWA_PS5_LTO: " "$LOGS/configure-ps5.log" || true
    local t0=$SECONDS
    if ninja -C "$BUILD" -j "$JOBS" -k 0 > "$LOGS/build-ps5.log" 2>&1; then
        echo "build OK in $((SECONDS - t0)) s: $(grep -o 'eboot: .*' "$LOGS/build-ps5.log" | tail -1)"
    else
        echo "build FAILED after $((SECONDS - t0)) s (log: $LOGS/build-ps5.log)"
        grep -E "error:|FAILED:|undefined symbol|undefined reference|duplicate symbol" "$LOGS/build-ps5.log" | head -60
        exit 1
    fi
}

title() {
    local version="${GOWA_VERSION:?GOWA_VERSION=XX.YY}"
    local eboot="$BUILD/AscensionRecomp_ps5/eboot.bin"
    [ -f "$eboot" ] || { echo "no $eboot: build first" >&2; exit 1; }
    local app="${GOWA_PS5_OUT:-$HERE/out/ps5}/$TITLE"
    rm -rf "$app"
    mkdir -p "$app/sce_sys" "$app/sce_module"
    cp "$eboot" "$app/eboot.bin"
    python3 - "$V/sce_sys/param-radv.json" "$app/sce_sys/param.json" "$version" "${GOWA_PS5_HFR:-0}" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
if sys.argv[4] == "1":   # GOWA_PS5_HFR: high-frame-rate output (PS5_Vulkan R31/R92: 0x80040; VideoOut grants mode 15 or not)
    d["attribute3"] = int(d.get("attribute3", 0)) | 0x80040
d["titleId"] = "PPSA98200"
d["conceptId"] = "98200"
d["contentId"] = "UP9000-PPSA98200_00-GOWASCENSION0000"
major, minor = sys.argv[3].split(".")
# "01.MMM.000" as PS5_Vulkan's titles (a major version of 00 may be refused): v00.01 -> 01.001.000, v01.02 -> 01.102.000
d["contentVersion"] = "01.%03d.000" % (int(major) * 100 + int(minor))
d["localizedParameters"]["en-US"]["titleName"] = "God of War: Ascension"
json.dump(d, open(sys.argv[2], "w"), indent=2)
PY
    # icon0.png: your disc's art (sce_sys/local/) else the original's; the launch pictures are PS5_Vulkan's plain ones
    if [ -f "$HERE/sce_sys/local/icon0.png" ]; then cp "$HERE/sce_sys/local/icon0.png" "$app/sce_sys/"
    else cp "$HERE/sce_sys/icon0.png" "$app/sce_sys/"; fi
    cp "$V/sce_sys/pic0.dds" "$V/sce_sys/pic1.dds" "$app/sce_sys/"
    cp "$V/runtime/libc.prx" "$app/sce_module/libc.prx"
    # The renderer's shaders as d3dcompiler_47 made them (the PS4 build's pack: the same renderer, the same keys)
    if [ "${GOWA_PS5_PACK:-1}" != 0 ] && [ -f "$HERE/shaders/all.pack" ]; then
        # v01.02: the whole game's shaders, made once from the archives (docs/shader-pack.md). GOWA_PS5_PACK=0: only
        # shaders/dxbc, as before. v01.13: also without a shaders/dxbc folder (the pack was left out then, without a word).
        mkdir -p "$app/shaders"
        cp "$HERE/shaders/all.pack" "$app/shaders/d3dcompile.pack"
        echo "shader pack: the whole game's ($(($(stat -c %s "$HERE/shaders/all.pack") >> 20)) MiB)"
    elif ls "$HERE/shaders/dxbc/"*.dxbc > /dev/null 2>&1; then
        mkdir -p "$app/shaders"
        if [ -n "${GOWA_PS5_SHADERS_EXTRA:-}" ]; then   # the project's shaders and the extra ones, in one pack
            local merged; merged="$(mktemp -d)"
            mkdir -p "$merged/dxbc"
            cp "$HERE/shaders/dxbc/"*.dxbc "$GOWA_PS5_SHADERS_EXTRA/dxbc/"*.dxbc "$merged/dxbc/"
            python3 "$PS4_KIT/scripts/d3dcompile-helper.py" pack "$merged" "$app/shaders/d3dcompile.pack"
            rm -rf "$merged"
        else
            python3 "$PS4_KIT/scripts/d3dcompile-helper.py" pack "$HERE/shaders" "$app/shaders/d3dcompile.pack"
        fi
    else
        echo "no shader pack: the console compiles each shader when it first meets it (docs/shader-pack.md)"
    fi
    # v01.10: the pipelines to build ahead (scripts/ps5/pso-list.py joins what consoles wrote while playing). Without the
    # two files the console still learns its own. GOWA_PS5_PSO_LIST=0: left out.
    if [ "${GOWA_PS5_PSO_LIST:-1}" != 0 ] && [ -f "$HERE/shaders/pso_recipes_ship_v1.bin" ] && [ -f "$HERE/shaders/pso_hlsl_ship_v1.bin" ]; then
        mkdir -p "$app/shaders"
        cp "$HERE/shaders/pso_recipes_ship_v1.bin" "$HERE/shaders/pso_hlsl_ship_v1.bin" "$app/shaders/"
        [ ! -f "$HERE/shaders/pso_keys_ship_v1.bin" ] || cp "$HERE/shaders/pso_keys_ship_v1.bin" "$app/shaders/"
        echo "pipelines to build ahead: $(($(stat -c %s "$HERE/shaders/pso_hlsl_ship_v1.bin") >> 20)) MiB of texts"
    fi
    # v01.03: the set for the PS5's own trophy list (made from your game by scripts/trophies/trp2ucp.py into work/trophies/out) and
    # the helper that writes it (ps5/trophies). GOWA_PS5_TROPHY_SET=0: left out, the title then never touches that list.
    local tset="$HERE/work/trophies/out/TROPHY.UCP"
    if [ "${GOWA_PS5_TROPHY_SET:-1}" != 0 ] && [ -f "$tset" ]; then
        mkdir -p "$app/trophies"
        "$PS5_PAYLOAD_SDK/bin/prospero-clang" -std=gnu11 -O2 -Wall -Wextra -Werror -o "$app/trophies/gowa-trophies.elf" \
            "$HERE/ps5/trophies/helper.c" "$HERE/ps5/trophies/trophy_record.c"
        cp "$tset" "$app/trophies/TROPHY.UCP"
        echo "trophies: the PS5 list's set ($(stat -c %s "$tset") bytes) and its helper"
    fi
    [ "${GOWA_PS5_HFR:-0}" = 1 ] && echo "title: declares 120 Hz output (GOWA_PS5_HFR=1, attribute3 0x80040)"
    cp "$BUILD/AscensionRecomp" "$OELF/ps5-v$version.elf"
    echo "title: $app (eboot.bin $(stat -c %s "$app/eboot.bin") bytes, version $version)"
}

case "$MODE" in
build) build ;;
title) title ;;
all) build; title ;;
*) echo "unknown mode $MODE (build | title | all)" >&2; exit 2 ;;
esac
