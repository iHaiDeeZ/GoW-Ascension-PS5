<p align="center">
  <img src="docs/images/banner.png" alt="Ascension for PS5, a static recompilation" width="100%">
</p>

<p align="center">
  <img alt="Status: playable" src="https://img.shields.io/badge/status-playable-6c9a5a">
  <img alt="PS5 homebrew" src="https://img.shields.io/badge/PS5-homebrew-1f5fd6">
  <img alt="Static recompilation" src="https://img.shields.io/badge/PS3-static%20recompilation-d6a860">
  <a href="LICENSE"><img alt="MIT" src="https://img.shields.io/badge/license-MIT-6c9a5a"></a>
</p>

<h3 align="center">God of War: Ascension, recompiled for the PS5. You build it from your own disc.</h3>

<p align="center">
  <a href="#getting-started"><b>Getting started</b></a> ·
  <a href="#how-fast-it-runs">How fast it runs</a> ·
  <a href="#quick-menu">Quick menu</a> ·
  <a href="#trophies">Trophies</a> ·
  <a href="#faq">FAQ</a> ·
  <a href="#thanks">Thanks</a>
</p>

---

## Overview

This is a port of the PS3 game **God of War: Ascension** to jailbroken PS5 consoles, built on
**[BilalReloaded's PC port](https://github.com/bc160201983/GoW-Ascension-Recomp)**, a *static
recompilation*. It is not a general PS3 emulator: tools translate this one game's PowerPC (PPU) and SPU
machine code into C and C++ ahead of time, a runtime (ps3kit) stands in for the PS3's system libraries,
and a Direct3D 12 renderer draws the RSX graphics work. On the PS5, Direct3D 12 runs through vkd3d and
Mesa's RADV Vulkan driver, from
[mihawk-99's PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan).

> [!IMPORTANT]
> **No game code, no game data and no ready-made build are in this repository.** You need **your own copy**
> of the game (the US disc, BCUS98232 1.00) and you translate it yourself with the steps below. What the
> steps make comes from the game: never share it.

It is the PS5 half of [GoW-Ascension-PS4](https://github.com/iHaiDeeZ/GoW-Ascension-PS4). The PS4 turned
out to be too slow for this game; the PS5 is not.

## Highlights

- **Single player on a base PS5**, drawn at 2560 x 1440 by default. 1280 x 720 and 3840 x 2160 can be
  chosen in the quick menu.
- **Most of the heavy PS3 work is native x86-64 code.** Whole EDGE geometry jobs, joint animation, fog
  noise, the sea's waves, audio jobs and the job manager that starts them all were rewritten or generated as
  native code. Each one is checked against the translated original by the tests beside it
  (`ascension/host/spu/edge_gowa/tests`).
- **Work that would give the same result again is not done again.** The PS3 prepared every rigid mesh anew in every
  frame. Here a mesh is prepared once and stays in the GPU's memory, also when it moves.
- **The graphics pipelines are ready before they are needed.** What a console has met once is written down and built in
  the background at the next start, so a large new view rarely stops the picture.
- **The game's vertex programs that stream in during play are translated too**, 70 of them, so fights no
  longer fall back to the SPU interpreter.
- **A quick menu over the game** for resolution, upscaling, frame-rate limit, picture and logs.
- **AMD FSR**: FSR 1 upscaling, FSR 3 anti-aliasing and FSR 3 frame generation (for 120 Hz screens).
- **Trophies in the PS5's own list** (optional, made from your own game).
- **A lab** for people who want to work on it: live statistics, screenshots, a sampling profiler and
  scripted test runs over the network.

## How fast it runs

Measured on a base PS5 (firmware 13.60) with version 01.10, at 2560 x 1440, limited to 60 fps, with the
profile-guided build, the whole game's shader pack and a ready-made list of pipelines (see
[docs/pipelines-ahead.md](docs/pipelines-ahead.md)). Each line is one scene, played for about 40 seconds with
random input, from the moment the area appears. "Lowest" is the slowest 5 seconds. "Longest stop" is the longest
time one single picture stood still.

| Scene | Average | Lowest | Longest stop | Version 01.09 (average / lowest / stop) |
|---|---|---|---|---|
| Chapter 7 | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.9 / under 40 ms |
| Chapter 10 | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.1 / 72 ms |
| Chapter 12 | 60.0 fps | 59.9 fps | under 40 ms | 60.0 / 59.9 / 60 ms |
| Chapter 17 | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.9 / 96 ms |
| Chapter 18 | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.9 / 142 ms |
| Chapter 20 | 59.9 fps | 59.9 fps | 49 ms | 59.9 / 59.9 / 209 ms |
| Chapter 21 | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.9 / 55 ms |
| **Chapter 22** | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.9 / 47 ms |
| Chapter 27 | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.9 / 101 ms |
| Chapter 28 | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.9 / 66 ms |
| Chapter 30 | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.5 / 59 ms |
| Megaera fight | 59.8 fps | 58.9 fps | 85 ms | 59.9 / 59.0 / 120 ms |
| Giant fight | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.9 / 51 ms |
| Arena | 59.9 fps | 59.9 fps | under 40 ms | 59.9 / 59.9 / 68 ms |

These are the slow ones: the other 19 chapter starts averaged 59.7 fps or more with version 01.07, and none of them had
5 seconds under 59 fps (they were not played again since). The opening of chapter 22 is the heaviest view found so far
(about 4,300 draws a frame); it holds 60 now, but with almost nothing to spare: without the limit it runs at 60.5 fps.
In 46 minutes of the Megaera fight in one session, fought again and again, 513 of 521 stretches of 5 seconds had 58 fps
or more; the lowest had 56, right after the fight is loaded again.

One run a scene, and the random input is not the same twice, so differences of a few tenths mean nothing. The stops
came from hundreds of graphics pipelines that a new view needs at once. Since 01.10 they are built in the background, from
about two seconds after the start: the scenes above began about 35 seconds after the start, when 6,100 of 7,000 were ready.
Whoever is faster than that, or meets something nobody has recorded, still sees a stop. On a console that has never run
the title, the graphics driver builds each pipeline much more slowly: a view that was reached at once there stood still for
2.7 seconds with 01.10. Since 01.12 the driver's pipelines are kept in one file: with empty caches the longest stop in chapter 20 was
86 ms instead of 804 ms (one start each); where the title has run before there is no difference. A build without the profile, the shader pack or the list is slower and stops more often.

## Getting started

**You need**

- your own **US disc of the game (BCUS98232, version 1.00)**, with its `EBOOT.BIN` decrypted to an ELF by
  your own tools;
- a jailbroken **PS5** with an ELF loader, an FTP server and ShadowMountPlus (it puts titles from
  `/data/homebrew` on the home screen), and about 37 GB free;
- a PC with **Linux or WSL**: clang 22, CMake, Ninja, Python 3 with Pillow, bison, flex and nasm. The game's
  translated files are large; plan 2-3 GB of memory for each compile job;
- [ps4-kit](https://github.com/iHaiDeeZ/ps4-kit) in `~/ps4-kit` with its vkd3d 2.1 source unpacked (its
  setup does this), and the FFmpeg 7.1.1 source archive.

**Steps**

1. Make the PS5 build environment. It fetches PS5_Vulkan, its Mesa and its SDK, and builds the graphics
   driver and vkd3d with this port's patches (`ps5/patches`):

   ```bash
   bash scripts/ps5/setup-ps5.sh
   source ~/ps5-build/env.sh
   bash scripts/ps5/build-radv-gowa.sh
   FFMPEG_TARBALL=<ffmpeg-7.1.1.tar.xz> bash scripts/ps5/build-ffmpeg-ps5.sh
   git -C ~/ps4-kit apply "$PWD/ps5/patches/ps4-kit-shader-pack.patch"
   ```

2. Make the European executable that the port's addresses are written for, then translate the game:

   ```bash
   bash scripts/setup.sh <your decrypted EBOOT.elf>
   bash scripts/ps5/prepare-ps5.sh
   ```

3. Build the title folder, `out/ps5/PPSA98200`:

   ```bash
   GOWA_VERSION=01.13 bash scripts/ps5/build-gowa-ps5.sh
   ```

4. Copy your disc's `PS3_GAME` folder to `game/PS3_GAME`, put the European `EBOOT.ELF`
   (`~/gowa-build/work/pristine/EBOOT.ELF`) into its `USRDIR`, and send it to the console once (35 GB):

   ```bash
   python3 scripts/upload-game.py --host <PS5 IP> --port <FTP port> --dest /data/GOWA/game
   ```

5. Send the title. The script also makes `eboot.bin` executable, which a plain FTP copy does not:

   ```bash
   python3 scripts/ps5/ftp-deploy.py out/ps5/PPSA98200 <PS5 IP> <FTP port>
   ```

6. Load your jailbreak's kernel patches first, then ShadowMountPlus, and start **God of War: Ascension**
   from the home screen.

**If it does not start**

The reason is in `/data/GOWA/boot-trace.log` on the console, in its last lines.

| What you see | What it is |
|---|---|
| `thread-locals are not where the build put them` | The title was built without `GOWA_PS5_EMUTLS=1`. Up to version 01.10 you had to set that yourself, and this page did not say so. Now `build-gowa-ps5.sh` does it. Update, and build again. |
| `EBOOT.ELF is missing in ...` or `There is no folder ...` | Step 4 is incomplete. The console needs `/data/GOWA/game/PS3_GAME/USRDIR/EBOOT.ELF`, the European one that step 2 made, beside the disc's own `EBOOT.BIN`. |
| A crash with "signal 4" right at the start, `gowa.log` empty | One of the two above, from a build before 01.11. It is not your firmware. |
| No picture, and `live-draw init FAILED` in `gowa.log` | A title without a shader pack, from a build before 01.13: one of the renderer's own shaders did not compile on the console, and the whole renderer stayed off. The quick menu is part of it. Update, and build again. |
| No shadows under anybody | Before 01.13 they were off until you switched them on: quick menu, **Display**, **Dynamic shadows**. The choice is saved, so a console that has it off keeps it off after an update. |

If it is something else, please open an issue with `boot-trace.log`, `crash.log` and `logs/gowa.log` from `/data/GOWA`.

> [!NOTE]
> Checked on 2026-12-26 from a clean copy of this repository: steps 2 and 3 run through, and the translated
> code is the same as in the version measured above. `build-radv-gowa.sh` was run again too. Not checked:
> step 1 as a whole on a fresh machine, and the title from that clean build on the console. With 01.13 a title was started on the
> console without a shader pack and with empty caches, as a first build is: the picture and the shadows are there.

**Optional, for speed**

- **Shaders.** Without a shader pack, each shader is compiled on the console the first time it is seen, and
  the picture stops for a moment. [docs/shader-pack.md](docs/shader-pack.md) explains how to make the whole
  game's pack from your own archives on a Windows PC (it uses Microsoft's `d3dcompiler_47`).
- **Pipelines.** The title writes down the ones it meets by itself, and has them ready from the next start on.
  [docs/pipelines-ahead.md](docs/pipelines-ahead.md) explains how to put a list of the whole game into the title.
- **Profile-guided build.** `GOWA_PGO=gen` makes an instrumented title. Play it, then run
  `scripts/ps5/pgo-fetch.py` and `scripts/ps5/pgo-merge.sh`, and build again with `GOWA_PGO=use
  GOWA_PGO_PROFILE=<the .profdata>`. The speeds above are from such a build.

## Controls

The DualSense is the PS3 controller, button for button. Two things differ:

| Button | What it does |
|---|---|
| **Touch pad click** | SELECT |
| **L1 + L2 + L3 + R1 + R2 + R3** together | Opens and closes the quick menu |

## Quick menu

The game pauses while the menu is open. **L1 / R1** changes the page, **up / down** picks a row,
**left / right** changes it. Your choices are kept in `/data/GOWA/settings.ini`.

| Page | Rows |
|---|---|
| **Display** | Internal resolution (HD, 2K, 4K; after a restart), VSync, Dynamic shadows |
| **Upscaling** | AMD FSR 3.1 (anti-aliasing), Upscaler (bilinear, FSR 1, FSR 3 frame generation 2x / 3x), Edge smoothing (SMAA) |
| **Frame rate** | Frame rate limit (none, 30, 40, 45, 60), FPS counter |
| **Image** | Sharpening, Colour vibrance, Anisotropic filtering, Depth of field, Motion blur, Ambient occlusion |
| **Game** | Vibration, Stick dead zone, Skip cutscenes, Trophy pop-ups |
| **Cheats** | God Mode, Health Regeneration, Infinite Magic, Infinite Rage, No Cooldown, Red Orbs x10, Unlock All (off again after a restart) |
| **Diagnostics** | Profiler, Performance log, Hitch log |
| **About** | Who made the port, and its version |

Frame generation needs a 120 Hz screen and a title built with `GOWA_PS5_HFR=1`.

## Trophies

The game's trophies unlock while you play. They can also appear in the PS5's own trophy list:
`scripts/trophies/trp2ucp.py` makes the set from your own game's `TROPHY.TRP`, and the title then adds it to
the profile you play with, and unlocks trophies there.

> [!WARNING]
> This writes to your profile's trophy files on the console. The set does not exist on Sony's servers.
> **Never go online or sync trophies with a console that has it.** Copy `/user/home/<user id>/trophy2` and
> `/user/trophy2` to a PC first. Build with `GOWA_PS5_TROPHY_SET=0`, or leave the set out, and the title
> never touches the list.

## Your files

| On the console | What |
|---|---|
| `/data/homebrew/PPSA98200` | the title |
| `/data/GOWA/game` | your disc's files |
| `/data/GOWA/gamedata` | your saves |
| `/data/GOWA/settings.ini` | the quick menu's choices |
| `/data/GOWA/env.txt` | switches read at the start, one `NAME=value` a line (see [ps3kit/docs/DIAGNOSTICS.md](ps3kit/docs/DIAGNOSTICS.md)) |
| `/data/GOWA/logs/gowa.log`, `/data/GOWA/crash.log` | the log of the last start; crashes |

## FAQ

**Can I have a ready-made build?** No. It would hold the game's own code in another form.

**Does it work with the European or a later version of the game?** The addresses are for the 1.00 program.
The build steps are written for the US disc, whose 1.00 program is converted to the European one.

**Is multiplayer in it?** The PS5 port is for the single-player game. The PC port has online play.

**The home screen says the title cannot start (0x80aa001a).** `eboot.bin` lost its execute permission. Send
the title with `ftp-deploy.py`, or run `scripts/ps5/ftp-chmod.py`.

**Will the PS4 port come back?** No. See its
[README](https://github.com/iHaiDeeZ/GoW-Ascension-PS4#why-it-was-abandoned) for the measurements.

## Good to know

- Tested on one console: a base PS5 on firmware 13.60, on a 60 Hz television. Nothing is known about other
  firmware versions or the PS5 Pro.
- Quick stops still happen when something is seen that no start has met before, and the heaviest scenes (3,000 draws a
  frame and more) are limited by the thread that turns the PS3's draw commands into Direct3D 12.
- [CHANGELOG.md](CHANGELOG.md) and [MANIFEST.md](MANIFEST.md) are the PC port's, from the release this work
  started from. The PC scripts and launcher are still here, but this tree is only built for the PS5;
  use the upstream project for a PC.
- The scripts in `scripts/ps5` that drive the console read its address from `GOWA_PS5_HOST`.

## Thanks

This port stands on the work of many people. Thank you to all of them.

**The game's port**

- **[BilalReloaded](https://github.com/bc160201983/GoW-Ascension-Recomp)** for the PC port that this one is built on, and for the quick menu's
  picture effects and cheats, the one-file pipeline cache and three picture fixes in version 01.12.
- **[otavix010](https://github.com/otavix010/gow-ascension-pc)** and **[arnaldolima1](https://github.com/arnaldolima1/gow-ascension-pc)**
  for gow-ascension-pc, whose native geometry routines parts of this port adapt.
- **[rigaz29](https://github.com/rigaz29/Ascension-R)**, [ESp3cter](https://github.com/ESp3cter) and [Xarishark](https://github.com/Xarishark) for Ascension-R and its native SPU routines.
- **ZEROx** and **illusion** for the RPCS3 patches of the game, and **[FelipePrado0](https://github.com/FelipePrado0/SpartanPort)** for the look of the
  PC launcher.

**ps3recomp, the recompiler and runtime underneath**

- **[Ned Heller (sp00nznet)](https://github.com/sp00nznet)**, who made [ps3recomp](https://github.com/sp00nznet/ps3recomp).
- Its contributors: [Caner Saka](https://github.com/canersaka), [Jonathan Del Corpo](https://github.com/JonathanDC64), [sagemono](https://github.com/sagemono), [Paulo Adriano Alves](https://github.com/pauloadrianoalves), [gnome41](https://github.com/gnome41), [Lucas Picoli](https://github.com/LucasPicoli), [slushiimusic](https://github.com/slushiimusic), [lilbeefaroni](https://github.com/lilbeefaroni), [tomspilman](https://github.com/tomspilman), [Filedownloader-tech](https://github.com/Filedownloader-tech), [gabryboy12-ai](https://github.com/gabryboy12-ai), [André Brum](https://github.com/andrebrumdev), [Kurtisone](https://github.com/Kurtisone), [undecuple](https://github.com/undecuple), [robbe1912](https://github.com/robbe1912), [tekulvw](https://github.com/tekulvw), [Noah Peterson](https://github.com/NoahBPeterson), [erikomis](https://github.com/erikomis), [deucebucket](https://github.com/deucebucket), [bojogon7](https://github.com/bojogon7).
  What each of them did is in [CONTRIBUTORS.md](ps3kit/CONTRIBUTORS.md).

**PlayStation 5**

- **[mihawk-99](https://github.com/mihawk-99/PS5_Vulkan)** for PS5_Vulkan and PS5_Mesa: the PS5's graphics driver.
- **[John Törnblom](https://github.com/john-tornblom)** for the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk), its ELF loader and its FTP server, and
  the people who work on them too: [EchoStretch](https://github.com/EchoStretch), [LightningMods](https://github.com/LightningMods), [Cryptogenic](https://github.com/Cryptogenic), [buzzer-re](https://github.com/buzzer-re), [illusionyy](https://github.com/illusionyy), [flatz](https://github.com/flatz), [Gezine](https://github.com/Gezine).
- **[drakmor](https://github.com/drakmor/ShadowMountPlus)** for ShadowMountPlus, and **[cptlamarca](https://github.com/cptlamarca/RecompTrophy)** for
  RecompTrophy, which showed that a homebrew title can have its own trophies.

**Graphics**

- **Mesa** and its RADV driver: [Dave Airlie](https://github.com/airlied), Bas Nieuwenhuizen, [Samuel Pitoiset](https://github.com/hakzsam) and everyone at Mesa.
- **WineHQ** for [vkd3d](https://gitlab.winehq.org/wine/vkd3d): Józef Kucia, Henri Verbeet, Conor McCarthy, Giovanni Mascellani, Francisco Casas and the
  rest of its authors.
- **AMD GPUOpen** for FidelityFX Super Resolution.
- **[Sword](https://github.com/Swordpdf)** for [FGNG](https://github.com/Swordpdf/ps5-fgng) (first called ps5-mvfg), which showed how well FSR 3 frame generation
  runs on a PS5. Its design notes helped this port's own: AMD's shaders run directly in Vulkan, and two generated frames for 40 to 120.
- **SMAA**: [Jorge Jimenez](https://github.com/iryoku), Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez.

**Knowledge, sound, video and text**

- **[RPCS3](https://github.com/RPCS3/rpcs3)**, the reference for how a PS3 behaves: [Nekotekina](https://github.com/Nekotekina), [kd-11](https://github.com/kd-11), [elad335](https://github.com/elad335), [Megamouse](https://github.com/Megamouse), [vlj](https://github.com/vlj), [RipleyTom](https://github.com/RipleyTom), [AniLeo](https://github.com/AniLeo), [DHrpcs3](https://github.com/DHrpcs3), [AlexAltea](https://github.com/AlexAltea)
  and all its contributors. The **PS3 Developer wiki** for the rest.
- **FFmpeg**, with Maxim Poliakovski and Benjamin Larsson for the ATRAC3 and ATRAC3+ decoders, and [Henrik Rydgård](https://github.com/hrydgard) and the
  **PPSSPP** project for the standalone version used here.
- [Sean Barrett](https://github.com/nothings) for the stb libraries, Sam Lantinga for SDL, Łukasz Dziedzic for the Lato font and Natanael Gama for Cinzel.
- The **LLVM** project for the compiler.

PS5 port by **[iHaiDeeZ](https://github.com/iHaiDeeZ)**.

## License and disclaimer

The port's own code is MIT ([LICENSE](LICENSE)). Other parts keep their own licences; they are listed in
[licenses/README.md](licenses/README.md). A title you build links GPL and LGPL parts, so those terms apply to
the built file as well.

God of War is a trademark of Sony Interactive Entertainment. This project is not affiliated with or endorsed
by Sony or Santa Monica Studio. It contains nothing from the game. Play games you own.
