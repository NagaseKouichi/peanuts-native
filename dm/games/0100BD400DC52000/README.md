# Spiritfarer (`0100BD400DC52000`)

Update v917504 over the base game, SDK 13. Thunder Lotus Games' Unity 2020.3.26f1 (IL2CPP) on NVN; the base game (v0) was Unity 2019.4.1f1 on SDK 10. Modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`.

## Status

Plays on a Retroid Pocket G2 on Turnip 27.0.0-R2 and on Qualcomm's driver at the game's 60 fps, with the sound, the music and the pictures as they should be: 10 minutes of play on each driver and a soak of about 30 minutes on each, no crash and the memory flat ([Tested on](#tested-on)). Every step of Prepare passes on `dev`'s tools ([Files and shaders](#files-and-shaders)). Without `address_space 39` the first loading screen never ends ([Memory](#memory)).

## Tested on

- 2026-12-07, Retroid Pocket G2 (Snapdragon G2 Gen 2, Adreno 735, Android 15, 8 GB), test app `dev.nxnative.android.peanutsspirit` built from this branch on `dev` `52d36eb0` with this profile, its pack of 9,677 shaders and 10,461 modules, build ID `29c0c446…` in the log, 1920×1080, the profile's `present_interval display`:

  | Driver | Run | Frames / time | Frame time p50 / p95 (median of the 300-frame windows) | Memory | Result |
  |---|---|---|---|---|---|
  | Turnip 27.0.0-R2 (Mesa 27.0.0-devel `2648b2059f`) | play from a new game | 37,784 / 10.6 min (60.0 fps median, 59.8 to 61.5) | 16.66 / 19.31 ms (worst window 25.24) | footprint 2,024 MiB median, 2,696 MiB at most; the alias region mapped up to +6.01 GB, 2.25 GB mapped at most | no shader missing, no `[RED]` line but the Android stubs; 10 frames over 100 ms, loads (the longest 1.09 s, the first load at 11.9 s); 25 frames dropped |
- 2026-12-08, the same device and app (this branch on `dev` `52d36eb0`, no change since; the command encoder on, without #2259), from a save at the second island. Memory is the PSS of the `:game` process from `dumpsys meminfo`, sampled every minute; footprint is the log's:

  | Driver | Run | Frames / time | 5 s windows at 59.5 fps or more | Frame time p50 / p95 (median of the windows) | Memory | Result |
  |---|---|---|---|---|---|---|
  | Qualcomm `ae801e1e7c` (01/03/25) | 10.5 min of play (sailing, islands, talks, loads), then 31 min standing | 150,825 / 42.0 min | 511 of 517 (mean 59.9 fps) | 16.67 / 18.81 ms (worst window 21.90) | PSS 2.18 to 2.96 GB (the most at the first island, then 2.25 GB flat for 30 min); footprint 1,199 MiB median, 1,370 MiB at most | no crash, no shader missing, 0 audio underruns, thermal status 0; GPU busy p90 at most 8.2 ms; 13 frames over 100 ms (loads, the longest 1.10 s), 19 dropped |
  | Turnip 27.0.0-R2 | the trip to the second island, then 32 min standing | 157,019 / 43.7 min | 538 of 544 (mean 59.9 fps) | 16.66 / 18.99 ms (worst window 26.76) | PSS 2.80 to 2.83 GB over the 31 samples standing; footprint 2,060 MiB median, 2,728 MiB at most | no crash, no shader missing, 0 audio underruns, thermal status 0; GPU busy p90 at most 10.5 ms; 11 frames over 100 ms (loads, the longest 1.21 s), 26 dropped |

  The smoke route (`smoke.tsv`) passed 3 of 3 runs on Turnip 27.0.0-R2 with `device_smoke.py` (2026-12-07); it does not run on Qualcomm's driver, where the app's control door refuses Play with "Turnip recommended" (the dialog a player passes with "Play anyway").

## Builds

| Version | Display | `main` build ID | `subsdk0` build ID | `sdk` build ID |
|---|---|---|---|---|
| v917504 (update) | 1.14 | `29c0c44668ee12df906c92f0ff3be579` | `a8cb97803f7f442a3b6cce1c7cd4ee4a` | `357efc198e728cb5d55265aff304f03c` |

## Files and shaders

- RomFS (update over the base): Unity's `Data/` folder (`globalgamemanagers`, `level*`, `sharedassets*`, `StreamingAssets`, `Managed/Metadata/global-metadata.dat` for IL2CPP).
- `shader_split.py` on `dev`: 9,677 shaders (4,812 pixel, 4,808 vertex, 56 compute, 1 geometry): 9,666 from the Unity assets, 11 GLSLC outputs of Unity's player in `main`; no file left unread. `shader_files.tsv`: the 39 files that hold them. Full split 7 s, targeted split 2 s (x86-64 Linux, WSL2); the four tables of the two are the same, byte for byte, and the profile's.
- The library builds from them on `dev`: 10,461 modules (9,677 base, 784 `uint` variants), every one valid for `spirv-val --target-env vulkan1.3`.
- Unity Post Processing v1's LUT generator that Outer Wilds needs a fix for (#2141, pixel shader `1336ea8a75a3b653`) is not among them.

## Memory

- The memory keys are `profile_guess.py`'s: the NPDM declares 16 MB of system resource. `mem_stack` and `app_pool` are left at the defaults, which are their values.
- **`address_space 39`.** The update's NPDM, as the base game's, declares a 39-bit address space (type 3, META flags `0x37`), so the profile states it, and the alias region is the Switch's 64 GB. With the 4.38 GB region (the profile without the row), the first loading screen never ended, on Turnip and on Qualcomm's driver, three runs out of three: StandardAllocator's 3.2 GB region left Unity's own blocks too little, a block came back null at +4.26 GB, and the thread `Loading.PreloadManager` wrote at NULL + 0x1fffe0 (`main+0x8730b8`) or stopped. It is the case of SPY×ANYA: Operation Memories (Unity 2020.3, [Sizing the pool and alias region for virtual address memory](../../../peanuts-docs/reference/memory.md#sizing-the-pool-and-alias-region-for-virtual-address-memory)). With the row, the 10-minute run reached +6.01 GB of address space with at most 2.25 GB mapped, within the 3.21 GB application pool.

## Open

- Longer play (past the first islands) on both drivers.
- The app's own import and Prepare of the two NSPs (the runs used a pack made on a PC from the same tree).
- The game's frame rate (its quality settings and `Time.fixedDeltaTime`), before any cap other than its own is offered.
