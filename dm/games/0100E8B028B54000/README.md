# Trails in the Sky 2nd Chapter (Asia) (0100E8B028B54000)

## Status

Both automated Android runs reached the opening recap at 60 FPS, p95 16.69 ms in both, with zero missing shaders. A separate run reached the controllable castle courtyard. A declared-format fallback logged earlier had no matching visual failure.

### Android frame-rate measurements

Pocket S2, Turnip T30, Android 14, Peanuts Native Usagi `4c14974a27ef`, Asia 1.0.3a. The test was run in Grancel Castle's courtyard after the opening, with Estelle controllable. Median is the median of the host's 300-frame p50 samples. Slowest is the maximum frame time in those same samples. The movement check used the same three-second forward input from the courtyard railing and measured the minimap displacement relative to Game owned.

| Mode | Median frame time (ms) | Slowest frame (ms) | Minimap travel (px) | Travel relative to Game owned |
|---|---:|---:|---:|---:|
| Game owned | 16.66 | 31.87 | 34.0 | 1.00× |
| 60 fps | 16.67 | 16.96 | 34.0 | 1.00× |
| 45 fps | 22.22 | 22.48 | 34.0 | 1.00× |
| 40 fps | 25.00 | 25.70 | 33.1 | 0.97× |
| 30 fps | 33.33 | 33.76 | 32.1 | 0.94× |
| 20 fps | 50.00 | 50.70 | 32.1 | 0.95× |

The short movement sample covers the opening courtyard. Pacing remains experimental. The Pocket S2's 60 Hz panel did not offer 90 or 120 fps. The profile caps its selectable rates at 60 fps.

## Tested on

- AYANEO Pocket S2 (Snapdragon G3 Gen 3, Adreno 750, 8 GB, Android 14), Peanuts Native Usagi dev build 4c14974a27ef, Turnip T30 26.3.0. Two runs of the [Android smoke route](smoke.tsv) started from an isolated test save.

## Builds

| Update | Package | Main NSO build ID |
|---|---|---|
| 1.0.3a | v327680 | 7e1de35bfa52f4a89320ed2eb9c09948 |

The Asian release uses its own main, movie module and SDK builds. The Android builder discovered its shader tables and used the international release’s memory layout and shared host behavior.

## Open

- Longer Android gameplay, saving/loading, the system Vulkan driver, and Apple platforms remain unchecked. The movement measurements cover one short opening route. The profile offers caps up to 60 FPS.
