<!-- PEANUTS: Peanuts-only profile, provisional -->
# Crash Bandicoot 4: It's About Time (`010073401175E000`)

Switch update 1.2 (`v131072`) over the base game (`v0`), SDK 10.4.0. Toys for Bob's game (project `Lava`) on Unreal Engine 4 with NVN and Wwise. The registered modules are `main`, `subsdk0` (NintendoSDK_movie) and `sdk`. The base game alone is not registered.

## Status

Provisional. On an AYN Thor with Turnip, the game builds on the phone, boots, plays its intro movies and menus, and plays its levels at its own 30 fps (Unreal's `rhi.SyncInterval` 2). The profile offers no frame rate caps. Two runs from an empty pipeline cache, with the launcher's frame rate cap set to the game's own:

| Driver | Played | fps (median) | Frame time p50 / p95 | GPU busy p50 | Game speed (median, p5 to p95) | Total PSS (peak) |
|---|---|---|---|---|---|---|
| Turnip PurpleVK T30 | 48 min, 87,167 frames | 29.9 | 33.4 / 35.8 ms | 7.9 ms | 0.997 (0.943 to 1.024) | 3,981 MiB |
| Turnip 27.0.0-R2 | 33 min, 59,386 frames | 29.9 | 33.4 / 36.1 ms | 12.3 ms | 0.997 (0.942 to 1.026) | 4,151 MiB |

Game speed is the game's pace against real time from the log's sound pace lines. Neither run crashed or logged a Vulkan error. Each had a few audio underruns while booting (6 on T30, 7 on R2) and none after. Total PSS rose over the first 20 to 25 minutes of each run and then stayed within about 2 %. Both runs ended when stopped from the launcher.

Without a prewarm seed, a pipeline met for the first time makes the picture go black for about a second. From an empty cache that kept happening whenever the game reached a new area: 106 of 1,480 pipelines were made on the frame path in the T30 run, the last ones about 47 minutes in, and 109 of 1,399 in the R2 run.

Qualcomm's own driver (Adreno build `69e13475cb`) crashes in the first two minutes, mostly inside the driver, after the picture flickers with black glitches (#2262).

## Tested on

- AYN Thor: Qualcomm QCS8550 (Adreno 740), 14.9 GiB of reported RAM, Android 13.
- Turnip PurpleVK T30 (26.3.0-devel, `git-62ac221a33`, driver `0x6802063`): boot, the intro movies, the menus, 48 minutes of levels.
- Turnip 27.0.0-R2 (27.0.0-devel, `git-2648b2059f`, driver `0x6863063`): boot, the intro movies, the menus, 33 minutes of levels.
- Qualcomm's own driver (Adreno build `69e13475cb`): crashed 44 s to 98 s after boot in four runs (#2262).

## Builds

| Version | Display | `main` build ID |
|---|---|---|
| `v131072` | 1.2 | `e8db38f170b0149d7040d492e66825b3` |

The update (1.2, `v131072`) is the build the app makes and plays. The display version is the update's `control.nacp`.

## Shaders

The RomFS has two version 9 paks (`Lava/Content/Paks/pakchunk0-1-Switch.pak`, 8.5 GB) and 57 `.mp4` movies. The shader code is in two version 2 shader code archives in `pakchunk0-Switch.pak`, every shader an LZ4 block holding an LSLG record:

- `ShaderArchive-Global-GLSL_SWITCH.ushaderbytecode`: 7.7 MB, 1,461 shaders.
- `ShaderArchive-Lava-GLSL_SWITCH.ushaderbytecode`: 328 MB, 49,986 shaders.

`uepak.py job` decodes them without the Mac host (0 Oodle records), and the phone's Prepare decodes them the same way (`ue_ondevice.py`). The split gave 50,618 shaders (42,574 pixel, 7,350 vertex, 635 compute, 59 geometry; 49,161 game, 1,457 global) and 7,350 variation pairs.

Fast Prepare, on a Windows PC from the `.nup` with the decoded archives: the full split took 1 minute 14 seconds and the targeted split 1 minute 25 seconds; their `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv` match byte for byte. `shader_files.tsv` lists no RomFS files: every shader comes from the archives, so the targeted split has no file to narrow down to and scans the whole set.

## Found on this game

- The movies are silent as on the Switch: the movie manager clears its player's audio flag (`main+0xbfdc80`) before each list.

## Open

- The crashes on Qualcomm's own driver (#2262).
- A prewarm seed from the fresh-cache pipeline keys of both Turnip runs (in the pull request).
- The base game alone (`v0`).

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
