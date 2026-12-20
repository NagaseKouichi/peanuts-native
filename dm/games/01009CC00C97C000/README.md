# DEAD OR ALIVE Xtreme 3 Scarlet (`01009CC00C97C000`)

<!-- PEANUTS: a Peanuts Native profile and note (Banana Native has none for this title). -->

The free-to-play edition (基本無料版), update 1.0.6 (v393216) on the base game. SDK 6.4.2. Koei Tecmo's KTGL engine on NVN, as in [Fire Emblem: Three Houses](../010055D009F78000/README.md). Modules `main`, `subsdk0` (GLSLC, NVN's runtime shader compiler, the same build as Three Houses'), `subsdk1` (NintendoSDK_movie) and `sdk`.

## Status

Plays on Android at 30 fps, as on the Switch. It boots to the title menu and plays: every menu, character select, the islands and both shops, the minigames (volleyball, beach flags, climbing), the casino, the gravure studio and the girls' rooms, with the 55 add-ons (`01009CC00C97D001` to `01009CC00C97D037`, `01009CC00C97D1F5` to `01009CC00C97D1FF`) found by the game. No crash; the only `[RED]` lines are the 13 Android stubs of the Mac renderer's statistics (`gfx: mtl_… not yet on Android`).

One cap, 30 fps (the game's own pacing, present interval 2), from about 10-minute runs started on a fresh pipeline cache:

| Driver | Frame time median / slowest | Game speed | Memory peak (footprint / GPU) |
|---|---|---|---|
| Turnip Gen8 V39 | 33.3 ms / 1,288 ms (a scene change) | 1:1 | 1,365 MiB / 908 MiB |
| Qualcomm 512.842.43 | 33.3 ms / 1,732 ms (a scene change) | 1:1 | 4,558 MiB / 969 MiB |

Game speed: the Rock Climbing timer counts 30 s in 30 s of real time.

## Tested on

- Motorola signature, Snapdragon (Adreno 829), 11.0 GiB of RAM as the launcher reports it, Android 17 (SDK 37).
- Turnip Gen8 V39 (Mesa 27.0.0-devel, `git-2648b2059f`, Vulkan 1.4.367), as a custom driver, and the phone's system driver (Qualcomm 512.842.43, Vulkan 1.4.295).
- Turnip 27.0.0-R2, the build the PR check names, draws broken images on this phone's Adreno 829, so the Turnip runs use Gen8 V39.
- Test app `dev.nxnative.android.peanutstest` (`peanuts-native-0.1.9-dev`, fake pack engine) built from this branch with the `.lnk` reader on top, the pack made on Linux with `scripts/pack_android.py`. Logs `01009CC00C97C000-20261130-110748` (Turnip) and `01009CC00C97C000-20261130-112945` (Qualcomm), attached to #941 with each run's `vk_pipelines.keys`.
- The render thread patch (`patches.tsv`): the same phone, Turnip Gen8 V39, the test app and the pack (made on Linux with `scripts/pack_android.py`) built from this branch with the same cut (packer `96e0314b` in the log). About 28 minutes (50,962 frames): minigames, both shops, presents, the casino and back to the title menu, with no stop. Log `01009CC00C97C000-20261205-142705`.
- Not run on the Mac or on iOS.

## Builds

| Version | Module | Build ID |
|---|---|---|
| 1.0.6 (v393216) | `main` | `71102550c57d57db950d16f3eb5af72e` |
| 1.0.6 (v393216) | `subsdk0` | `8d073b25b9abda677e6967cef9ef6070` |
| 1.0.6 (v393216) | `subsdk1` | `16577266bb9797abf6029f85025f6d35` |
| 1.0.6 (v393216) | `sdk` | `184751379007f9c50fc96ba4d26a5dca` |

The base game alone (v0) is not listed: only the update was surveyed and played.

## What it needs

The profile is the one `dm/games/profile_guess.py` writes from the survey ([`game.tsv`](game.tsv)), with the name, the header comments and one shader group added by hand:

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x100000000`, `mem_alias 0x10000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | the survey's guess, which is Three Houses' layout |
| `sys_resource 0x0` | `game.tsv` | the NPDM declares no system resource |
| `modules main subsdk0 subsdk1 sdk` | `game.tsv` | every module `main` imports from |
| `/glslc_capture/=runtime` in `shader_groups` | `game.tsv` | `main` holds 7 GLSL sources that KTGL compiles at boot with the game's own GLSLC (text, 2D, the loading screen). Without them the menus showed empty bars and the first loading screen was black |
| Render thread's state set before its done event (`main+0x2bec14`) | [`patches.tsv`](patches.tsv) | a frame request could find the render thread between its two steps and be dropped: the picture stopped for good while the sound played on; see [Found on this game](#found-on-this-game) |

Besides it, the game runs with the general rewrite and the SDK-wide rules.

## Files and shaders

- RomFS: 39 files, 4.64 GB. LINKDATA archives that carry their own index, `00/data_00.lnk` (4.1 GB, 7,099 entries) and `01`–`06/data_NN.lnk`, each with a `package_data.bin` beside it; MP4 movies in `00/movie`; XHS sound banks in `00/sound`. Each add-on is one more `.lnk` archive.
- A `.lnk` starts with `char[8] 'b0NN'`, `u64 count`, `u64 file size`, `u64 alignment` (0x800), then `count` 32-byte entries of Three Houses' `DATA0.bin` form `{u64 offset, u64 inflated length, u64 stored length, u64 compressed}` (`shader_split.py` `lnk_entries`). A compressed entry is a run of chunks of up to 16 KB inflated, each a `u32` and its bytes at 0x10 alignment: `0x8000 |` the length of one zlib stream, or the length of the plain bytes when the chunk does not compress (`kt_lnk`; `data_00.lnk` entry 3709 ends with a 784-byte plain chunk). `linkdata_entries` lists them, as it lists Three Houses' `DATA1.bin` through the `DATA0.bin` beside it. All 7,873 compressed entries of the update's 7 archives and the add-ons' inflate to their inflated length (5,163 and 2,710).
- `shader_split.py` found 551 shaders: 1 compute, 6 geometry, 403 pixel, 141 vertex. 274 are GLSLC outputs in `main`, 270 in 17 entries of `data_00.lnk`, and 7 are the run-time compiles, captured on the phone with `DM_GLSLC_CAPTURE` (all 7 are among Three Houses' 9). Before the `.lnk` reader it found 23, in the entries stored plain. The add-on archives hold no GLSLC output.
- Fast Prepare: [`shader_files.tsv`](shader_files.tsv), from a full split with `DM_SPLIT_FILES`, names `00/data_00.lnk`, the only one of the 39 RomFS files that holds shaders. A targeted split (`DM_SPLIT_TARGETED=1`) of v393216 scans that file alone and writes `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv` byte for byte as the full split does (Linux, 4 workers: full 45.5 s, targeted 22.0 s). The gain is small: `data_00.lnk` is 4.1 of the RomFS's 4.64 GB.
- The 6 geometry shaders fail the translation's `spirv-val` check (a `ViewportIndex` decoration without its capability); every module in the library validates. No draw of the tested routes asked for them.

## Rewrite census

From the survey, before any rewrite:

- `main`: 1,686,216 instructions, 56 undecodable, 3,908 `x18` uses.
- `sdk`: 1,339,052 instructions, 268 undecodable, 10,812 `x18` uses, 54 `mrs tpidrro_el0`, 60 `svc`, 32 `mrs cntpct_el0`.
- `subsdk0`: 1,259,705 instructions, 7 undecodable, 2,360 `x18` uses.
- `subsdk1`: 908,040 instructions, 316 undecodable, 10,362 `x18` uses.

## Memory

The game sets a 3.00 GB heap in the profile's 3.25 GB heap region (`[mem] heap 3.00 GB (heap region 3.25 GB)`), with no heap or address-region failure in the log.

## Frame rate

- **Current (Turnip and the system driver):** 30 fps, as on the Switch, with the GPU at 3–6 ms a frame. The game asks for present interval 2.
- With `DM_PRESENT_INTERVAL=display` (one frame a display tick) the game shows 60 fps and plays at twice the speed: its logic steps once a frame.
- KTGL keeps a ring of four frame-rate mode entries (main+0xd6dec0: the current index at +4, a pending mode at +8, each 16-byte entry's mode at +0xc; initialized to mode 1 by main+0x38f6e0, advanced each frame by main+0x38f770, read two entries back). A mode indexes main+0x7775dc, `{1,1,1}` `{2,1,2}` `{3,1,3}` (the present interval first; main+0x38f640, 34 callers), and the frame time main+0x777618, `{1/60, 1/30, 1/20}` (main+0x38f690, 12 callers). The game sets mode 1 once more at main+0x2f1694 (`bl main+0x38f750`, the setter's only call).
- **Tried, not kept:** a 60 fps variant with mode 0 everywhere (that call and the initializer's five stores; Turnip). The game then asked for present interval 1 and ran at 60 fps, still at twice the speed: the frame time the mode gives is not the step the game's own logic takes. 60 fps at the game's speed needs its per-frame speeds and counts changed, as Animal Crossing: New Horizons' speed fix does.

## Found on this game

- **The picture stops for good, the sound plays on (GitHub issue #1547).** KTGL's render thread (`main+0x2bebd0`) and the main thread hand frames over with two `nn::os` events: A (`main+0xd43480`, auto-clear) asks for a frame, B (`main+0xd434b0`, manual-clear) says it is done. The render thread's state (`main+0xd434f4`) went to 2 before `SignalEvent(B)` and to 3 after it, and the main thread's frame request (`main+0x2bec70`) signals A only in state 3; otherwise it returns and leaves its request flag (`main+0xd434e0`) set. The main thread wakes on B and asks about 0.7 ms later: on the Switch the render thread, alone on its core at the higher priority, is long past state 3 by then; on Android its host thread can be descheduled between the two stores for longer, the request is dropped, and each thread waits on the other's event. Both reporters' `DM_STALL_DUMP` dumps show it: the main thread in `WaitEvent(B)` at `main+0x2bed0c`, the render thread in `WaitEvent(A)`, the flag 1, the state 3 and both events clear. The patch stores 3 before `SignalEvent(B)`: [A frame request dropped while the render thread is between its two state stores](../../../peanuts-docs/reference/threads.md#a-frame-request-dropped-while-the-render-thread-is-between-its-two-state-stores). The one stop of the profile's own runs (Turnip, after a present on day 2: no frame for about 40 s, the music playing) had the same symptom; it left no dump, so its cause is not confirmed.
- **Tip: pieces of a scene the first time it appears.** A character or place drawn in parts on its first appearance is a pipeline made in the background (8 of them took about 1 s on Turnip); later runs make them ahead from the device's prewarm list.

On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

## Open

- **One unbound texture.** The 28-minute run of the render thread patch logged `[RED] vk: shader ed69c634365483a6 binding 12: texture ID 7750 has no view of shape 0x3: it reads as unbound (not registered)` once; not traced.
- The render thread patch on Qualcomm's driver: not run.
- **Stutter at 30 fps.** About 7 % (Turnip) and 9 % (Qualcomm) of frames stay on screen for 1 or 3 display refreshes instead of 2. Scene changes hold a frame for up to 1.3 s (Turnip) while `main` loads and the host places about 900 memory pools. No long frame made a pipeline, so a prewarm seed does not change either.
- **Memory on Qualcomm's driver.** The footprint grows to 4.5 GB in 10 minutes against 1.4 GB on Turnip. The driver has no `VK_EXT_memory_budget`, so the image cache runs up to its 4.9 GB limit; not checked further.
- 60 fps at the game's speed (Frame rate).
- A prewarm seed: each driver's `vk_pipelines.keys` is attached to #941.
- The free-to-play edition imports `nn::ec` (the shop service, 32 functions); its eShop buttons were not tried.
