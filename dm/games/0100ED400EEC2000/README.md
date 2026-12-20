# Story of Seasons: Friends of Mineral Town

Switch update 1.0.5, SDK 8.2.0, Marvelous engine with NintendoWare audio and NVN graphics. The executable loads `main` and `sdk`.

## Status

On Android, 1.0.5 reaches playable farming after a fresh start: character and farm names, the opening tutorials, walking and picking up weeds and stones, the shipping bin, and the next morning's autosave. The game uses its own 60 fps pacing, with the NVN interval at 1. No frame-rate change is applied.

The Android smoke route takes a copy of the Spring Day 3 06:00 autosave. The Turnip replay loaded it, walked out of the farmhouse and picked a weed in the field.

## Tested on

AYN Thor, Snapdragon 8 Gen 2 (Adreno 740), 12 GB, Android 13. Turnip 27.0.0-R2 (Mesa 27.0.0-devel, `git-2648b2059f`, Vulkan 1.4.367). Four active farm windows across Spring 2 and 3 totaled 613.20 seconds of sampled play. Median frame time was 16.671 ms, p99 was 16.678 ms, the slowest was 100.011 ms, and peak sampled PSS was 3481.3 MiB. The clock progressed from daytime through overnight into the next day's play. The shipping guide and the overnight recap were excluded from the timing.

A 30m14s cold-cache Turnip R2 run continued from Spring Day 3 into the rainy morning of Day 5. It covered farm work, town and its interiors, a manual journal save and two overnight autosaves. Sampled frame times were 16.676 ms median, 16.685 ms p99 and 100.016 ms maximum, with one host sampler gap excluded. Process PSS was 3393.3 MiB initially, 3478.3 MiB at peak and 3476.5 MiB at the end. The run log showed no crash or Vulkan device loss. It recorded three startup audio underruns and one during play (0.4 ms zero-padded).

Qualcomm system Vulkan 1.3.128 (driver build `69e13475cb`) loaded the same Spring 3 autosave and passed 27 seconds of player-controlled movement inside the farmhouse. This was a spot check, not a second ten-minute run.

## Builds

| Update | System build | main build ID |
|---|---|---|
| 1.0.5 | v327680 | `64da1f5fc96186983970b193056255ea` |

The targeted split matches the full split (213 shaders). Peak PSS was measured with the survey's memory layout.

## Open

The first cold-cache scripted attempt crashed on Read Journal with a guest null read at main+0x31b8f4. A manual cold-cache retry loaded the same save and completed the run above. The cause remains open.

Extended Qualcomm play, listening for audio defects, later seasons, livestock, mines and companions remain unverified.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
