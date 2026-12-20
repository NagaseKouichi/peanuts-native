# Iconoclasts (`0100BC60099FE000`)

Update 1.15p (v65536) over the base game, SDK 5.3.0, NVN 53.209. Konjak's own engine; modules `main` and `sdk`. The profile is nxnative's Mac profile for this update, brought to Peanuts with Android keys only (no `.metallib` in `zip_store`, no Mac pipeline manifest). Only this update is registered.

Run on Android only from this profile ([Tested on Android](#tested-on-android)).

## Status

- **Android (AYN Odin 2, 2026-12-03):** plays at 60 fps on Qualcomm's driver 512.676 and on Turnip T30, from a new save through the opening and Blockrock to getting the wrench. Turnip: 13.6 minutes of play, p50 16.66 ms, 0.01 % dropped, 976 MiB peak; Qualcomm: 1.8 minutes, to the first save point. No crash. Game speed 0.99 (0.98 to 1.00) from the game's play-time clock. On 2026-12-09 (a newer test app): Turnip 27.0.0-R2 18.9 minutes played to Settlement 17 and a 30.6-minute idle soak, Qualcomm 15.2 minutes from a new game with no input after it, all at 60 fps with no crash. Details in [Tested on Android](#tested-on-android).
- **Smoke route** ([`smoke.tsv`](smoke.tsv)): an empty save, Down, A, A for New Game on Standard Mode, then the opening to Robin in her house, under the player's control from about 50 s. Run on the Odin 2 (Turnip T30) with `peanuts/scripts/device_smoke.py`: PASS.

## Shaders

- **Current:** 182 shaders (91 vertex, 91 pixel), 91 GLSLC vertex/pixel programs in `Assets.dat`, read by the existing GLSLC scanner with no change. On Android all 182 translate and pass `spirv-val` (Vulkan 1.3); the library is 0.4 MB.

## Tested on Android

The test app with this profile only (`-PnxGames=0100BC60099FE000`), the pack made on a Mac from the `.nup` of the base and the update; the build IDs are the `build` row's (`main` `4e1c4993…`, `sdk` `2871b9db…`). Of what a readiness row could ask for, it needs shader draw parameters (91 vertex modules) (`dm/tools/library_caps.py` on the v65536 Android library, 182 modules: 91 vertex, 91 pixel); no module uses more than Vulkan's minimum shared memory.

| Device | Driver | Readiness | Result |
|---|---|---|---|
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000, 512.676) | passes | a new save, Standard Mode, the title, the opening cutscene and play up to the first save point: about 1.8 minutes, 60 fps median (frame time p50 16.67 ms, p95 window median 16.83 ms, worst 17.05 ms; slowest 45 ms at the first load), 0 of 6,588 frames dropped, footprint 528 MiB typical and 550 MiB peak, no crash |
| AYN Odin 2 | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; package 26.3.0-T30-1.4.359; driver version 0x6802063) | passes | from that save on, played by hand through Blockrock to getting the wrench (25 %): 13.6 minutes, 60 fps median (frame time p50 16.66 ms, p95 window median 16.76 ms, worst 17.72 ms; lowest fps report 60.0; slowest 31 ms at the first load), 3 of 48,882 frames dropped (0.01 %), footprint 954 MiB typical and 972 MiB peak, no crash. A second session after a reload (the game-speed check, mostly standing still and in the menu): 22.2 minutes, 60 fps, 7 of 79,774 frames dropped, 976 MiB peak, no crash |

2026-12-09, the test app built from `dev` `e9f46a1a` with this profile (`peanuts-native-0.1.11-dev`):

| Device | Driver | Readiness | Result |
|---|---|---|---|
| AYN Odin 2 | Turnip 27.0.0-R2 (Mesa 27.0.0-devel git-2648b2059f, driver version `0x6863063`) | passes | an empty save, played by hand: the start, the first boss, getting the wrench, to Settlement 17. 18.9 minutes, 60 fps (frame time p50 16.67 ms, p95 window median 16.95 ms, worst 17.33 ms), 0 of 68,088 frames dropped, footprint 972 MiB typical and 989 MiB peak, no crash |
| AYN Odin 2 | Turnip 27.0.0-R2 (Mesa 27.0.0-devel git-2648b2059f, driver version `0x6863063`) | passes | soak, not played: an empty save, the smoke route, then no input in Robin's house. 30.6 minutes, 60 fps (p50 16.66 ms, p95 window median 16.76 ms, worst 17.82 ms), 10 of 110,068 frames dropped, footprint 947 to 961 MiB (flat), no crash |
| AYN Odin 2 | Qualcomm (Driver Build 1a285a84ae, 06/04/23, 512.676) | passes | not played: an empty save, New Game, then no input in Robin's house. 15.2 minutes, 60 fps (p50 16.67 ms, p95 window median 17.22 ms, worst 33.23 ms), 3 of 54,886 frames dropped, footprint 533 MiB typical and 549 MiB peak, no crash |

None of the runs have a `[RED]` line besides the Mac-only counters that are not on Android. Input was the Odin 2's built-in controls; the touchscreen was not used.

**Frame rate.** The game presents at 60 fps on its own and held it on both drivers; the host's present cap does not apply (`this main has neither a frame step nor an engine frame limit`), so the profile offers no cap and the game keeps its own pacing.

**Game speed.** Measured on Turnip with the play-time clock in the game's menu (it stops while the menu is open). With the menu at 00:13:25, it was closed, the game played, and the menu opened again at 00:15:28: 123 game seconds (122 to 124 with whole-second readings). A screen recording of the whole interval (180 s by the recording, 180.2 s by the device's uptime) has the clock panel leaving at 3.50 s and returning at 127.57 s, 124.05 s, which includes the menu press just before the panel appears. Game speed 0.99 (0.98 to 1.00), full speed within the clock's resolution. Robin's idle loop also repeated steadily every 2.117 s over an 8-second recording.

**Memory.** The peak footprint was 550 MiB (Qualcomm's driver, a short run) and 976 MiB (Turnip) on the 11.0 GiB Odin 2.

## Builds

| Version | Display | `main` | `sdk` |
|---|---|---|---|
| `v65536` | `1.15p` | `4e1c49938710354280116d9bf1ae36f4` | `2871b9db62524ed042cb2018f618c715` |

The base game (`v0`) is not listed: the update is the package build. Every Android run above used this build (the build IDs in the logs).

## Open

- **Android, not checked.** Qualcomm's driver in play past the first save point (1.8 minutes played; the 15-minute run had no input); the game past getting the wrench (later areas, bosses, checkpoint reload after a death); the base game without the update; Turnip or Qualcomm's driver on any other device; phones with less than 11.0 GiB `totalMem`; a run killed by Android and resumed; the touchscreen and remapped controls; the other languages.
- Mac and iPhone: not built or run from this profile.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
