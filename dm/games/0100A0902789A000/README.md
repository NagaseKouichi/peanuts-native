# SpongeBob SquarePants: Titans of the Tide (`0100A0902789A000`)

Base cart v0, SDK 20.5.6. THQ Nordic / Purple Lamp, Unreal Engine 4 (IoStore containers beside one pak, FMallocBinned3), NVN. Modules `main`, `subsdk0` (`NintendoSDK_movie`) and `sdk`. Profile only: no engine change, no memory write, no rewriter patch. Started from the survey (`dm/games/profile_guess.py`).

## Status

Playable on Android with Turnip. It boots from the library and runs with sound and player control; the player's runs found no problem to report. The default cap is 60 fps; 90 and 120 are offered as experimental, and 120 was measured (below). The game's logic did not speed up at 120 in the player's check.

## Builds

| Update | Version | `main` build ID |
|---|---|---|
| v0 (base cart) | 1.4.0 | `0c8e5002675f7f2c169452f61972aac6` |

The display version is the package's own (the game card reads `1.4.0` from its meta); the cart is v0, there is no update in it.

## Tested on

### Android: OPPO OPD2409, Turnip "Gen8 V39-patched"

Two runs on 2026-12-15, both with the 1.3.14 build of this app (commit `d36777a060a3`) on the profile as it stands here, a 144 Hz panel, Adreno 830v1, Vulkan 1.4.367, driver `turnip Mesa driver (Mesa 27.0.0-devel (git-2648b2059f)), driver ID 18`, 15,441 MiB RAM, Android 17 (SDK 37), 19,563 shaders in the library.

- **23 min 8 s (1,388 s) at the 120 fps cap**, from the app's run report (no log was kept): 96.1 fps average, 88.8 fps median over the report's 120 samples, 1% low 54.8 fps, 93 stutters, 14.2 W average, 5.47 Wh over the run. The player's reading of the same run is that the game stands above 60 fps except where a level loads.
- **144 s at 120 with the host's frame generation at 90**, from the log: 45 game frames a second, 90 presented, 7,222 frames; frame time p50 22.2 ms, p95 26.3 ms, worst 362 ms (frame 3, the first load); memory footprint median 1,896 MiB and peak 2,115 MiB, GPU memory 964 MiB; thermal status 0 for the whole run.

The Qualcomm system driver did not run.

## Frame rate

The game ships Unreal's 30 fps cap (`t.MaxFPS 30`, `rhi.SyncInterval 2`); the host's Unreal row writes `t.MaxFPS 60` and `rhi.SyncInterval 1`, and the profile's `fpslocker` row writes the cap the player picks into `t.MaxFPS` for 90 and 120 (the host's own rows take 15 to 60 only).

| Cap | Measured | Median frame | Slowest sampled frame |
|---:|---|---:|---:|
| 120 | 96.1 fps average, 88.8 fps median over 120 samples | 11.3 ms | 24.8 ms (40.3 fps) |
| 120, frame generation at 90 | 45 game frames, 90 presented | 22.2 ms | 362 ms (first load) |
| 60 | held 60 in play; no frame log saved | not sampled | not sampled |

The 120 cap is a ceiling, not a rate this scene holds: in the 23 min run the samples sit between 40 and 118 fps, the open levels around 80 to 100, and the first load is the 40 fps sample. The game speed at 120 was checked by the player: no change. The 30 and 90 caps were not measured on their own.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x1028000000`, `mem_alias 0x1000000000`, `address_space 39`, `sys_resource 0x5000000` | [`game.tsv`](game.tsv) | Unreal's engine region and `FMallocBinned3` pool inside a 39-bit guest; the NPDM's 80 MB system resource |
| `present_interval display` | `game.tsv` | presents at the panel's rate, so the 120 cap is not held to the 30 Hz interval the game asks for |
| `fps_limit 60`, `fps_limit_max 120` | `game.tsv` | the frame limit list: 60 by default, up to 120 |
| `fpslocker <main build> target_f32 0xa47ed40/0x0 2 0` | `game.tsv` | `t.MaxFPS` at `main+0xa47ed30`; the console variable's value pointer at `+0x10` holds the game thread's and the render thread's copies |
| `shader_groups ShaderArchive-Global-=global ShaderArchive-=game` | `game.tsv` | the engine's global shaders and the game's material shaders are two archives |

The memory rows are the survey's, not a heap check: the game booted and played with them, and the heap check has not been run.

## Files and shaders

- RomFS: 319 files, 3.50 GiB. Almost all of it is `Ghost/Content/Paks/`: `Ghost-Switch.pak` (63 MB) and the IoStore pair `Ghost-Switch.utoc` / `Ghost-Switch.ucas` (2.5 GB); the profile's `romfs_marker` is the `.ucas`.
- The shaders are not loose: they sit in the two `ShaderArchive-*.ushaderbytecode` blobs the IoStore container holds, each shader stored or LZ4/Oodle-compressed. The split reads them through `uepak.py` once they are decoded: this build's Oodle is decoded with the ooz worker (`peanuts/.build/ooz/unoodle`, `DM_OODLE_OOZ`), and the decoded archives are reused through `DM_UE_DECODE`.
- 19,563 shaders (8,402 vertex, 9,033 pixel, 2,128 compute) in 16,804 variation pairs, sources game 17,679 and global 1,884. `shader_files.tsv` has no rows: the split finds no shader in a RomFS file, every one is inside the archives.

## Open

- The 120 cap does not hold in the open levels (median 88.8 fps in the 23 min run, 45 game frames with frame generation at 90); it is offered as a ceiling with the game's logic unchanged, not as a target rate.
- The 30 and 90 caps were not measured, and the 60 cap has no frame log.
- Two frames of 200 ms or more in the 144 s run are the digest's `game-catchup-stall` (a fixed-step mode catching up under a frame limit, [Frame rate](../../../peanuts-docs/reference/frame-rate.md)); they were not chased.
- The heap check did not run; `mem_reserve` and `mem_alias` are the survey's values.
- Qualcomm's driver: not tried.
- Movies (`subsdk0`) and the save/load round trip after a restart: not checked beyond the runs above.