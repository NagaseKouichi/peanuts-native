# Atelier Ryza: Ever Darkness & the Secret Hideout DX (Asia) (01003B7023A12000)

## Status

The tested Android pack reached the Simplified Chinese opening story in both automated runs. The game owns its 30 FPS pacing. The smoke test measured 30 FPS in both runs, p95 35.07 to 34.86 ms, and zero missing shaders.

## Tested on

- AYANEO Pocket S2 (Snapdragon G3 Gen 3, Adreno 750, 8 GB, Android 14), Peanuts Native Usagi dev build 4c14974a27ef, Turnip T30 26.3.0. Two runs of the [Android smoke route](smoke.tsv) started from an isolated test save.

## Builds

| Update | Package | Main NSO build ID |
|---|---|---|
| 1.2.0 | v65536 | 4102b882146c189b4178f49e0b3cc6cc |

This regional build and its shader sources were checked on Android. The corresponding international profile documents its Mac route, engine, and rendering details.

The full split took 25.83 s and the targeted split took 3.46 s (320 of 18,554 input files). The four generated shader and PSO tables matched byte-for-byte, with 1,049 shader keys.

## Open

- The system Vulkan driver, longer Android gameplay, combat, save/load and Apple platforms remain unchecked for this release.
