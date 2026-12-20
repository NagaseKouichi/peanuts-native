# Once Upon a Katamari

Switch update 2.0.2, SDK 19.3.3, Unity 6000.0.30f1 IL2CPP, CRIWARE and NVN graphics. Modules: `main`, `subsdk0` and `sdk`.

## Status

Fresh-game play completed all six tutorial objectives, including climbing the books, using the magnet and collecting Cosmi. The Turnip run measured 607.29 seconds of real rolling: 151.80 seconds in the final tutorial objectives and 455.49 seconds across three attempts at Edo Japan's As Large As Possible 1. The 15 cm target was not reached. Game owned held 30 fps with a 33.341 ms SurfaceFlinger median, 33.354 ms p99 and 33.364 ms slowest interval. Peak sampled process PSS was 3199.9 MiB. The tutorial countdown dropped from 43 to 9 over about 34 seconds of movement and pickups.

The Qualcomm run wrote a fresh test slot and passed 22.78 seconds of tutorial rolling and camera controls, with a 33.334 ms median and 33.346 ms slowest interval. Neither driver crashed in these checks.

The profile keeps Game owned because the 60 fps probe did not verify the Edo stage timer.

The Android smoke route takes a setup-complete save with empty slots. On Turnip R2 the replay created the BAN campaign slot, passed the tutorial controls and rolled up the first items.

A separate 35m28s cold-cache Turnip run on runtime `6a19f2aad431` reached the magnet objective in the tutorial. It did not reach a timed stage. Peak sampled process PSS was 3,173 MiB. The final live alias table showed 1.902 GiB mapped within the 4.375 GiB region. No crash or device loss occurred.

## Tested on

AYN Thor, Snapdragon 8 Gen 2 (Adreno 740), 12 GB, Android 13. Turnip 27.0.0-R2 (git-2648b2059f) and Qualcomm system Vulkan 1.3.128 (69e13475cb). Both drivers started with fresh pipeline caches.

## Builds

| Update | System build | main build ID |
|---|---|---|
| 2.0.2 | v524288 | `97fe2e2a518a6b1dded37cef77bb0162` |

The full (7.846 s) and targeted (7.118 s) splits found the same 50,741 shaders, with byte-identical map, facts, shader pairs and pipeline pairs.

## Memory

The surveyed 5 GiB virtual reservation and 4.375 GiB alias region fit the tutorial and first stage. The greatest logged alias address was about +3.51 GiB. The physical application pool stays at `0xcd500000`.

## Open

Later stages, a completed Edo result and campaign reload, online play, longer Qualcomm play, companions and the stage clock at 60 fps were not verified.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
