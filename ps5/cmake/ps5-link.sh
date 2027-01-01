#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later (after PS5_Vulkan's build scripts)
# The PS5 title link, for CMake (ps5.cmake's CMAKE_CXX_LINK_EXECUTABLE):
#
#   ps5-link.sh <out.elf> <objects...> --libs <libraries...> --flags <link flags...>
#
# As PS5_Vulkan's tools/build-radv-title.sh links a title with RADV (and scripts/ps5/build-d3d12-smoke.sh, the
# D3D12 test this follows): its startup (app_crt, app_cpp_runtime), the objects and libraries, the AGC link
# stubs, then radv_link_recipe's inputs (RADV whole, the SDK's libc++, libc++abi, libunwind, compiler-rt's
# builtins, the platform layer) and wraps, and the SDK's system module stubs. <out.elf> is the linked ELF (kept
# for llvm-symbolizer); beside it, <out>_ps5/eboot.elf (ps5-native-tool's PS5 ELF) and eboot.bin (fake-signed).
set -euo pipefail
OUT="$1"
shift
objs=() libs=() flags=()
mode=o
for a in "$@"; do
    case "$a" in
    --libs) mode=l; continue ;;
    --flags) mode=f; continue ;;
    esac
    case "$mode" in
    o) objs+=("$a") ;;
    l) case "$a" in -lm | -lpthread | -ldl | -lrt | -pthread) ;; *) libs+=("$a") ;; esac ;;   # in libc/libkernel
    f) [ -n "$a" ] && flags+=("$a") ;;
    esac
done

B="${PS5_BUILD_ROOT:-$HOME/ps5-build}"
V="$B/PS5_Vulkan"
SDK="$V/.deps/native/ps5-payload-sdk"
RADV="${PS5_RADV_DIR:-$V/.deps/native/radv-release}"   # v00.35: the game's own RADV (build-gowa-ps5.sh)
TOOL="$V/build/host/ps5-native-tool"
export PS5_CLANG="${PS5_CLANG:-/usr/bin/clang-22}"
OUTDIR="$(cd "$(dirname "$OUT")" && pwd)"
WORK="$OUTDIR/ps5-link"
mkdir -p "$WORK/obj" "$WORK/stubs"
cc() { PS5_PAYLOAD_SDK="$SDK" sh "$V/tooling/prospero-clang18" "$@"; }

# The title's startup and C++ runtime glue (built once), the AGC import stubs
for f in app_crt app_cpp_runtime; do
    if [ ! -f "$WORK/obj/$f.o" ] || [ "$V/tooling/native/$f.cpp" -nt "$WORK/obj/$f.o" ]; then
        cc -std=c++20 -O2 -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections \
            -c "$V/tooling/native/$f.cpp" -o "$WORK/obj/$f.o"
    fi
done
stub() {
    if [ ! -f "$WORK/stubs/$1.so" ]; then
        cc -std=c11 -O2 -fPIC -c "$V/$2" -o "$WORK/obj/$1_stub.o"
        "$SDK/bin/prospero-lld" --shared -soname "$1.prx" -o "$WORK/stubs/$1.so" "$WORK/obj/$1_stub.o"
    fi
}
stub libSceAgc vendor/ps5/sdk/stubs/agc_canary_link_stub.c
stub libSceAgcDriver vendor/ps5/sdk/stubs/agc_driver_canary_link_stub.c

# The system libraries a title gets. Not the SDK's whole target/lib: it also has the browser's
# (libScePosixForWebKit), the system processes' (libkernel_sys, libkernel_web), the shell's (libSceSysCore,
# libSceFsInternalForVsh, ...) and weak stubs. A symbol found first in one of those (ps5-native-tool binds an
# import to the first needed module that exports it) was NULL in the title: v00.01's readlink. Missing symbols
# fail the link here instead.
title_libs=()
for lib in libSceAudioOut libSceLibcInternal libSceNet libSceNetCtl libScePad libSceRandom libSceSysmodule \
        libSceSystemService libSceUserService libSceVideoOut libkernel; do
    title_libs+=("$SDK/target/lib/$lib.so")
done

# shellcheck source=/dev/null
source "$V/tools/radv-link.sh"
radv_link_recipe "$V" "$SDK" "$RADV/lib/libvulkan_radeon.ps5.a" || exit 2
# v00.10: our copy of the recipe's layout with a PT_TLS header (native thread-locals; ps5-pie-tls.ld says why).
# Every build since v00.12 has at least one native thread-local (ps5_tls_probe.c), so every build uses it.
radv_linker_script=(-T "$(dirname "${BASH_SOURCE[0]}")/ps5-pie-tls.ld" -L "$V/tooling/native")
# The linker: the SDK's prospero-lld (LLVM 21's ld.lld with the SDK's options), or with GOWA_PS5_LTO (ps5.cmake)
# LLVM 22's ld.lld with the same options, since the objects are LLVM 22 bitcode, plus the LTO backends'.
# -mllvm -emulated-tls is prospero-lld's own (whatever the objects were compiled with): it is what the LTO code
# generation then uses, so a native-TLS build (GOWA_PS5_EMUTLS unset) turns it off again.
lld=("$SDK/bin/prospero-lld")
if [ -n "${GOWA_PS5_LTO:-}" ]; then
    lld=("${GOWA_PS5_LLD:-/usr/bin/ld.lld-22}" -m elf_x86_64 -pie --eh-frame-hdr -z max-page-size=0x4000
         -mllvm -emulated-tls --hash-style=gnu
         --lto-O3 --thinlto-jobs="${GOWA_PS5_LTO_JOBS:-3}" --thinlto-cache-dir="$WORK/thinlto-cache"
         --thinlto-cache-policy=cache_size_bytes=8g)
    [ "${GOWA_PS5_EMUTLS:-0}" = 1 ] || lld+=(-mllvm -emulated-tls=false)
    for o in ${GOWA_PS5_LTO_MLLVM:-}; do lld+=(-mllvm "$o"); done
    echo "ps5-link: LTO ($GOWA_PS5_LTO, ${GOWA_PS5_LTO_JOBS:-3} jobs) with ${lld[0]}"
fi
# v00.95: the functions that ran in console profiles first and side by side (hot-order.txt, scripts/ps5/make-order.py):
# the hot code lay in 16 KB pages all over the 97 MB of .text. A name the build no longer has is skipped.
# GOWA_PS5_ORDER=0: the objects' own order; a path: another file.
order=()
order_file="${GOWA_PS5_ORDER:-$(dirname "${BASH_SOURCE[0]}")/hot-order.txt}"
if [ "$order_file" != 0 ] && [ -f "$order_file" ]; then
    order=(--symbol-ordering-file="$order_file" --no-warn-symbol-ordering)
    echo "ps5-link: hot functions first ($order_file)"
fi
# --no-dependent-libraries: the Windows renderer's #pragma comment(lib, "d3d12.lib") and the like (ps4-kit's
# PS4 link drops them the same way)
# The title heap's lock (v01.12, kit/ps5_heaplock.c): the allocator's own object, its sched_yield sent to ps5_heap_yield. It is linked by name, so
# the one in the library stays out.
heap_lock=()
if "$SDK/bin/prospero-ar" t "$SDK/target/lib/libps5platform.a" | grep -x mspace.o > /dev/null; then
    (cd "$WORK/obj" && rm -f mspace.o heap_lock.o && "$SDK/bin/prospero-ar" x "$SDK/target/lib/libps5platform.a" mspace.o &&
        "$SDK/bin/prospero-objcopy" --redefine-sym sched_yield=ps5_heap_yield mspace.o heap_lock.o)
    heap_lock=("$WORK/obj/heap_lock.o")
else
    echo "NOTE: no mspace.o in libps5platform.a: the heap's lock is the library's own (kit/ps5_heaplock.c)" >&2
fi

"${lld[@]}" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
    ${order[@]+"${order[@]}"} \
    --no-dependent-libraries \
    --version-script "$V/tooling/native/app-symbols.map" --exclude-libs=ALL \
    -e _start -o "$OUT" \
    "${flags[@]}" \
    "$WORK/obj/app_crt.o" "$WORK/obj/app_cpp_runtime.o" "${objs[@]}" ${heap_lock[@]+"${heap_lock[@]}"} \
    --start-group "${libs[@]}" --end-group \
    "$WORK/stubs/libSceAgc.so" "$WORK/stubs/libSceAgcDriver.so" \
    "${radv_link_inputs[@]}" \
    --as-needed "${title_libs[@]}"

E="${OUT}_ps5"
mkdir -p "$E"
"$TOOL" link --in "$OUT" --out "$E/eboot.elf" \
    --stub-dir "$SDK/target/lib" --stub "$WORK/stubs/libSceAgc.so" \
    --stub "$WORK/stubs/libSceAgcDriver.so" --module-sdk 0x02000009 \
    --companion-sdk 0x08050001 --file-name eboot.elf
"$TOOL" self --sign --in "$E/eboot.elf" --out "$E/eboot.bin" --magic 0x1D3D154F
"$TOOL" self --inspect --file "$E/eboot.bin" > /dev/null
echo "eboot: $E/eboot.bin ($(stat -c %s "$E/eboot.bin") bytes)"
