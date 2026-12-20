# Inscryption (`010027F017B12000`)

Update 1.41.2 (v196608) over the base game, SDK 14.3.0, NVN. Unity 2019.4.39f1 (IL2CPP), with FMOD; modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`. It was made from the survey with `dm/games/profile_guess.py`, with no Mac build. Only this update is registered. `subsdk0` and `sdk` are the same builds as PICROSS S9's ([`010021A0197BA000`](../010021A0197BA000/README.md)), another Unity 2019.4 game on SDK 14.3.0.

Run on Android only from this profile ([Tested on Android](#tested-on-android)).

## Status

- **Android (AYN Odin 2, 2026-12-03):** plays at 30 fps (the game's own interval 2) on Qualcomm's driver 512.676 and on Turnip T30, from a new save through the opening, the first card battles and across the map. Qualcomm: about 22 minutes, p50 33.33 ms, 0.01 % dropped, 1,948 MiB peak; Turnip: about 20 minutes, p50 33.33 ms, 0.01 % dropped, 2,503 MiB peak. No crash, no `[RED]` line. Game speed 1.00. On 2026-12-09 (a newer test app): Turnip 27.0.0-R2 17.6 minutes played and a 30-minute idle soak, 30 fps, footprint flat at about 2.5 GB, no audio underrun. Details in [Tested on Android](#tested-on-android).
- **Smoke route** ([`smoke.tsv`](smoke.tsv)): an empty save, "press any button", Continue (a first start has New Game locked) and Leshy's first lines into the first card battle. Run on the Odin 2 (Turnip T30) with `peanuts/scripts/device_smoke.py`: PASS.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x140000000`, `mem_alias 0x118000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | [`game.tsv`](game.tsv) | the survey's guess: the NPDM declares virtual address memory and `main` sets a heap. The guess held: the address region reached 3.51 GB of the 4.38 GB alias region (the Android log's `[mem] alias region mapped up to +3.51 GB`) |
| `sys_resource 0x1000000` | `game.tsv` | the NPDM declares 16 MB of system resource |
| `shader_groups /Data/=data` | `game.tsv` | every shader is a Unity Shader object in the UnityFS data under `Data/` |

## Files

- RomFS: 111 files, 3.09 GB; the shaders are in 6 of them (Addressables bundles under `Data/StreamingAssets/aa/Switch/`, `resources.assets`, `sharedassets0.assets` and Unity's built-in resources).

## Shaders

- **Current:** 74,397 shaders (39,194 vertex, 35,121 pixel, 58 compute, 24 geometry) from the UnityFS data, read by `unityfs.py` with no change, plus 11 GLSLC outputs in `main` (Unity's player's own). On Android all 74,397 translate and pass `spirv-val` (Vulkan 1.3); the library is 320.6 MB.

## Tested on Android

The test app with this profile only (`-PnxGames=010027F017B12000`), the pack made on a Mac from the `.nup` of the base and the update; the build IDs are the `build` row's (`main` `036a768c…`, `subsdk0` `c781dd63…`, `sdk` `2aef2cff…`). Of what a readiness row could ask for, it needs shader draw parameters (39,194 vertex modules), geometry shaders (24 modules) and storage image write without format (28 modules) (`dm/tools/library_caps.py` on the v196608 Android library, 74,397 modules); no module uses more than Vulkan's minimum shared memory.

| Device | Driver | Readiness | Result |
|---|---|---|---|
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000, 512.676) | passes | a new save: the opening, the first and second card battles, the map and the first items. About 22 minutes, 30 fps median (frame time p50 33.33 ms, p95 window median 34.03 ms, worst 34.52 ms; slowest 609 ms at the first load), 5 of 40,188 frames dropped (0.01 %), footprint 1,895 MiB typical and 1,948 MiB peak, no crash |
| AYN Odin 2 | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; package 26.3.0-T30-1.4.359; driver version 0x6802063) | passes | from that save on, a fresh pipeline cache: further across the map, more battles, sacrificing creatures and their effects. About 20 minutes, 30 fps median (frame time p50 33.33 ms, p95 window median 33.76 ms, worst 34.21 ms; slowest 524 ms at the first load, the only fps report under 29.6 being 21.0 during that load), 4 of 36,586 frames dropped (0.01 %), footprint 2,486 MiB typical and 2,503 MiB peak, no crash |

2026-12-09, the test app built from `dev` `e9f46a1a` with this profile (`peanuts-native-0.1.11-dev`). The times are real time (the game runs at 30 fps):

| Device | Driver | Readiness | Result |
|---|---|---|---|
| AYN Odin 2 | Turnip 27.0.0-R2 (Mesa 27.0.0-devel git-2648b2059f, driver version `0x6863063`) | passes | an empty save, played by hand: several card battles. 17.6 minutes, 30 fps median (frame time p50 33.33 ms, p95 window median 34.13 ms, worst 34.72 ms; slowest 546 and 245 ms, both at loads), 5 of 31,486 frames dropped (0.02 %), footprint 2,517 MiB typical and 2,553 MiB peak, no audio underrun, no crash |
| AYN Odin 2 | Turnip 27.0.0-R2 (Mesa 27.0.0-devel git-2648b2059f, driver version `0x6863063`) | passes | soak, not played: an empty save, the smoke route, then no input at the first card battle. 30 minutes, 30 fps (p50 33.33 ms, p95 window median 34.03 ms, worst 34.49 ms), 4 of 53,986 frames dropped, footprint 2,488 to 2,513 MiB (flat), 0 underruns in 319 audio summaries, no crash |

None of the runs have a `[RED]` line. The overlay is drawn by the present on both drivers. Input was the Odin 2's built-in controls; the touchscreen was not used.

**Frame rate.** The game sets its present interval from 1 to 2 itself soon after boot (`the game sets present interval 1 → 2`), so it runs at 30 fps on the 60 Hz panel, and it held 30 fps on both drivers. The host's present cap does not apply (`this main has neither a frame step nor an engine frame limit`), so the profile offers no cap and the game keeps its own pacing.

**Game speed.** 1.00, from a 10 s idle animation loop (the eyes in the dark behind the table, 300 frames a cycle) timed over 60 s on Turnip. It assumes the loop is meant to last 10 s; the game has no clock to check it against.

**Fast Prepare.** [`shader_files.tsv`](shader_files.tsv) names the 6 of 111 RomFS files that hold shaders. On a Mac, a full split of 1.41.2 (with `DM_SPLIT_FILES`) took 20.0 s and a targeted one (`DM_SPLIT_TARGETED=1`) 7.8 s; both found the same 74,397 shaders and wrote the same `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv`, byte for byte, and they are the profile's.

## Builds

| Version | Display | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| `v196608` | `1.41.2` | `036a768cdcdcd742818c6d959ed77a0a` | `c781dd63daf0ddcdb9975da50a198f93` | `2aef2cffb104ee7c9e212fd2f4c731e9` |

The base game (`v0`) is not listed: the update is the package build. Every Android run above used this build (the build IDs in the logs).

## Open

- **Android, not checked.** The game past the early part of Act 1 (later Act 1 areas, the bosses, Acts 2 and 3, whose styles differ); a player's import and Prepare on the phone; Qualcomm's driver in a long run; memory as PSS (the runs give footprint only); the base game without the update; Turnip or Qualcomm's driver on any other device; phones with less than 11.0 GiB `totalMem`; a run killed by Android and resumed; the touchscreen and remapped controls; the other languages.
- Mac and iPhone: not built or run from this profile.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
