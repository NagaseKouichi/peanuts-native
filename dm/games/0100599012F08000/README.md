# Steven Universe: Unleash the Light (`0100599012F08000`)

Update v131072 over the base game (the NACP's display version is 4.0.2), SDK 14.3.0. **Unity 2020.3.35f1** (IL2CPP), rendering with **NVN**, FMOD for sound. Modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`.

## Status

Written from a survey of the game files on macOS (Apple silicon) with `dm/games/profile_guess.py`, then played on an AYN Thor. The Metal toolchain was not installed, so the heap check did not run: the address block's keys are the survey's guess, the pool was measured on the device ([Memory](#memory)).

- **Boots and plays on Android** (AYN Thor, Adreno 740, Android 13; Turnip only, a custom build: PurpleVK 26.3.0-devel `git-62ac221a33`, driver ID 18; the system driver was not run; 2026-12-06, one run). The log reaches the frame loop with the firmware's shared fonts and `PN_BUILD_ID` from the library; 0 `[RED]` lines besides the expected stubs. Median 59.4 fps (59.1–61.4 over 20 readings), frame time p50 16.8 ms and p95 18.7 ms; footprint up to 1.36 GB, GPU memory up to 683 MB. What was played on screen is not written here yet.
- **Resolved: a crash loading after a save with the survey's 3.2 GB pool.** `CRASH sig=11 addr=0xffffe0 pc=main+0x7fe86c lr=main+0x7fe860` on the guest thread `Loading.PreloadManager`, twice: at 315 s after a save, and at 13 s loading that save again. The alias region had run out of address space ([Memory](#memory)). With `app_pool` 2 GB the same save loads, and a run of more than 6 minutes with three saves had no crash, 0 `[RED]` lines, median 60.0 fps (58.9–60.2 over 25 readings), frame time p50 16.7 ms and p95 18.4 ms, 14 of 21,588 frames dropped.
- **Turnip 27.0.0-R2** (AYN Thor, Adreno 740, Android 13; StevenMXZ's release v39, `Mesa 27.0.0-devel (git-2648b2059f)`, the build `KnownDrivers` names as clean; 2026-12-06, 12 minutes of play from an empty pipeline cache, a battle at the end): no crash, 0 `[RED]` lines besides the expected stubs, median 60.0 fps over 49 readings (the lowest, 53.8 and 56.6, in the first 16 s while the empty cache filled), frame time p50 16.67 ms and p95 at most 16.79 ms, 27 of 43,190 frames dropped; StandardAllocator 1.94 GB, alias region up to +3.50 GB, mapped up to 1.27 GB of the 2 GB pool, no refusal; footprint up to 1.49 GB, GPU memory up to 798 MB. The picture drew right throughout, by the end screenshot and the owner's play.
- **Qualcomm's driver** (AYN Thor, Adreno 740, driver build `69e13475cb`, 2026-12-06, 12 minutes of play): no crash, median 60.0 fps (59.8–60.2 over 48 readings), frame time p50 16.67 ms and p95 at most 17.02 ms, 26 of 43,188 frames dropped; StandardAllocator 1.94 GB, alias region up to +3.75 GB, mapped up to 1.25 GB, no refusal. **Open: the picture is corrupted** in the overworld: speckled, blocky noise on the characters (the party mostly cyan blocks, the "GO!" text garbled) and patches across the ground, in the game's own frame (a game-frame capture shows it too), while large shapes and the interface draw right. No `[RED]` line, no failed pipeline. Turnip draws the same game cleanly in every run. Not investigated: it may be one of the Qualcomm-only cases of [peanuts-docs/agents/symptoms.md](../../../peanuts-docs/agents/symptoms.md) (for example deferred uniform updates, `DM_VK_UB_DEFER`).
- **Frame rate:** display pacing (FPS-METHODS.md method A), caps 30, 60, 90 and 120, default 60 ([Frame rate](#frame-rate)). Measured on the Thor (Turnip, the custom PurpleVK build), three windows of each cap set live over adb: 60 fps median frame time 16.68 ms, p95 at most 16.93 ms, slowest 31.4 ms (one frame); 30 fps median 33.17–33.35 ms, p95 at most 33.60 ms, slowest 36.6 ms. Turnip 27.0.0-R2 on the 120 Hz panel: 90 fps median 11.11 ms, p95 at most 11.15 ms; 120 fps median 8.41–8.42 ms, p95 at most 8.49 ms, 118.8–118.9 fps delivered. Game speed at 30, 90 and 120: normal, by the owner's eye on the device.

## Tested on

| Device | Driver | Pool | Result |
|---|---|---|---|
| AYN Thor (Adreno 740), Android 13 | Turnip, PurpleVK 26.3.0-devel (custom) | 3.2 GB (survey) | plays at 60 fps; crash at 315 s, again at 13 s loading the save (alias region full) |
| AYN Thor (Adreno 740), Android 13 | Turnip, PurpleVK 26.3.0-devel (custom) | 2 GB | the save loads; more than 6 minutes, three saves, 60 fps, no crash (the log was still running when read) |
| AYN Thor (Adreno 740), Android 13 | Turnip 27.0.0-R2 (`git-2648b2059f`) | 2 GB | 12 minutes, 60 fps, no crash, picture right |
| AYN Thor (Adreno 740), Android 13 | Qualcomm's driver, build `69e13475cb` | 2 GB | 12 minutes, 60 fps, no crash; speckled, blocky texture corruption on characters and ground |

## Builds

| Build | Display version | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| v131072 (package) | 4.0.2 | `79fe75bf…` | `c781dd63…` | `2aef2cff…` |

The base game alone (v0) is not listed: its build IDs were not surveyed.

## What was found

- **A sibling profile.** Chained Echoes (`0100C510166F0000`) has the same Unity minor (2020.3.36f1), the same SDK (14.3.0) and byte for byte the same `subsdk0` (`c781dd63…`) and `sdk` (`2aef2cff…`) build IDs. Its note is the reference for what is guessed here.
- **NPDM.** 64-bit, 16 MB of system resource, so the game has virtual address memory. `main` sets a heap.
- **Network.** `nn::friends` (75 imports), `nn::socket` and the other services every Unity player imports; the game has no online mode.
- **NRO.** `main` imports `nn::ro`, but the RomFS has no `.nro` and no `.nrr` file.
- **RomFS.** 280 files, 1.04 GB: 115 UnityFS bundles in `Data/StreamingAssets` (0.92 GB, each with a `.manifest`), the player's files in `Data/`, five FMOD banks.

## Shaders

- `shaders: 4231 (compute 56, geometry 1, pixel 2089, vertex 2085); sources data 4220, main 11`, 2,087 variation pairs. The 11 from `main` are the Unity player's own GLSLC outputs. No `[RED]` line.
- **Targeted split** (`shader_files.tsv`, from a full split with `DM_SPLIT_FILES`): 72 of the 280 RomFS files (521 of 1,063 MiB: 63 bundles in `Data/StreamingAssets/AssetBundles/Switch`, 7 files in `Data`, 2 in `Data/Resources`). `DM_SPLIT_TARGETED=1` into a separate folder: `targeted split: its tables are the profile's, byte for byte`, and its four tables and package are the same as the full split's. On an M-series Mac with the files in the disk cache both take about 3.5 s (full 3.3 s, targeted 3.6 s), so the gain is in what a phone reads, not measured there.

## Smoke route

`smoke.tsv`: a fresh save goes into the opening cutscene by itself and waits on Blue Diamond's first line. Measured on the Thor (Turnip 27.0.0-R2, an empty save folder through `DM_SAVE`, 2026-12-06): frame 618 at 11.8 s, then a steady 60 fps (frame 2400 near 41.5 s); the route asks for 2400 by 60 s. A pressed every 2 s from frame 600 (`DM_KEYS=f600:A*30/120`) did not move the dialogue on, so the route has no presses. Not run on the Mac host the harness uses.

## Frame rate

- **The game asks for 60 fps itself** (present interval 1: `present interval set by the game 1`). Without frame-rate rows the launcher offered Game owned only, and `present cap 60 fps not applied: this main has neither a frame step nor an engine frame limit the host writes`.
- **Rows:** `present_interval display`, `fps_limit 60`, `fps_modes 30,60,90,120`, `fps_limit_max 120`. The host's frame limiter waits before each present (`main: frame limit 30 fps`), which is right only for a game that steps by elapsed time. Android offers 90 and 120 only where the display has that refresh rate.
- **The Thor's panel runs at 120 Hz** for a profile that allows it: the top screen has 60 and 120 Hz modes (`dumpsys display`, 1080x1920), and the log measured `refresh 8.415 ms (118.83 Hz)`. With caps of 60 at most the window stayed at 60 Hz.
- **Timing:** the owner played at 30, 90 and 120 and saw the game at normal speed each time. A scripted walk test (the stick held 3 s and 1.5 s at each cap, screenshots before and after) could not measure it: the game moves the party along rails between rooms, so every walk long enough to register crossed a room change, and pushes of 0.5 s did not move the party at all.
- **90 and 120** (Turnip 27.0.0-R2, 2026-12-06, caps set live in one session, the panel at 118.8 Hz): 120 fps, 24 windows of 300 frames: p50 8.41–8.42 ms, p95 at most 8.49 ms, max 20.3 ms, 118.8–118.9 fps; the GPU busy about 2.8 ms of the 8.4 ms frame. 90 fps, 18 windows: p50 11.11 ms, p95 at most 11.15 ms, one frame of 43.3 ms, 90.0 fps. With the panel at 120 Hz the 60 cap shows each frame for two refreshes: p50 16.83 ms, p95 at most 16.87 ms.
- **Frame times** (live control `stats` and the log's `[nvn] timing` windows of 300 frames, three windows of each cap): 60 fps p50 16.68 ms, p95 at most 16.93 ms, max 31.4 ms; 30 fps p50 33.17–33.35 ms, p95 at most 33.60 ms, max 36.6 ms. The presented rate held at 60.0 and 30.0.

## Memory

| Key | Value | Where it comes from |
|---|---|---|
| `mem_reserve`, `mem_alias`, `mem_stack`, `sys_resource` | 5 GB block, 16 MB | the survey's guess (`profile_guess.py`'s rule for a game with a system resource), as Chained Echoes' |
| `app_pool` | `0x80000000` (2 GB) | as Chained Echoes; measured below |

- **Resolved: the alias region full at the survey's 3.2 GB pool.** `nninitStartup` hands the pool to StandardAllocator as one address region (`[mem] address region 3.14 GB at alias +0.06 GB, returning to main+0x30d750`), and Unity's own regions take the rest of the 4.38 GB alias region. Within 30 s it was used up to +4.25 GB, while the pool itself never had more than 1.00 GB mapped and no `MapPhysicalMemory` was refused. At 315 s a new Unity region found no address space and Unity wrote at NULL + 16 MB − 0x20 (`addr=0xffffe0`), the symptom of [Size-class alignment doubles Unity's regions](../../../peanuts-docs/reference/memory.md#size-class-alignment-doubles-unitys-regions). The SDK-wide node-area and alignment rules already apply to this `sdk` build (the rewrite log matches both). - **Measured with 2 GB** (AYN Thor, more than 6 minutes, three saves): StandardAllocator's region 1.94 GB, mapped up to 1.26 GB of the 2.00 GB pool with no refusal, the alias region used up to +3.76 GB of 4.38 GB (0.62 GB left), footprint up to 1.50 GB, GPU memory up to 759 MB.

## Open

- The picture corruption on Qualcomm's driver (Status).
- Frame rate: a measured game-speed check at 30 (10 game seconds in 10 s, from an idle animation or a timer), beyond the owner's observation.
- The first-launch seed: the pipeline keys of the Turnip 27.0.0-R2 and Qualcomm runs (each from an empty cache) go with the pull request; the seed is built when the game lands.
- Companion: none in eden-duo-companions.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
