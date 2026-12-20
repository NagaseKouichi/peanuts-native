# TUNIC (`0100DA801624E000`)

Update 1.0.3 (v196608) over the base game, SDK 14.3.0, NVN. Andrew Shouldice's game (published by Finji) on Unity 2020.3.36f1 IL2CPP with FMOD; modules `main`, `subsdk0` (the SDK's movie library) and `sdk`. The profile is nxnative's (`seedds/nxnative`, `dm/games/0100DA801624E000/`), where the game plays on the Mac; here it has no `.metallib` in `zip_store` and Android's frame-rate keys instead of `fps_target` ([Tested on Android](#tested-on-android), Frame rate). Only this update is registered.

## Status

- **Android (AYN Odin 2, 2026-12-06):** plays at 60 fps on Turnip T30 and on Qualcomm's driver 512.676, from a new save through the opening (the stick, the first save shrine, the first trip to the astral plane). Turnip: 12.0 minutes of play, p50 16.67 ms, 0.09 % dropped, and the same session left running to 147.7 minutes with no crash and a 2,000 MiB peak. Qualcomm: 5.7 minutes, p50 16.67 ms, 0.04 % dropped, with small dark specks on some surfaces ([Open](#open)). Game speed 1.00 at the 60, 45, 40 and 30 fps limits. Details in [Tested on Android](#tested-on-android).
- **Smoke route** ([`smoke.tsv`](smoke.tsv)): an empty save, A at frames 600 and 900 for New Game, then the opening fly-over to the fox on the beach (about 26 s in on the Odin 2, frame 2,354 by 40 s). Run on the Odin 2 with `DM_KEYS`, not by `scripts/regress.py`.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `sys_resource 0x1000000` | [`game.tsv`](game.tsv) | the NPDM declares 16 MB of system resource: virtual address memory |
| `mem_reserve 0x140000000`, `mem_alias 0x118000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000`, `stdalloc_cap 0x40000000` | `game.tsv` | main sets no heap and Unity maps its memory in the alias region. The hardware pool, with `StandardAllocator::Initialize(nullptr, 3.14 GB)` given 1 GB of address space (the Android log's `[mem] StandardAllocator::Initialize … 1.00 GB of address space, the profile's stdalloc_cap`) so Unity's own regions have room ([Memory](#memory)) |
| `depth_mode zero` | `game.tsv` | the game calls `nvnDeviceSetDepthMode` with near = 0 (the log's `depth mode near=0`) |
| `present_interval display`, `fps_limit 60` | `game.tsv` | 60 fps instead of the Switch's 30 ([Tested on Android](#tested-on-android), Frame rate) |
| `shader_groups /Data/=data` | `game.tsv` | every shader but the player's own is a Unity Shader object under `Data/` |

## Files

- RomFS: 10,553 files, 2.75 GB: Unity serialized files (`.assets` and their `.resS` / `.ress`), FMOD banks, and about 10,000 small files under `Data/GI`. The shaders are in 42 of them.

## Shaders

- **Current:** 35,753 shaders (17,845 vertex, 17,849 pixel, 56 compute, 3 geometry): 35,742 Unity Shader objects under `Data/`, read by `unityfs.py` with no change, and 11 GLSLC outputs in `main` (Unity's player's own). On Android all 35,753 translate and pass `spirv-val` (Vulkan 1.3); the library is 143.7 MB.

## Tested on Android

The test app with this profile only (`-PnxGames=0100DA801624E000`), the pack made on a Mac from the `.nup` of the base and the update; the build IDs are the `build` row's (`main` `0909b4ac…`, `subsdk0` `c781dd63…`, `sdk` `2aef2cff…`). Of what a readiness row could ask for, it needs shader draw parameters (17,845 vertex modules), geometry shaders (3 modules) and storage image write without format (1 module) (`dm/tools/library_caps.py` on the v196608 Android library, 35,753 modules); no module uses more than Vulkan's minimum shared memory. Both drivers pass the readiness check.

| Device | Driver | Result |
|---|---|---|
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; package 26.3.0-T30-1.4.359; driver version 0x6802063) | a fresh pipeline cache, from a save on the beach through the opening: picking up the stick, the first save shrine and the first trip to the astral plane. 12.0 minutes of play at 60 fps (frame time p50 16.67 ms, p95 window median 16.71 ms, worst 19.14 ms; slowest 374 ms at a load), 39 of 43,180 frames dropped (0.09 %), footprint 1,870 MiB typical. Then, in the same session, game speed at each frame limit (Game speed below), and the game left running by the save shrine, at the 30 fps limit for most of it: 147.7 minutes in all, 45 of 531,564 frames dropped (0.01 %), footprint 2,000 MiB peak, no crash |
| AYN Odin 2 | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000, 512.676) | a fresh pipeline cache, wandering the area past the first save shrine. 5.7 minutes at 60 fps (frame time p50 16.67 ms, p95 window median 16.99 ms, worst 17.55 ms; slowest 365 ms at the first load), 9 of 20,390 frames dropped (0.04 %), footprint 1,300 MiB peak, no crash. Small dark specks on the title screen and now and then on textures in play ([Open](#open)) |

Neither driver's runs have a `[RED]` line. The overlay is drawn by the present on both drivers. Input was the Odin 2's built-in controls; the touchscreen was not used. The player found the controls much more responsive at 60 fps than at the Switch's 30.

**Frame rate.** The game sets Unity's `QualitySettings.vSyncCount` to 2, which Unity hands to NVN as present interval 2 (the log's `present interval set by the game 2`), and steps by the time that really passed. With the game's own interval it ran at 30 fps on the Odin 2 (Turnip, 1.5 minutes: p50 33.33 ms); the host's present cap does not apply (`this main has neither a frame step nor an engine frame limit`). nxnative's profile reaches 60 with `fps_target 60`, through a Unity frame-rate writer the Android host does not have. Here `present_interval display` shows one frame a display tick whatever interval the game asks for, as for Monster Train 2, and `fps_limit 60` is the frame limit's default: 60 fps on Turnip and on Qualcomm's driver. The launcher's frame limits of 45, 40 and 30 were each applied (`main: frame limit 45 fps`, and so on) and keep the game's speed. Above 60 was not tried (the Odin 2's panel is 60 Hz).

**Game speed.** Measured on Turnip with an idle loop. The fox was left standing by the save shrine and the screen recorded (`screenrecord`): 60 s at the 60 fps limit, then 20 s each at 30, 45 and 40. The fox's idle breathing repeats every 90 frames at 60 fps, 1.500 s, and every 3.000 s as the next match. At the 45 limit its period measured 1.50 s, at 40 1.49 s, and at 30 1.48 to 1.49 s (the recording keeps 30 frames a second there, so a frame is 33 ms). Read as a 1.5-second loop in game time, game speed is 1.00 at every limit. The one assumption is that the loop is meant to last 1.5 s; a game running off speed would not land on a round period this exactly at four rates. The game has no clock to check it against. nxnative's Mac check agrees: the same 3 s of the stick end at the same place at 30 and 60.

## Builds

| Version | Display | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| `v196608` | `1.0.3` | `0909b4ac280d9d77ecd1fae840e4b295` | `c781dd63daf0ddcdb9975da50a198f93` | `2aef2cffb104ee7c9e212fd2f4c731e9` |

The base game (`v0`) is not listed: the update is the package build. Every Android run above used this build (the build IDs in the logs).

## Memory

- The peak footprint was 2,000 MiB (Turnip, the 147.7-minute session) and 1,300 MiB (Qualcomm's driver, 5.7 minutes) on the 11.0 GiB Odin 2.
- The alias region was mapped up to +4.26 GB of its 4.38 GB about 9.5 minutes into the Turnip session and no further in the remaining 2 hours 20 minutes; nxnative's heap check on the Mac reached the same +4.26 GB.

## Fast Prepare

[`shader_files.tsv`](shader_files.tsv) names the 42 of 10,553 RomFS files that hold shaders. On a Mac, a full split of 1.0.3 (with `DM_SPLIT_FILES`) and a targeted one (`DM_SPLIT_TARGETED=1`) both took about 10.5 s, found the same 35,753 shaders and wrote the same `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv`, byte for byte, and they are the profile's.

## Open

- **Dark specks on Qualcomm's driver.** On the Odin 2's Qualcomm 512.676, small dark specks a few pixels across show over the title screen's sky, and now and then on textures in play; Turnip on the same phone draws the title clean. Push descriptors off (`DM_VK_PUSH_DESC=0`) leaves them, and `DM_VK_NANSCAN=1` on the title finds no NaN or infinite texel in any float target. The cause is not known.
- **The opening fly-over** (New Game, the camera high over the island) looked blocky and dark in its distant terrain on Turnip's first run, with a cold pipeline cache; not compared with the Switch, and not rechecked with a warm cache.
- **Android, not checked.** The game past the early areas; the base game without the update; Turnip or Qualcomm's driver on any other device; phones with less than 11.0 GiB `totalMem`; frame limits above 60; a run killed by Android and resumed; the touchscreen and remapped controls; the other languages.
- Mac and iPhone: not built or run from this profile in Peanuts.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
