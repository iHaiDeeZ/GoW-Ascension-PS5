#!/usr/bin/env bash
# run_rsx_v110.sh [secs]: v01.10's PC tests: textures through the vertex helper's queue (three ways), the float16 textures' decoder, and
# v01.08's tests of the same queue. Any difference: not 0.
set -e; H=$(cd "$(dirname "$0")" && pwd); V=$H/../libs/video; S=${1:-20}; D=$(mktemp -d); trap 'rm -rf "$D"' EXIT
CC=${CC:-clang}
$CC -O2 -mavx2 -msse4.2 -pthread -w -I "$V" "$H/test_rsx_tex_help_queue.c" -o "$D/t"
$CC -O2 -msse4.1 -w -I "$V" -I "$H/../include" "$H/test_rsx_tex_halves.c" -o "$D/h"
"$D/h" & a=$!; "$D/t" 1 "$S" 0 1 & b=$!; "$D/t" 2 "$S" 1 1 & c=$!; "$D/t" 3 "$S" 1 0 & d=$!; bash "$H/run_rsx_v108.sh" 300000 & e=$!
r=0; for p in $a $b $c $d $e; do wait $p || r=1; done; [ $r = 0 ] && echo "v01.10: all right"; exit $r
