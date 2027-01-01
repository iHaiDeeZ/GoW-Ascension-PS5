# The whole game's shaders in one pack (v01.02)

`shaders/all.pack` (167 MiB, 19,921 shaders) goes into the title as `/app0/shaders/d3dcompile.pack`. Before v01.02 the pack held
2,471 shaders: those somebody had met while playing. A shader outside the pack is compiled on the console the first time it is seen
(~25 ms by vkd3d, ~17 ms of file work), and the frame waits for it: the short stops in new places.

## Where the shaders come from
All 13 single-player archives are read (122,710 shader records) and the exact text the renderer will ask for is made from each
record: the same decompiler, the same rewrite, the same options. Checked: 1,279 of the 1,353 pixel programs known from play and all
359 vertex programs come out byte for byte. On 2026-12-25, 140 of the 158 shaders the console had to build since 23 December (89%)
were in this list.

| kind | requests |
|---|---|
| pixel, plain | 12,465 |
| pixel, half-height target | 2,106 |
| pixel, alpha test | 932 |
| vertex | 2,971 |
| compiled on a console during play and in neither list | 602 |
| already in the project (shaders/dxbc) | 2,471 |

Not covered: render scale 100 (its texts differ), shadow-compare variants, some post passes. Those are compiled on the console as before.

## Making it again
Only needed when the text the renderer writes changes (rsx_vp/fp_decompile, fxc_regs, ld_vs_precise_text) or the render-scale rule does.

1. WSL, in `scripts/shaderpack` (`GOWA_USRDIR=<your game/PS3_GAME/USRDIR/>`): `extract.py`, `keys.py`, then
   `python3 gen_all.py ~/gowa-build/shaderpack-req`; tar the folder to `work/shaderpack/req.tar`.
2. Windows: `py -3 scripts/ps5/shaderpack-compile.py work/shaderpack/req.tar work/shaderpack/all 6` (~5.5 minutes, d3dcompiler_47).
3. `py -3 scripts/ps5/shaderpack-pack.py shaders/all.pack shaders/dxbc work/shaderpack/all/dxbc` (~1.5 minutes, reads itself back).
   `shaders/dxbc` may be missing; it holds what consoles compiled while playing.
4. The build copies `shaders/all.pack` by itself (before 01.13 only if there was a `shaders/dxbc` folder too). `GOWA_PS5_PACK=0`: only shaders/dxbc, as before.

## Reading it
ps4-kit `gpu/ps4_d3dcompile.c`: on the PS5 a pack up to 400 MiB is read once at the start and held in memory: no shader is read from the
drive in play. A larger one, or one there is no memory for, keeps only its index in memory (24 bytes a shader) and each shader is read when it
is asked for; elsewhere that starts above 48 MiB, as before. A pack that is cut short is refused and the
shaders are compiled on the console.

Switches (env.txt): `GOWA_SHADER_PACK=<path>` another pack, `=0` none; `GOWA_D3DCOMPILE_DIR=<folder>` another cache folder;
`LD_STORE_ASYNC=0` writes the renderer's own cache file on the builder again.

## The pipelines

A shader from the pack still has to become a pipeline of the graphics driver. The renderer records every pipeline it makes
(`pso_recipes_v1.bin`, `pso_hlsl_v1.bin` in its cache folder). At the next start the PS5 title builds those in the background while the
game runs, together with the list the title brings, if it has one: `pso_recipes_ship_v1.bin` and `pso_hlsl_ship_v1.bin` in
`/app0/shaders` (they hold shader text made from the game: not in this repository). What the driver compiled is kept in memory and in one
file, `pipelines_v1.bin` in its cache folder (`/data/GOWA/mesacache`).

Switches, in `env.txt`:

- `LD_PSO_PRECOMPILE=1`: the recorded pipelines are built before the game begins, with a progress screen, on 10 threads.
- `LD_PSO_SHIP=0`: the title's own list is not used.
- `GOWA_PIPE_CACHE=0`: one file for each pipeline, as Mesa does it. Pipelines an earlier version left in `mesa_shader_cache` are taken over
  as they are asked for; that folder can be deleted, and what it still held is then compiled again.

## Checking it
`scripts/ps5/fresh-console.sh <tag> <save root> <min draws> <secs> <out dir> [GOWA_SHADER_PACK=...]` plays with empty caches, as on a
console that never ran the game, and prints where the shaders came from and the long frames. `scripts/ps5/fresh-clean.py` deletes its
folders afterwards.
