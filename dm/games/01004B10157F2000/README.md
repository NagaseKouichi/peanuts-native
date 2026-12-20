# Persona 5 Royal (Asia) (01004B10157F2000)

## Status

Both Pocket S2 automated runs selected New Game and reached the opening casino sequence in Simplified Chinese. The smoke window measured 60.00 to 59.95 FPS, p95 16.70 ms in both runs, and zero missing shaders. The run retained the known conditional-render fallback without a matching visual failure. Independent testing also reached the opening casino in Traditional Chinese.

## Tested on

- AYANEO Pocket S2 (Snapdragon G3 Gen 3, Adreno 750, 8 GB, Android 14), Peanuts Native Usagi dev build 4c14974a27ef, Turnip T30 26.3.0. Two runs of the [Android smoke route](smoke.tsv) started from an isolated test save.
- [Xue-Chaos](https://github.com/igawa6/peanuts-native/pull/1897#issuecomment-7443435213): Motorola XT2611-1 (Snapdragon SM8845, Adreno 829, 16 GB, Android 16), Qualcomm driver 0x8034a02b and Turnip T30 26.3.0-devel, 60.1 FPS and zero dropped frames on each driver. Tested with the same 1.0.2 build from an XCI on PC.

## Builds

| Update | Package | Main NSO build ID |
|---|---|---|
| 1.0.2 | v65536 | d4b150b29a931cd381e2a30318fc299f |

The checked Asian archive is CPK/ALL_ASIA.CPK. CPK/PATCH1.CPK is the RomFS marker, shared by the two reported Asian layouts. Nine archive entries matched all 30,418 CPK shader rows by stage, key and descriptor offset. Another 228 shaders come from main (30,646 total).

## Open

- Longer gameplay, battles, save/load, Apple packaging and runtime, and a complete targeted split on the current Android runtime remain unchecked. Fill and frame-rate caps beyond the tested 60 FPS were not measured. The two experimental Fill rows were derived from resolution constants in the exact build. HUD and menu layout remain unverified.
