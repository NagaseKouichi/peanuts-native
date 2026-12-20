# Hotline Miami 2: Wrong Number (`0100D0E00E51E002`)

Hotline Miami 2: Wrong Number as it ships in Hotline Miami Collection (`0100D0E00E51E000`), update 2.03 (v458752), SDK 12.3.3, NVN; modules `main` and `sdk`. The survey's only engine marker is an Unreal 4 string in `main`; the RomFS has no Unreal package, so the engine is not identified. A new profile: no profile for this game existed in Peanuts, Banana Native or nxnative. It was made from the survey with `dm/games/profile_guess.py`, with no Mac build. Only this update is registered.

**One program of a multi-program application.** The collection's base and update each hold three programs: program 0 (`…E000`) is the collection's picker, which starts the games with `nn::oe::ExecuteProgram`, and programs 1 and 2 are Hotline Miami (`0100D0E00E51E001`) and Hotline Miami 2. The host runs one program, so each game is its own `.nup`, profile and library card, under its program ID: `nximport_cli nup --program 2` on the collection's base and update ([NEW-GAME.md §1](../../../peanuts-docs/development/NEW-GAME.md)). The picker itself has no profile.

## Status

- **Android (AYN Odin 2, 2026-12-10), Turnip 27.0.0-R2:** plays at 60 fps: from no save of this game through the first real stage, a mask unlocked. About 21.5 minutes, p50 16.65 ms, 0.02 % dropped, 1,657 MiB peak, game speed 1.003, no crash.
- **Android (AYN Odin 2, 2026-12-04):** plays at 60 fps on Turnip T30 and on Qualcomm's driver 512.676, through the first level or two. Turnip: about 21.1 minutes, p50 16.68 ms, 0.01 % dropped, 1,671 MiB peak; Qualcomm: about 5 minutes of play, p50 16.67 ms, 0.03 % dropped, 1,009 MiB peak. No crash. Game speed 0.998 (Turnip) and 1.000 (Qualcomm) from the host's check. Details in [Tested on Android](#tested-on-android).
- **Smoke route** ([`smoke.tsv`](smoke.tsv)): an empty save past the logos, the content notice (its default answer) and the opening titles to the first scene, under the player's control. Run on the Odin 2 (Turnip T30) with `peanuts/scripts/device_smoke.py`: PASS.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x100000000`, `mem_alias 0x10000000` | [`game.tsv`](game.tsv) | the survey's guess: `main` sets a heap of at most the pool less 64 MB and its 106 MB of bss. It held for the runs below (the log's `[mem] heap 3.04 GB (heap region 3.25 GB)`) |
| `baseline 1` | `game.tsv` | run with default gate 1 on (`DM_VK_IMG_DECL_REMAKE`); the player saw nothing wrong |
| `sys_resource 0x0` | `game.tsv` | the NPDM declares no system resource |
| `zip_store .wad` | `game.tsv` | the game data and music are `.wad` archives |
| The `nn::friends` takeover of `GetPlayHistoryRegistrationKey` without a `Uid` | `dm/host/hle_friends.c` | the game calls it at start; without it the SDK connects to `friend:u` and aborts with Result `0xe15` ([services.md](../../../peanuts-docs/reference/services.md)) |

No `mem_used` row: the game reached play without one.

## Files

- RomFS: 454 files, 0.55 GB: three `.wad` archives (`hlm2_data_switch.wad` among them), 36 `.nvn` files in `shaders/nx/`, and 415 small `.manifest` and `.txt` files in dated `builds/` folders.

## Shaders

- **Current:** 33 GLSLC shaders (16 vertex, 17 pixel), read by the existing reader. Each first appears in `hlm2_data_switch.wad`; the loose `.nvn` files under `shaders/nx/` hold the same shaders. On Android all 33 translate; the library is 45 KB.

## Tested on Android

The test app with this profile and Hotline Miami's (`-PnxGames=0100D0E00E51E001,0100D0E00E51E002`), from a `.nup` of the collection's base and update: program 2 alone (`nximport_cli nup --program 2`) for the 2026-12-04 and R2 runs, the whole collection as the app imports it for the 2026-12-11 run; the pack made on a Mac for the T30 and Qualcomm runs (2026-12-04) and on the phone for the R2 and 2026-12-11 runs; the build IDs are the `build` row's (`main` `aabc3ad1…`, `sdk` `dfa12b70…`). Of what a readiness row could ask for, it needs shader draw parameters (16 vertex modules) (`dm/tools/library_caps.py` on the v458752 Android library, 33 modules); no module uses more than Vulkan's minimum shared memory.

| Device | Driver | Readiness | Result |
|---|---|---|---|
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Turnip 27.0.0-R2 (Mesa 27.0.0-devel, git-2648b2059f; driver version 0x6863063) | passes | 2026-12-10, `baseline 1`, the pack prepared on the phone, a fresh pipeline cache: from no save of this game through the first real stage, a mask unlocked. About 21.5 minutes, 60 fps median (frame time p50 16.65 ms, p95 window median 18.60 ms, worst 21.09 ms; slowest 1,387 ms at the first load, then 72 ms), 18 of 77,388 frames dropped (0.02 %), footprint 1,643 MiB typical and 1,657 MiB peak, no crash |
| AYN Odin 2 | Turnip 27.0.0-R2 | passes | 2026-12-11, the player's path: the collection's NSPs in the game folder and Build from the game's card (#2683's head `a46617bd`, which landed as #2701: the whole collection imported into one `.nup`, this game's program prepared on the phone), a fresh pack: the first levels. About 8.4 minutes, 60 fps median (lowest five-second window 47.1 fps, at the start), footprint 1,643 MiB at the end, no crash |
| AYN Odin 2 | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; driver version 0x6802063) | passes | a save from earlier short runs, a fresh pipeline cache: the first level or two, then repeated deaths and retries. About 21.1 minutes, 60 fps median (frame time p50 16.68 ms, p95 window median 17.41 ms, worst 17.66 ms; slowest 802 ms at the first load), 11 of 75,886 frames dropped (0.01 %), footprint 1,648 MiB typical and 1,671 MiB peak, no crash |
| AYN Odin 2 | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000, 512.676) | passes | from that save on, a fresh pipeline cache: about 5 minutes of play over the same levels; the game was open for about 9.5 minutes. 60 fps median (frame time p50 16.67 ms, p95 window median 17.66 ms, worst 22.02 ms; slowest 1,710 ms at the first load), 10 of 34,188 frames dropped (0.03 %), footprint 988 MiB typical and 1,009 MiB peak, no crash |

The player saw nothing wrong in any run. Some logs have one `[RED]` line, `vk: draw with no vertex shader bound: skipped`, four times at start (the log stops at four); nothing was seen missing. The R2, T30 and 2026-12-11 runs above have it; the Qualcomm run above does not, but an earlier short Qualcomm run does. Input was the Odin 2's built-in controls; the touchscreen was not used.

**Frame rate.** The game sets present interval 0 and held 60 fps on every driver. The host's present cap does not apply (`present cap 60 fps not applied: this main has neither a frame step nor an engine frame limit`), so the profile offers no cap.

**Game speed.** From the host's check (game time against real time every 0.5 s): median 1.003 on Turnip 27.0.0-R2 (5th to 95th percentile 0.975 to 1.023), 0.998 on Turnip T30 (5th to 95th percentile 0.979 to 1.023) and 1.000 on Qualcomm's driver (0.975 to 1.025).

**Fast Prepare.** [`shader_files.tsv`](shader_files.tsv) names the 37 of 454 RomFS files that hold shaders. On a Mac, a full split of 2.03 (with `DM_SPLIT_FILES`) took 2.9 s and a targeted one (`DM_SPLIT_TARGETED=1`) 2.6 s; both found the same 33 shaders and wrote the same `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv`, byte for byte, and they are the profile's.

## Builds

| Version | Display | `main` | `sdk` |
|---|---|---|---|
| `v458752` | `2.03` | `aabc3ad1cd1587b7ffc304f39cd5ccc8` | `dfa12b7019fffbe725fa4b4f1335988c` |

The base game (`v0`) is not listed: the update is the package build. Every Android run above used this build (the build IDs in the logs).

## Open

- **The player's path.** The collection's NSPs in the game folder give this game a card of its own; Build imports the whole collection into one `.nup` and prepares this game's program from it (#2701; the 2026-12-11 run). Since #2710, Home shows one card per game after the build. Prepare again on the game's page refuses it until #2716 lands. A `.nup` of program 2 alone (`nximport_cli nup --program 2`, as in the earlier runs) also prepares and starts (#2531).
- **The `[RED]` draws at start:** which draws are skipped, and why only in some runs, was not checked.
- **Android, not checked.** The game past its first levels; a long run on Qualcomm's driver; the collection's picker (program 0) and starting this game from it; the base game without the update; Turnip or Qualcomm's driver on any other device; phones with less than 11.0 GiB `totalMem`; a run killed by Android and resumed; the touchscreen and remapped controls; the other languages.
- Mac and iPhone: not built or run from this profile.
