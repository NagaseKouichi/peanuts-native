# Is This Seat Taken? (`0100B1F023E08000`)

Update 1.0.1 (v65536) over the base game, SDK 19.3.9, NVN. Unity 2022.3.58f1 (IL2CPP), with FMOD; modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`. It was made from the survey with `dm/games/profile_guess.py`, with no Mac build. Only this update is registered; it holds the whole RomFS.

Run on Android only from this profile ([Tested on Android](#tested-on-android)).

## Status

- **Android (AYN Odin 2, 2026-12-03):** plays at 60 fps on Turnip T30 through the first three levels in Barcelona: about 16 minutes, p50 16.69 ms, 0.02 % dropped, 795 MiB peak, no crash, no `[RED]` line. On 2026-12-09 (a newer test app): Turnip 27.0.0-R2 22.2 minutes played, Qualcomm 512.676 15 minutes played and a 54.4-minute idle soak, all at 60 fps with no crash. Game speed not measured. Details in [Tested on Android](#tested-on-android).
- **Smoke route** ([`smoke.tsv`](smoke.tsv)): an empty save, Play, then the Barcelona map into the first level, the taxi at its first stop. Run on the Odin 2 (Turnip T30) with `peanuts/scripts/device_smoke.py`: CHANGED on the p95 frame time only, within the device's own spread with the same APK on both sides; every run reached the level.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x140000000`, `mem_alias 0x118000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | [`game.tsv`](game.tsv) | the survey's guess: the NPDM declares virtual address memory and `main` sets a heap. It held for the runs below: the game's address region reached 4.26 GB of the 4.38 GB alias region (the Android log's `[mem] alias region mapped up to +4.26 GB`), on T30 and again on Turnip 27.0.0-R2 |
| `sys_resource 0x1000000` | `game.tsv` | the NPDM declares 16 MB of system resource |
| `shader_groups /Data/=data` | `game.tsv` | every shader is a Unity Shader object in the UnityFS data under `Data/` |

## Files

- RomFS: 111 files, 0.21 GB; the shaders are in 8 of them (`globalgamemanagers.assets`, `resources.assets`, four `sharedassets*.assets` and Unity's built-in resources).

## Shaders

- **Current:** 2,592 shaders (1,275 vertex, 1,279 pixel, 37 compute, 1 geometry): 2,581 from the UnityFS data, read by `unityfs.py` with no change, and 11 GLSLC outputs in `main` (Unity's player's own). On Android all 2,592 translate and pass `spirv-val` (Vulkan 1.3); the library is 10.0 MB.

## Tested on Android

The test app with this profile only (`-PnxGames=0100B1F023E08000`), the pack made on a Mac from the `.nup` of the base and the update; the build IDs are the `build` row's (`main` `a9510b25…`, `subsdk0` `e2970aa6…`, `sdk` `d83a56a5…`). Of what a readiness row could ask for, it needs shader draw parameters (1,275 vertex modules), geometry shaders (1 module) and storage image write without format (2 modules) (`dm/tools/library_caps.py` on the v65536 Android library, 2,592 modules); no module uses more than Vulkan's minimum shared memory.

| Device | Driver | Readiness | Result |
|---|---|---|---|
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000, 512.676) | passes | a new save, a fresh pipeline cache: the start, about 20 s past the title. About 0.6 minutes, 60 fps median (frame time p50 16.78 ms, p95 window median 20.09 ms, worst 20.36 ms; slowest 94 ms at the first load), 3 of 2,088 frames dropped (0.14 %), footprint 643 MiB typical and 654 MiB peak, no crash |
| AYN Odin 2 | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; driver version 0x6802063) | passes | from that save on, a fresh pipeline cache: the first three levels in Barcelona. About 16 minutes, 60 fps median (frame time p50 16.69 ms, p95 window median 17.57 ms, worst 20.38 ms; slowest 117 ms, at a level load), 10 of 58,780 frames dropped (0.02 %), footprint 765 MiB typical and 795 MiB peak, no crash |

2026-12-09, the test app built from `dev` `e9f46a1a` with this profile (`peanuts-native-0.1.11-dev`):

| Device | Driver | Readiness | Result |
|---|---|---|---|
| AYN Odin 2 | Turnip 27.0.0-R2 (Mesa 27.0.0-devel git-2648b2059f, driver version `0x6863063`) | passes | an empty save, played by hand: the first few levels. 22.2 minutes, 60 fps (frame time p50 16.66 ms, p95 window median 18.75 ms, worst 22.47 ms), 13 of 79,776 frames dropped (0.02 %), footprint peak 801 MiB, no crash. Address region +3.21 GB at the start, +4.01 GB at about 1 minute, +4.26 GB at about 12 minutes, flat to the end |
| AYN Odin 2 | Qualcomm (Driver Build 1a285a84ae, 06/04/23, 512.676) | passes | an existing save, played by hand through levels to the bus level. 15.0 minutes, 60 fps (p50 16.68 ms, p95 window median 18.57 ms, worst 25.08 ms), 11 of 53,980 frames dropped, footprint peak 730 MiB, no crash. Address region up to +4.00 GB |
| AYN Odin 2 | Qualcomm (Driver Build 1a285a84ae, 06/04/23, 512.676) | passes | soak, not played: an empty save, the smoke route into the first level, then no input. 54.4 minutes, 60 fps (p50 16.67 ms, p95 window median 17.66 ms, worst 23.21 ms), 18 of 195,864 frames dropped, footprint 667 to 687 MiB, no crash. Address region +3.75 GB, flat |

None of the runs have a `[RED]` line. The overlay is drawn by the present on both drivers. Input was the Odin 2's built-in controls; the touchscreen was not used.

**Frame rate.** The game presents at interval 1 and held 60 fps on both drivers. The host's present cap does not apply (`present cap 60 fps not applied: this main has neither a frame step nor an engine frame limit`), so the profile offers no cap and the game keeps its own pacing.

**Game speed.** Not measured: the game has no clock or countdown, the host writes no game-speed lines for a game that paces itself, and the scene's idle loops (the passengers' bobbing) have no known length.

**Fast Prepare.** [`shader_files.tsv`](shader_files.tsv) names the 8 of 111 RomFS files that hold shaders. On a Mac, a full split of 1.0.1 (with `DM_SPLIT_FILES`) took 1.7 s and a targeted one (`DM_SPLIT_TARGETED=1`) 1.1 s; both found the same 2,592 shaders and wrote the same `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv`, byte for byte, and they are the profile's.

## Builds

| Version | Display | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| `v65536` | `1.0.1` | `a9510b2544751edb00bbee2fe7c164b7` | `e2970aa61f198ea32fbb247932d90406` | `d83a56a5558798414c78ec722867a7da` |

The base game (`v0`) is not listed: the update is the package build and holds the whole RomFS. Every Android run above used this build (the build IDs in the logs).

## Open

- **Game speed:** not measured (no idle loop of known length).
- **Address space:** the game's address region grows in 0.25 GB steps as levels load, not while a level runs (flat for 54 minutes idle). It reached 4.26 GB of the 4.38 GB alias region in the first few levels on both Turnip versions; one more step would pass it. Later levels were not checked.
- **Android, not checked.** The game past the first three Barcelona levels; a player's import and Prepare on the phone; the base game without the update; Turnip or Qualcomm's driver on any other device; phones with less than 11.0 GiB `totalMem`; a run killed by Android and resumed; the touchscreen and remapped controls; the other languages.
- Mac and iPhone: not built or run from this profile.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
