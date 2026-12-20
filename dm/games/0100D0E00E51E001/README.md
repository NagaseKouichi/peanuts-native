# Hotline Miami (`0100D0E00E51E001`)

Hotline Miami as it ships in Hotline Miami Collection (`0100D0E00E51E000`), update 2.03 (v458752), SDK 12.3.3, NVN; modules `main` and `sdk`. The survey found no engine marker. A new profile: no profile for this game existed in Peanuts, Banana Native or nxnative. It was made from the survey with `dm/games/profile_guess.py`, with no Mac build. Only this update is registered.

**One program of a multi-program application.** The collection's base and update each hold three programs: program 0 (`…E000`) is the collection's picker, which starts the games with `nn::oe::ExecuteProgram`, and programs 1 and 2 are Hotline Miami and Hotline Miami 2: Wrong Number (`0100D0E00E51E002`). The host runs one program, so each game is its own `.nup`, profile and library card, under its program ID: `nximport_cli nup --program 1` on the collection's base and update ([NEW-GAME.md §1](../../../peanuts-docs/development/NEW-GAME.md)). The picker itself has no profile.

## Status

- **Android (AYN Odin 2, 2026-12-10), Turnip 27.0.0-R2:** plays at 60 fps: a new game, several levels, masks and a new gun unlocked. About 27.7 minutes, p50 16.65 ms, 0.06 % dropped, 1,565 MiB peak, game speed 1.000, no crash.
- **Android (AYN Odin 2, 2026-12-04):** plays at 60 fps on Turnip T30 and on Qualcomm's driver 512.676, through the first few stages (a new mask unlocked). Turnip: about 12.6 minutes, p50 16.70 ms, 0.07 % dropped, 1,557 MiB peak; Qualcomm: about 5 minutes of play, p50 16.71 ms, 0.02 % dropped, 898 MiB peak. No crash. Game speed 0.997 (Turnip) and 0.998 (Qualcomm) from the host's check. Details in [Tested on Android](#tested-on-android).
- **Smoke route** ([`smoke.tsv`](smoke.tsv)): an empty save, Start Game and the tutorial's seven lines of dialogue to the tutorial room, under the player's control. Run on the Odin 2 (Turnip T30) with `peanuts/scripts/device_smoke.py`: PASS.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x100000000`, `mem_alias 0x10000000` | [`game.tsv`](game.tsv) | the survey's guess: `main` sets a heap of at most the pool less 64 MB and its 106 MB of bss. It held for the runs below (the log's `[mem] heap 3.04 GB (heap region 3.25 GB)`) |
| `baseline 1` | `game.tsv` | run with default gate 1 on (`DM_VK_IMG_DECL_REMAKE`); the player saw nothing wrong |
| `sys_resource 0x0` | `game.tsv` | the NPDM declares no system resource |
| `zip_store .wad` | `game.tsv` | the game data is one `.wad` archive |
| The `nn::friends` takeover of `GetPlayHistoryRegistrationKey` without a `Uid` | `dm/host/hle_friends.c` | the game calls it at start; without it the SDK connects to `friend:u` and aborts with Result `0xe15` ([services.md](../../../peanuts-docs/reference/services.md)) |

No `mem_used` row: the game reached play without one.

## Files

- RomFS: 476 files, 0.20 GB: `hlm_data_switch.wad` (the game data), 38 `.nvn` files in `shaders/nx/`, and 437 small `.manifest` and `.txt` files in dated `builds/` folders.

## Shaders

- **Current:** 34 GLSLC shaders (16 vertex, 18 pixel), read by the existing reader. Each first appears in `hlm_data_switch.wad`; the loose `.nvn` files under `shaders/nx/` hold the same shaders. On Android all 34 translate; the library is 48 KB.

## Tested on Android

The test app with this profile and Hotline Miami 2's (`-PnxGames=0100D0E00E51E001,0100D0E00E51E002`), from a `.nup` of the collection's base and update: program 1 alone (`nximport_cli nup --program 1`) for the 2026-12-04 and R2 runs, the whole collection as the app imports it for the 2026-12-11 run; the pack made on a Mac for the T30 and Qualcomm runs (2026-12-04) and on the phone for the R2 and 2026-12-11 runs; the build IDs are the `build` row's (`main` `f154516d…`, `sdk` `dfa12b70…`). Of what a readiness row could ask for, it needs shader draw parameters (16 vertex modules) (`dm/tools/library_caps.py` on the v458752 Android library, 34 modules); no module uses more than Vulkan's minimum shared memory.

| Device | Driver | Readiness | Result |
|---|---|---|---|
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Turnip 27.0.0-R2 (Mesa 27.0.0-devel, git-2648b2059f; driver version 0x6863063) | passes | 2026-12-10, `baseline 1`, the pack prepared on the phone, a fresh pipeline cache: a new game, several levels, masks and a new gun unlocked. About 27.7 minutes, 60 fps median (frame time p50 16.65 ms, p95 window median 18.20 ms, worst 20.32 ms; slowest 152 ms at the first load, then 80 ms), 62 of 99,586 frames dropped (0.06 %), footprint 1,550 MiB typical and 1,565 MiB peak, no crash |
| AYN Odin 2 | Turnip 27.0.0-R2 | passes | 2026-12-11, the player's path: the collection's NSPs in the game folder and Build from the game's card (#2683's head `a46617bd`, which landed as #2701: the whole collection imported into one `.nup`, this game's program prepared on the phone), a fresh pack: the first levels. About 3.9 minutes, 60 fps median (lowest five-second window 58.4 fps, at the start), footprint 1,553 MiB at the end, no crash |
| AYN Odin 2 | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; driver version 0x6802063) | passes | a save from earlier short runs, a fresh pipeline cache: the first few stages, a new mask unlocked. About 12.6 minutes, 60 fps median (frame time p50 16.70 ms, p95 window median 17.49 ms, worst 17.66 ms; slowest 153 ms at the first load), 30 of 45,288 frames dropped (0.07 %), footprint 1,540 MiB typical and 1,557 MiB peak, no crash |
| AYN Odin 2 | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000, 512.676) | passes | from that save on, a fresh pipeline cache: about 5 minutes of play over the same stages; the game was open for about 42.6 minutes. 60 fps median (frame time p50 16.71 ms, p95 window median 17.33 ms, worst 18.92 ms; slowest 206 ms at the first load), 31 of 153,268 frames dropped (0.02 %), footprint 876 MiB typical and 898 MiB peak, no crash |

The player saw nothing wrong in any run. Some logs have one `[RED]` line, `vk: draw with no vertex shader bound: skipped`, four times at start (the log stops at four); nothing was seen missing. It comes and goes on both drivers: the T30 run above has it and the R2 and 2026-12-11 runs do not; the Qualcomm run above does not, but an earlier short Qualcomm run does. Input was the Odin 2's built-in controls; the touchscreen was not used.

**Frame rate.** The game sets present interval 0 and held 60 fps on every driver. The host's present cap does not apply (`present cap 60 fps not applied: this main has neither a frame step nor an engine frame limit`), so the profile offers no cap.

**Game speed.** From the host's check (game time against real time every 0.5 s): median 1.000 on Turnip 27.0.0-R2 (5th to 95th percentile 0.975 to 1.024), 0.997 on Turnip T30 (5th to 95th percentile 0.974 to 1.022) and 0.998 on Qualcomm's driver (0.981 to 1.020).

**Fast Prepare.** [`shader_files.tsv`](shader_files.tsv) names the 39 of 476 RomFS files that hold shaders. On a Mac, a full split of 2.03 (with `DM_SPLIT_FILES`) took 1.7 s and a targeted one (`DM_SPLIT_TARGETED=1`) 1.6 s; both found the same 34 shaders and wrote the same `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv`, byte for byte, and they are the profile's.

## Builds

| Version | Display | `main` | `sdk` |
|---|---|---|---|
| `v458752` | `2.03` | `f154516d3325b5b5856bb6b8065fd0cd` | `dfa12b7019fffbe725fa4b4f1335988c` |

The base game (`v0`) is not listed: the update is the package build. Every Android run above used this build (the build IDs in the logs).

## Open

- **The player's path.** The collection's NSPs in the game folder give this game a card of its own; Build imports the whole collection into one `.nup` and prepares this game's program from it (#2701; the 2026-12-11 run). Since #2710, Home shows one card per game after the build. Prepare again on the game's page refuses it until #2716 lands. A `.nup` of program 1 alone (`nximport_cli nup --program 1`, as in the earlier runs) also prepares and starts (#2531).
- **The `[RED]` draws at start:** which draws are skipped, and why only in some runs, was not checked.
- **Android, not checked.** The game past its first levels; a long run on Qualcomm's driver; the collection's picker (program 0) and starting this game from it; the base game without the update; Turnip or Qualcomm's driver on any other device; phones with less than 11.0 GiB `totalMem`; a run killed by Android and resumed; the touchscreen and remapped controls; the other languages.
- Mac and iPhone: not built or run from this profile.
