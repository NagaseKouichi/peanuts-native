# Steven Universe: Save the Light (`010008C00B2F2000`)

Update v131072 over the base game (the NACP's display version is 1.0.2), SDK 4.5.0. **Unity 2017.4.1f1** (IL2CPP), rendering with **NVN**, FMOD for sound. Modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`.

## Status

Written from a survey of the game files on macOS (Apple silicon) with `dm/games/profile_guess.py`, then played on an AYN Thor. The Metal toolchain was not installed, so the build stopped before its rewrite and `mem_used` was worked out after packing ([Memory](#memory)); the address block's keys are the survey's guess, as in the other Unity 2017.4 profiles.

- **Boots and plays on Android** (AYN Thor, Adreno 740, Android 13; Turnip 27.0.0-R2, `Mesa 27.0.0-devel (git-2648b2059f)`; Qualcomm's driver not run yet; 2026-12-06, one run of 3 minutes from an empty pipeline cache, in Steven's house). `[mem] heap 3.12 GB (heap region 3.25 GB)`: the heap request with `mem_used` 92 MB goes through. No crash, 0 `[RED]` lines besides the expected stubs, 0 failed pipelines (118 graphics + 14 compute), median 60.0 fps (13 readings, 58.9–63.2), frame time p50 16.68 ms and p95 at most 19.58 ms, 13 of 11,088 frames dropped; footprint up to 2.30 GB, GPU memory up to 1.19 GB. The picture drew right (a screenshot in Steven's house). The game asks for present interval 1 (60 fps).
- **12 minutes on Turnip 27.0.0-R2** (the same phone and driver, 2026-12-06, from an empty pipeline cache; Steven's house to a battle in Beach City and its level-up): no crash, 0 `[RED]` lines besides the expected stubs, 0 failed pipelines (148 graphics + 14 compute), median 60.0 fps over 49 readings (the lowest, 31.7, the second reading, while the empty cache filled), frame time p50 16.67 ms and p95 at most 19.3 ms, 30 of 43,486 frames dropped; footprint up to 2.32 GB, GPU memory up to 1.43 GB. One frame of 876 ms at 562 s, at the level-up after a battle: the game's main thread (748 ms) and a worker (624 ms) busy, the GPU idle, no new pipeline or texture upload.

- **Qualcomm's driver** (the same phone, driver build `69e13475cb`, 2026-12-06, 12 minutes from an empty pipeline cache, ending in a battle on the boardwalk): no crash, 0 `[RED]` lines besides the expected stubs, 0 failed pipelines, median 60.0 fps over 49 readings (lowest 41), frame time p50 16.67 ms and p95 at most 18.7 ms, 83 of 43,488 frames dropped; footprint up to 1.82 GB, GPU memory up to 1.45 GB. The picture drew right by the screenshots (Steven Universe: Unleash the Light shows texture corruption on this driver; this game did not). **Battle input, not a fault:** in that run the owner once could pick a party member with A but then neither the stick nor A chose the highlighted target. It followed an A press sent through the live control file during the battle, which opened the item menu; in a second run on the same driver the owner played the same battle and its target selection worked.
- **Frame rate:** display pacing (FPS-METHODS.md method A), caps 30, 60, 90 and 120, default 60 ([Frame rate](#frame-rate)). Turnip 27.0.0-R2, caps set live: 60 fps median frame time 16.67 ms, p95 at most 16.69 ms; 30 fps median 33.34–33.35 ms, p95 at most 33.60 ms; 90 fps median 11.11 ms, p95 at most 11.14 ms; 120 fps median 8.42–8.94 ms, p95 up to 11.8 ms, 108–116 fps delivered (a ceiling). Game speed at 30, 90 and 120: normal, by the owner's eye on the device.

## Tested on

| Device | Driver | Result |
|---|---|---|
| AYN Thor (Adreno 740), Android 13 | Turnip 27.0.0-R2 (`git-2648b2059f`) | boots; 3 minutes, 60 fps, no crash, picture right |
| AYN Thor (Adreno 740), Android 13 | Turnip 27.0.0-R2 (`git-2648b2059f`) | 12 minutes, 60 fps, no crash, picture right; one 876 ms hitch at a level-up |
| AYN Thor (Adreno 740), Android 13 | Qualcomm's driver, build `69e13475cb` | 12 minutes, 60 fps, no crash, picture right; battle target selection stopped responding once (open) |

## Builds

| Build | Display version | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| v131072 (package) | 1.0.2 | `2d253b5a…` | `73f98f5f…` | `d9554752…` |

The base game alone (v0) is not listed: its build IDs were not surveyed.

## What was found

- **The oldest Unity of any profile so far.** 2017.4.1f1; the other 2017.4 profiles are 2017.4.7f1 (Broforce), 2017.4.9f1 (Cuphead), 2017.4.17f1 (AI: THE SOMNIUM FILES) and 2017.4.28f1 (Return of the Obra Dinn, Blasphemous). `unityfs.py` reads its Shader objects with no new layout.
- **The first Unity profile on SDK 4.5.0.** Other engines on 4.5.0 run (Ōkami HD, DARK SOULS: REMASTERED, Mega Man 11).
- **NPDM.** 64-bit, no system resource, so no virtual address memory: Unity sets a heap of the application pool − used memory, as in the other Unity 2017.4 profiles.
- **Engine markers.** The survey lists Unreal markers in `main` beside Unity and FMOD; nothing else of Unreal was seen.
- **RomFS.** 144 files, 2.36 GB, all under `Data/`: `.assets` and `.resource` files, 29 FMOD banks, three `.mp4` movies.

## Shaders

- `shaders: 2600 (compute 14, geometry 2, pixel 1253, vertex 1331); sources data 2596, main 4`. No `[RED]` line.
- `shader_pairs.tsv` has 2 pairs and `pso_pairs.tsv` 1,333 rows: before Unity 2019.3 each blob entry holds one stage, so the pass pairs go to the supplemental table ([Legacy Unity stages lose their pass partners](../../../peanuts-docs/reference/shaders.md#legacy-unity-stages-lose-their-pass-partners)), as in the other Unity 2017.4 profiles.
- **Targeted split** (`shader_files.tsv`, from a full split with `DM_SPLIT_FILES`): 27 of the 144 RomFS files (341 of 2,420 MiB). `DM_SPLIT_TARGETED=1` into a separate folder: `targeted split: its tables are the profile's, byte for byte`, and its four tables and package are the same as the full split's. On an M-series Mac: full 6.5 s, targeted 2.4 s.

## Smoke route

`smoke.tsv`: a fresh save plays the intro story (about 15–60 s, with its Skip prompt), then puts Steven in his house with the first dialogue (about 90 s); A every 2 s from frame 600 (`DM_KEYS=f600:A*30/120`) steps through that dialogue. Measured on the Thor (Turnip 27.0.0-R2, an empty save folder through `DM_SAVE`, 2026-12-06): frame 3523 at 60.9 s and 5155 at 88.2 s, a steady 60 fps; the route asks for 4800 by 100 s. No crash, footprint up to 1.93 GB. Not run on the Mac host the harness uses.

## Frame rate

- **The game asks for 60 fps itself** (present interval 1: `present interval set by the game 1`).
- **Rows:** `present_interval display`, `fps_limit 60`, `fps_modes 30,60,90,120`, `fps_limit_max 120`. The host's frame limiter waits before each present (`main: frame limit 30 fps`), right only for a game that steps by elapsed time. Android offers 90 and 120 only where the display has that refresh rate.
- **The Thor's panel runs at 120 Hz** for a profile that allows it: the top screen has 60 and 120 Hz modes (`dumpsys display`: ids 1 and 2, 1080x1920), and the log measured `refresh 8.418 ms (118.79 Hz)` for the whole run. Earlier profiles that capped at 60 kept it at 60.
- **Timing:** the owner watched the game at 30, 90 and 120 and saw it at normal speed each time. No timed check (10 game seconds in 10 s).
- **Frame times** (Turnip 27.0.0-R2, 2026-12-06, caps set live over adb, the log's `[nvn] timing` windows of 300 frames): 60 fps, 15 windows: p50 16.67 ms, p95 at most 16.69 ms, max 36.5 ms; 30 fps, 6 windows: p50 33.34–33.35 ms, p95 at most 33.60 ms. The presented rate held at 60.0 and 30.0 (live `stats`).
- **90 and 120** (Turnip 27.0.0-R2, 2026-12-06, caps set live in one session, the panel at 118.8 Hz): 90 fps, 18 windows: p50 11.11 ms, p95 at most 11.14 ms, 90.0 fps presented. 120 fps, 23 windows: p50 8.42–8.94 ms, p95 8.44–11.76 ms, 108.0–116.4 fps over four readings (108.2 by live `stats`). At 120 the GPU is busy about 5.6 ms of the 8.4 ms frame; the frames that miss a refresh are the game's own code, so 120 is a ceiling, not a held rate. With the panel at 120 Hz the 60 cap shows each frame for two refreshes: p50 16.83 ms, p95 16.86 ms.
- **Hitches** of 0.3–0.9 s at both caps (at 30: 829 ms and 356 ms; at 60: 876 ms at a level-up) are the game's own work: its main thread and a worker busy, the GPU idle, no new pipeline or texture upload.

## Memory

| Key | Value | Where it comes from |
|---|---|---|
| `mem_reserve`, `mem_alias`, `mem_stack`, `app_pool`, `sys_resource` | 4 GB block, 3.2 GB pool, no system resource | the survey's guess; the same values as Cuphead, Broforce, Return of the Obra Dinn and Blasphemous |
| `mem_used` | `0x5c00000` (92 MB) | the rewritten `main`, `subsdk0` and `sdk` come to 90.7 MB; `profile_guess.mem_used` (the image rounded to 2 MB, plus 4 MB), as Cuphead's 84 MB for its 80 MB |

## Open

- Frame rate: a timed game-speed check at 30 (10 game seconds in 10 s), beyond the owner's observation.
- The first-launch seed: the pipeline keys of the Turnip 27.0.0-R2 and Qualcomm runs (each from an empty cache) go with the pull request; the seed is built when the game lands.
- Companion: none in eden-duo-companions.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
