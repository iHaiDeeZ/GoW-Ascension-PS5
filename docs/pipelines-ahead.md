# Pipelines built ahead (v01.10)

When a large view appears for the first time, the game needs hundreds of graphics pipelines in one frame. Until v01.09 the draw
thread built them then, or waited for them, and the picture stood still for 50 to 200 milliseconds (over a second in an area the
console had never drawn).

## What happens by itself
Every pipeline that is met is written down in the title's cache folder (`scratch/rsx_shader_cache_v2`): `pso_recipes_v1.bin` (its state),
`pso_hlsl_v1.bin` (its shader texts) and `pso_keys_v1.bin` (which draw state leads to which pipeline). At the next start one thread
of the lowest priority builds them, the latest ones first. An area that has been visited once is smooth from the next start on.

The thread is held back on purpose: 200 pipelines a second, 100 while the game is being played, and nothing in the first two seconds.
7,000 pipelines take about 40 seconds. Without a limit it was about 280 a second, and the console went down once, five seconds after a start
at that speed. Whether the one caused the other is not known; there has been no crash in about 130 starts since.

## A list for the whole game
The lists hold shader texts made from the game: **never share them**, as with everything else the steps make.

1. `GOWA_PS5_HOST=<your PS5> py -3 scripts/ps5/pso-tour.py <out folder>` visits the title's 126 built-in start points, each with an empty test save
   folder, and plays a few seconds there. It takes some hours.
2. Copy `/data/GOWA/scratch/rsx_shader_cache_v2/pso_*_v1.bin` from the console (FTP) into a folder of your own, for example `work/pso`.
3. `py -3 scripts/ps5/pso-list.py shaders work/pso` makes `pso_recipes_ship_v1.bin`, `pso_hlsl_ship_v1.bin` and `pso_keys_ship_v1.bin` from them.
4. The build copies them into the title. `GOWA_PS5_PSO_LIST=0` leaves them out.

## Switches (env.txt)

| switch | what it does |
|---|---|
| `LD_PSO_RECIPES_SAVE=0` | nothing is written down |
| `LD_PSO_WARM=0` | nothing is built ahead |
| `LD_PSO_WARM_PACE=<n>` | pipelines a second (200; 0: no limit) |
| `LD_PSO_WARM_PLAY=<n>` | the same while playing (100; 0: as above) |
| `LD_PSO_WARM_AFTER=<ms>` | wait after the start (2000) |
| `LD_PSO_WARM_NEWEST=0` | in the order they were met |
| `LD_PSO_SHIP=0` | without the title's own list |
| `LD_PSO_KEYS=0` | the name of a pipeline is always made from its shader texts; `2`: both ways, compared |
| `LD_TEX_HELP=0` | new textures are copied by the draw thread, not by the recorder thread |
