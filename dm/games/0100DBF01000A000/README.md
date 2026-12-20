# Burnout Paradise Remastered (`0100DBF01000A000`)

Base game 1.0.0 (v0), SDK 9.3.0. Criterion's engine (ported by Stellar Entertainment, as [Need for Speed: Hot Pursuit Remastered](../010029B0118E8000/README.md)) on NVN, with Criterion's Bundle 2 files (`.BNDL`, `.BIN`, `.BUNDLE`) and MP4 movies (NintendoSDK_movie). Modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`.

## Status

Draft. The game keeps 238 of its 376 shaders in `SHADERS.BNDL`, a Criterion Bundle 2 of version 2, which `dev`'s `ssr_bnd2` reads with version 3's layout (#2045); this pull request adds `ssr_bnd2_v2`, a reader of version 2's own layout, so the split finds all 376. It still aborts right after its intro movie when the player's user has no picture (#2046; set one in Settings › Users meanwhile).

With a user picture and the 376 shaders (from the bundle rewritten into the layout the old reader knows, the same key set this reader gives), it played on Android at its own 60 fps with picture and sound as on the Switch ([Tested on](#tested-on)).

## Tested on

- 2026-12-06, Retroid Pocket G2 (Snapdragon G2 Gen 2, Adreno 735, Android 15, 8 GB), test app `dev.nxnative.android.peanutstest`, Turnip T30 (26.3.0-T30-1.4.359), build ID `74570fa2…` in the log. That APK also had replay performance changes that are not part of any pull request.
  - Without a user picture: the intro movie, then `Break` in `nn::image::JpegDecoder::Decode` (#2046).
  - With one: about 9 minutes, the menus, Paradise City and races, no crash and no shader missing; 60 fps throughout (the game's own pacing: it presents every frame, interval 1), GPU 4 to 11 ms and the replay's recording 5 to 8 ms a frame at 2,000 to 4,500 draws, footprint peak 2,695 MiB. The player confirmed picture, speed and sound.

## Builds

| Version | Display | `main` build ID | `subsdk0` build ID | `sdk` build ID |
|---|---|---|---|---|
| v0 (base) | 1.0.0 | `74570fa2709ed714006cd65c42a97dc6` | `7040311f0662e3519cf01fdaca364112` | `230994acc1eb0f13878dd155361beff3` |

## Files and shaders

- RomFS: 8,152 files, 3.96 GB: Criterion's Bundle 2 files (2,882, all version 2: vehicles, wheels, the world, `GUIAPT`, `SHADERS.BNDL`), streamed sound (`.sns`), Lua scripts and five MP4 movies (`VIDEOS/`).
- `shader_split.py` with this pull request: 376 shaders (192 pixel, 184 vertex): 138 whole GLSLC outputs in `main` and 238 from `SHADERS.BNDL`, whose 337 resources hold 242 GLSLC outputs (type 0x12, block 1). `shader_files.tsv`: `SHADERS.BNDL`. Full split 11.4 s, targeted split 0.9 s (x86-64 Linux, WSL2); the four tables of the two are the same, byte for byte, and the profile's.
- Version 2 of Bundle 2 has three blocks (offsets at +0x18, flags at +0x24) and 0x40-byte entries; `dev`'s reader takes four blocks and 0x50-byte entries for both versions, so it refuses every one of the 2,882 bundles (#2045). `dm/gfx/tools/ssr_bnd2_v2.py` claims the version after the tag (the tag is `ssr_bnd2`'s claim), reads that layout, and gives back a bundle that does not hold together in it; all 2,882 of the game's do.

## Frame rate

- 60 fps, the game's own: it presents every frame (interval 1) and paces itself; the profile only sets `present_interval display`. The player found the game's speed right at 60.

## Memory

- The memory keys are the survey's (`dm/games/profile_guess.py`); the NPDM declares 0 MB of system resource. Footprint peak 2,695 MiB in races.

## Open

- #2046; then the runs on a build of this branch.
- The runs the profile rules ask for: 10 minutes or more on each driver, Qualcomm's driver, Turnip 27.0.0-R2.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
