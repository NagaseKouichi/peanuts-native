# Brotato (`01002EF01A316000`)

<!-- PEANUTS: Peanuts-only profile (Banana Native has none for this title) -->

Blobfish's *Brotato* (Godot 3.6.1 with its own NVN renderer, SDK `20.5.17`, NVN).

## Status

Provisional (2026-11-30). Made for Android from the survey and `profile_guess.py`, PC-split and packed from update 1.1.14.5a (`v786432`): 139 shaders, 115 from `main` and 24 from `boot.hvp`. On the AYN Odin 2 it plays at 60 fps on Turnip T30 and on Qualcomm's driver 512.676, with no crash, no missing shader and nothing seen wrong: Turnip 15.2 minutes to wave 8, Qualcomm 2.4 minutes, 3 waves. Host game speed 0.992 to 0.998. Qualcomm's lowest fps report, 43.0, is one 313 ms frame 16 s in, before the first wave, while the game wrote its settings and save files and two pipelines were made in the background. On 2026-12-09 (a newer test app): Turnip 27.0.0-R2 10.8 minutes played to about wave 10, 60 fps, host game speed 0.997; Qualcomm 23.6 minutes, the smoke route into wave 1 and then no input, 60 fps, host game speed 1.000. Details in [Tested on](#tested-on).

- **Smoke route** ([`smoke.tsv`](smoke.tsv)): an empty save, Start, Well-Rounded and the SMG (fixed picks, not Random) into wave 1, which the SMG holds with no input until "Wave completed". Run on the Odin 2 (Turnip T30) with `peanuts/scripts/device_smoke.py`: PASS.

The library needs shader draw parameters (`library_caps.py`: 54 vertex modules use `DrawParameters`).

## Tested on

AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 12 GB, Android 13); the test app's build `peanuts-native-0.1.9-dev`, the logs' `PN_BUILD_ID` `AB30F88D…`, the `main` build ID of `v786432`.

- **Turnip T30** (PurpleVK 26.3.0-devel git-62ac221a33, driver version `0x6802063`): 15.2 min (54,900 frames) as the Brawler, punching, to wave 8. 60 fps median (lowest report 52.4), 28 of 54,884 frames dropped (0.05 %), footprint median 1,270 MiB and peak 1,292 MiB, host game speed 0.998 (5th–95th percentile 0.975–1.022), no crash, no `[RED]` line besides "not yet on Android", no missing shader; 22 draws waited for a pipeline compiled in the background. Nothing looked wrong. An earlier 2.2-min run (Well Rounded, 3 waves with guns) matched it. On a pack and test APK rebuilt from this profile on `dev` with the three fixes landed (shader chain `67daf7a35f16`): one wave, 0.7 min, 60 fps median (lowest report 51.4), 14 of 2,386 frames dropped (0.59 %), peak footprint 1,226 MiB, host game speed 0.992, no crash, no missing shader.
- **Qualcomm** (Driver Build 1a285a84ae, 06/04/23, 512.676): 2.0 min (7,200 frames), 3 waves. 60 fps median, 12 of 7,186 frames dropped (0.17 %), peak footprint 1,127 MiB, host game speed 0.994 (5th–95th percentile 0.977–1.016), no crash, no `[RED]` line besides "not yet on Android", no missing shader. Nothing looked wrong. On the rebuilt pack and APK: 2.4 min, 3 waves, 60 fps median (lowest report 43.0, at the first save write above), 14 of 8,682 frames dropped (0.16 %), peak footprint 1,121 MiB, host game speed 0.994, no crash, no missing shader.

2026-12-09, the test app built from `dev` `e9f46a1a` with this profile (`peanuts-native-0.1.11-dev`), `PN_BUILD_ID` the same `v786432` `main`:

- **Turnip 27.0.0-R2 (Mesa 27.0.0-devel git-2648b2059f, driver version `0x6863063`):** 10.8 min (38,700 frames) played as the Brawler with melee weapons, to about wave 10. 60 fps median, frame time p50 16.67 ms, p95 window median 17.07 ms, worst 25.83 ms; 26 of 38,684 frames dropped (0.07 %), peak footprint 1,407 MiB, host game speed 0.997 (5th–95th percentile 0.977–1.023), no crash, no `[RED]` line. One 346 ms frame, with the main thread on the CPU for 330 ms and no new pipeline or upload: the game's own work. Nothing looked wrong.
- **Qualcomm (Driver Build 1a285a84ae, 06/04/23, 512.676):** 23.6 min (84,900 frames), not played: the smoke route into wave 1 on an empty save, then no input. 60 fps median, p50 16.67 ms, p95 window median 17.30 ms, worst 18.92 ms; 14 of 84,878 frames dropped (0.02 %), footprint median 1,155 MiB and peak 1,171 MiB, host game speed 1.000 (0.979–1.025), no crash, no `[RED]` line.

## Builds

| Version | Display | `main` | `sdk` |
|---|---|---|---|
| `v786432` | `1.1.14.5a` | `ab30f88dbf6440e3a95dbb84f6a6e6dd` | `0023a1b06130cd795f7bc4613772af0a` |

## Shaders

The RomFS is two Blobfish `.hvp` archives, `boot.hvp` (2 MB, 747 files) and `data.hvp` (382 MB, 9,978 files), with stored and LZO1X entries (`dm/gfx/tools/hvp.py`). `main` holds 115 shaders: the engine's own, built in. The game's 12 custom materials are compiled offline into SERZ shader packages, `zoe/nx/*.zfx` in `boot.hvp`, which the game hands to `nvnProgramSetShadersExt` at run time: 24 shaders, 8 vertex and 8 pixel variants of them in `custom_flash_shader_instancing.zfx`, the rest one pair per package. Vertex variant i is paired with pixel variant i (`shader_split.py` `hvp_shaders`; [reference](../../../peanuts-docs/reference/shaders.md#shader-packages-in-blobfishs-hvp-archives)). `data.hvp` holds no shader. `shader_files.tsv` names `boot.hvp`, so the targeted split reads it.

## Host fixes this game needed

- [Touch screen states fill every entry asked for](../../../peanuts-docs/reference/services.md#touch-screen-states-fill-every-entry-asked-for) (the touch history).
- [The window presents by the origin it was initialized under](../../../peanuts-docs/reference/rendering.md#the-window-presents-by-the-origin-it-was-initialized-under).

## Open

- Qualcomm's driver: no played run of 10 minutes or more (the 23.6-minute run had no input after wave 1).
- Frame rate from SurfaceFlinger: not measured (only the host's own measure).
- Game speed checked by the host's own measure only, not with an in-game timer and screenshots; frame-rate caps not tried.
- Saves across a relaunch not checked.
- A run killed by Android and resumed; the touchscreen in play; devices other than the Odin 2: not checked.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
