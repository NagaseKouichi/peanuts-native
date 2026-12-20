# Doraemon Story of Seasons - Friends of the Great Kingdom

Switch update 1.3.0, SDK 13.3.5, Unity 2020.3.33f1 IL2CPP and NVN graphics. Modules: `main`, `subsdk0` and `sdk`.

## Status

A fresh game got through the farm tutorial. Tilling, sowing, watering, fertilizing, harvesting, gifting, shipping and saving worked. The Turnip run covered 621.09 seconds of active farm and town play after the tutorial, including night and the next day. Peak sampled process PSS was 3514.9 MiB.

| Quick Menu cap | Turnip active play (seconds) | Median (ms) | p99 (ms) | Slowest (ms) |
|---|---:|---:|---:|---:|
| Game owned (30 fps) | 621.09 | 33.359 | 33.373 | 33.382 |
| 30 fps (default) | 25.08 | 33.357 | 33.370 | 33.373 |
| 60 fps | 81.94 | 16.681 | 16.687 | 16.689 |

A matched Castletown walk from the same save landed in the same position at game-owned 30 and display-paced 60. The world clock advanced 14 in-game minutes in 21.02 wall seconds in each mode. Display pacing changes presentation, not the game simulation.

On Qualcomm the title background rendered black, while the title menu remained visible. Continue loaded the Spring Day 2 diary and Castletown rendered. The stock-driver 60 fps sample covered 26.54 s, 16.680 ms median, 16.686 ms p99, 16.689 ms slowest. Neither driver crashed after the memory fix.

On the 39-bit layout, a single 31m47s cold-cache Turnip run at the 30 fps default covered Castletown, the farm and the Day 3 transition, including a diary write. The median was 33.342 ms, p99 was 33.358 ms and the slowest present was 300.033 ms across the full route. Sampled PSS peaked at 3,253.3 MiB. Two audio underruns were logged in the first startup callback window and none later.

## Tested on

AYN Thor, Snapdragon 8 Gen 2 (Adreno 740), 12 GB, Android 13. Turnip 27.0.0-R2 (git-2648b2059f) on the final memory layout. On the earlier layout both Turnip and Qualcomm system Vulkan 1.3.128 (69e13475cb) were checked with fresh caches.

## Builds

| Update | System build | main build ID |
|---|---|---|
| 1.3.0 | v458752 | `5ba4e2e62ea4254e4e8c815622889d59` |

Prepare uses the base dump and the 1.3.0 update together. Only the 1.3.0 main build is registered.

The full (8.093 s) and targeted (1.833 s) splits found the same 5,573 shaders, with byte-identical map, facts, shader pairs and pipeline pairs.

## Memory

New Game exhausted the initial 4.375 GiB alias region after reaching +4.26 GiB, as described in [Size-aligned regions exhaust the alias address space](../../../peanuts-docs/reference/memory.md#size-aligned-regions-exhaust-the-alias-address-space). The 1.3.0 NPDM declares a 39-bit address space. The profile now uses the Switch's 64 GiB virtual alias region without increasing the physical application pool. The long run reached +6.50 GiB. On the new layout, a cold New Game reached the farm tutorial and passed player control, tilling and sowing. The Android smoke route also replayed a fresh start through the first plow.

## Open

The Qualcomm title background is still black. Turnip R2 reproduced the black backdrop during Lumis's opening line in the intro scene. The farm and Lumis's tutorial dialogue rendered afterward. The cause of the intro backdrop and the Qualcomm title backdrop is unverified. Later seasons, extended Qualcomm play and companions were not tested.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
