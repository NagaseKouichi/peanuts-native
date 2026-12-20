# Trails in the Sky 1st Chapter (Asia) (01001E9023920000)

## Status

Two fresh-save Android runs reached the opening dialogue using the current default-gate epoch and the international profile's memory layout. The opening windows measured 59.25 and 58.17 FPS, with p95 frame times of 30.76 and 30.54 ms and zero missing shaders.

## Tested on

- AYANEO Pocket S2 (Snapdragon G3 Gen 3, Adreno 750, 8 GB, Android 14), Android test build based on dev c9cc92eab05b, Turnip T30. Two runs of the [Android smoke route](smoke.tsv) started from isolated test saves and used a newly prepared pack.
- [Independent iPhone playtest](https://github.com/seedds/nxnative/issues/877#issuecomment-7338341052) and [independent Mac playtest](https://github.com/seedds/nxnative/pull/176) used the same Asian build with the upstream runtime.

## Builds

| Update | Package | Main NSO build ID |
|---|---|---|
| 1.0.6.1 | v393216 | 6656ba1b5b8ac30af10728f8b257a24c |

The Asian update boots with the same 0x4b0000000 reserve and 0x400000000 alias layout as the international profile. The localized RomFS includes movie_sc and the Korean and Chinese asset groups. The Asian main differs from the international build.

## Open

- Longer Android gameplay, save/load, the system Vulkan driver, the base game and later Asian updates remain unchecked.
