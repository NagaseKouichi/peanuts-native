# Romance of the Three Kingdoms XIV with Power Up Kit (KR) (`01006C5012DCE000`)

Update 1.0.8 (`v458752`, Korean edition) with 42 DLCs. SDK 10.4.1 (`NintendoSDK_NVN-10_4_1`, `NintendoSDK_gfx-10_4_1`, `NintendoSDK_movie-10_4_1`, `NintendoSdk_nnSdk-10_4_1`). Koei Tecmo KTGL engine with NVN graphics. Modules `main`, `subsdk0` (`NintendoSDK_movie`) and `sdk`.

## Status

Plays on Android at the game's native 30 fps cap (`present interval 2`). On `Turnip_Gen8_V39-patched`, boots past the title screen into gameplay with audio and saving working, running ~19 minutes (33,795 frames, median 29.9 fps, frame time p50 33.44 ms / p95 38.63 ms, GPU busy p50 5.3 ms / p90 5.8 ms, 0 audio underruns) plus a 5-minute follow-up run (29.1 fps average, 1% low 18 fps, 9,605 frames) with no crashes.

## Tested on

- **Device:** Samsung Galaxy Z Fold 8 (`SM-F971N`), Adreno 840, 12 GB RAM, Android 17 (SDK 37)
- **Driver:** `Turnip_Gen8_V39-patched` (Mesa 27.0.0-devel, driver ID 18)
- **Host / App:** `peanuts-native-0.2.1-dev` (`5acca05bd8ef`, shader chain `077302b21a05`, `dev.nxnative.android.peanutstest`)
- **Not tested:** Qualcomm system driver, macOS

## Builds

| Module | Build ID |
|---|---|
| `main` | `732577054acb9662e9aa40805d86e6e9` |
| `subsdk0` | `84e50460493a12f26100e5150fbff271` |
| `sdk` | `d9add76fc264863d85fbbd1d70076c76` |

## What it needs

Generated from the survey (`dm/games/profile_guess.py`) with `mem_used` adjusted for the loaded modules ([`game.tsv`](game.tsv)):

| Setting | Where | Why |
|---|---|---|
| `mem_used 0x4400000` | `game.tsv` | Loaded modules take `0x4200000`; without `mem_used`, `nninitStartup` requests `SetHeapSize(0xc9400000)` which exceeds `app_pool` (`0xcd500000`) by `0x100000` and aborts at boot |
| `mem_reserve 0x100000000`, `mem_alias 0x10000000`, `sys_resource 0x0`, `address_space 39` | `game.tsv` | From NPDM survey (0 MB system resource, 39-bit address space), verified on device |
| `modules main subsdk0 sdk` | `game.tsv` | `subsdk0` is `NintendoSDK_movie` |

## Files and shaders

- RomFS: 253 files, 12.15 GB (`0002/`, `0003/`, `0003_SC/`, `0003_KO/`, `0001_KO/`, `0010_KO/`, `DLC_PATCH/KO/`).
- `shader_split.py` found 55,383 shaders: 202 compute, 2 geometry, 51,342 pixel, 3,837 vertex (sources: `0002` 55,263, `main` 120; 3,837 variation pairs).
- Targeted split (`DM_SPLIT_TARGETED=1`) scans 2 of 253 RomFS files and matches the full split tables byte for byte.
- `pack_android.py` translated all 55,383 shaders into 76,126 SPIR-V modules, all valid for `spirv-val --target-env vulkan1.3`.

## Open

- System driver has not been tested yet (tested on `Turnip_Gen8_V39-patched` only).
- Log notes one non-fatal `[RED]` line during replay: `vk: indirect draws of quads or a line loop read their record on the CPU at replay (first: 4 vertices, 1 instances)`.