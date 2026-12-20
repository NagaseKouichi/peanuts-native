# Village in the Shade (`0100254027E50000`)

<!-- PEANUTS: a Peanuts Native profile and note (Banana Native has none for this title). -->

Update 1.3.1 (v131072; base 1.0.0). SDK 20.5.15. Published by NIS America, on its studio's own engine ("Nmpl"): `main` is a small launcher, and the engine and its NVN renderer are in `NmplDLL.nro`, which `main` loads through `nn::ro` along with `lz4.nro` (both listed in `.nrr/village.nrr`). Modules `main`, `sdk`, plus those two NROs.

## Status

Plays on Android (current), on Turnip and on the system driver. The profile came from the NSP script's survey, and its shaders were split on a Windows PC. `pack_android.py` made a pack of 1.3.1 from the `.nup` with no `[RED]` line (76.6 MiB, all 1,112 shaders translated).

- Short runs, about 1 minute on each driver from a new save: the new-save prompt, the save slot menu, character creation and the first forest map, with the player walking around. Median 59.7 to 59.8 fps (frame time p50 16.74 ms), about 105 draws a frame, GPU busy p50 3.1 to 3.7 ms, footprint 2.2 GiB on Turnip and 1.2 GiB on the system driver. No crash, no missing shader.
- A 44-minute play session on Turnip, ended by the player: 145,306 frames on screen, 2,023 dropped, median 59.7 fps (175 readings, 49.7 to 61.8), up to 180 draws a frame, footprint 2.0 to 2.36 GiB, at most 1.49 GiB of GPU memory, no crash. The slowest frame was 0.69 s, 38 minutes in. The log does not record what was played.
- The profile has no frame-rate rows: the game runs at the app's default 60 fps cap.
- `[RED]` lines: the 13 `mtl_*` "not yet on Android" lines every run logs. The `nvnQueueResetMemoryUsageCounts` stub's line (every 256 calls) is gone since igawa6/peanuts-native#1979 (on `dev` as igawa6/peanuts-native#2443); the 44-minute session ran with that change.
- The title screen's light shafts draw right with igawa6/peanuts-native#1978 (on `dev` as igawa6/peanuts-native#2401): the title screen and menu were checked with it on the phone, no boxes.

## Tested on

- AYN Thor: Snapdragon 8 Gen 2 (Adreno 740), 16 GB, Android 13.
- Drivers: Turnip 27.0.0-R2 (Mesa 27.0.0-devel, git-2648b2059f, Vulkan 1.4.367) and the system driver (Qualcomm Adreno Vulkan Driver, build 69e13475cb, Vulkan 1.3.128).
- The Peanuts test app (`dev.nxnative.android.peanutstest`), pack built on a Windows PC.
- Played: a new save through character creation into the first forest map on both drivers; a 44-minute session on Turnip. The system driver ran only the short runs and a title screen check.

## Builds

| Version | Module | Build ID |
|---|---|---|
| 1.3.1 (v131072) | `main` | `8a367b36955ba1c7dd93e8ee25a161b7` |
| | `sdk` | `190030518b5d64e5d87b84bc54661af9` |

Only 1.3.1 has a `build` row. The base game 1.0.0 was not surveyed on its own.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `modules main sdk` | `game.tsv` | every module `main` imports from; the NROs are collected by the rewrite stage |
| `mem_reserve 0x100000000`, `mem_alias 0x10000000`, `sys_resource 0x0` (stack and app pool at the defaults) | `game.tsv` | the survey's guess (`dm/games/profile_guess.py`), and it holds: the game has no virtual address memory and sets a 3.11 GB heap once (`[mem] heap 3.11 GB (heap region 3.25 GB)`), inside the 4 GB guest block (heap at +0x30000000, alias and stack regions 256 MB each). The 44-minute Turnip run peaked at a 2.36 GiB footprint |
| `shader_groups /data/=data /NmplDLL.nro=engine` | `game.tsv` | the archives under `data/` and the shaders built into the engine NRO |

## Files and shaders

- RomFS (1.3.1): 3,186 files, 4.04 GB. Nine `FAFULLFS` archives `data/*_1_00.dat` (`map`, `fairy`, `texture`, `misc`, `bgm`, `se`, `shader`, `msg`), with a name table at the end. 2,047 `data/navi/*.navi`, 939 `data/script/*.lub`, 189 `data/database` files, the two NROs and the NRR.
- The shaders are the engine's `NMPL_NVN SHADER` records, one stage each, holding a GLSLC control section and code area ([Nmpl records](../../../peanuts-docs/reference/shaders.md#nmpl_nvn-shader-records-in-the-nmpl-engine)). They are in the `.fxdat` files of `data/shader_1_00.dat` (140 records), in `data/fairy_1_00.dat` (54) and built into `NmplDLL.nro` (1,149).
- Fast Prepare: `shader_files.tsv` lists the 3 files a full split found shaders in (`NmplDLL.nro`, `data/fairy_1_00.dat`, `data/shader_1_00.dat`). On the Windows PC the full split took 24 s and the targeted split 4 s, and the targeted split's four tables match the full split's byte for byte.
- `shader_split.py` found 1,112 unique shaders: 734 pixel, 161 vertex, 215 compute and 2 geometry. By group, 918 are `engine` and 194 are `data`. All 161 vertex shaders are single-stage programs paired with one cover pixel shader (`3b64edce246f26e2`).

## Open

- The system driver ran only short runs.

## Found on this game

- [NMPL_NVN shader records in the Nmpl engine](../../../peanuts-docs/reference/shaders.md#nmpl_nvn-shader-records-in-the-nmpl-engine): the split's reader for them.
