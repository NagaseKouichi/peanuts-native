<!-- PEANUTS: new profile (not in Banana Native), added 2026-12-03 -->
# AO Tennis 2 (`010047000E9AA000`)

Update v458752 (display version 1.7.0), SDK 8.3.0. Big Ant Studios' own engine on **NVN**, with Wwise audio: the engine of [Tiebreak](../010008301AA96000/README.md), five years older. The ExeFS holds `main` and `sdk`. The update carries the whole RomFS, so the `.nup` has one package (`update/458752`) and no `base/` folder.

## Status

Plays on Android, on Turnip and on Qualcomm's driver. A match on Melbourne's centre court with points scored runs at 59.1 fps at the game's own interval 1. On Turnip, about 12.5 minutes (44,700 frames) through every mode on the menu: 340 pipelines, 0 failed, no shader missing from the library, no new `[RED]` line, no stall over 3 s. On Qualcomm's driver, 151 graphics pipelines, 0 failed, 59 fps in a match. The longest runs so far are about 13 minutes on each driver; see Open for the one hang.

On `dev` with nothing set (2026-12-10, build commit `6e4f1ef413d6`, Turnip 27.0.0-R2, no `DM_VK_*` variables): the title screen at frame 1,492 about 31 s after the start, Play Now › Continue into a match on Melbourne's centre court, about 7 minutes and 24,283 frames in all at 59.5 to 59.8 fps (one 5 s window at 45.0 while the match loaded), 151 graphics and 158 compute pipelines, 0 failed, no hang, and no `[RED]` line but `nvnDeviceRegisterFastClearColorui`. The match dispatches compute (5 dispatches a frame). Total PSS (`dumpsys meminfo`): 3,821,453 kB in the match, 3,976,110 kB in a point's replay, the highest taken.

On `dev` the picture and the crowd are right with no option: the present finds the window texture by its storage by default ([The window texture drawn through another texture object](../../../peanuts-docs/reference/rendering.md#the-window-texture-drawn-through-another-texture-object-android)), `shader_split.py` reads the headerless compute and the `#BIGANT@` single-stage programs, and the `IADD3.RS` carry colours the whole crowd at a serve. The match draws right without `dual_want.tsv` (Tiebreak's white wash-out does not happen here).

## Tested on

- AYN Thor: Snapdragon 8 Gen 2 (Adreno 740), 16 GB, Android 13.
- Drivers: Turnip 27.0.0-R2, and Qualcomm's system driver (Vulkan 1.3.128).
- The Peanuts test app (`dev.nxnative.android.peanuts.test`), pack built on the Mac, 2026-12-03 to 2026-12-06, and again on `dev` on 2026-12-10 (Turnip only).
- Played: the menus (Play Now, Select Players), every mode on the menu (Turnip), a match with points scored and its replays (both drivers).

## Builds

| Version | Display | `main` | `sdk` |
|---|---|---|---|
| `v458752` | `1.7.0` | `01eb7a6de827bfd9d12cc4e5dfcca722` | `e064f7b5c9d79ad0cfa35a2ddd7041be` |

The build ID from the log: `PN_BUILD_ID=01EB7A6DE827BFD9D12CC4E5DFCCA722…`. The package is the only build.

## Open

- One hang in the cutscene before a match (Turnip, about 5.5 minutes in, frame 19,557): the picture stopped while sound went on; the game's main thread kept running (about 40 % CPU), no crash and no `[RED]` line. It did not come back in the next run through the same cutscene and every mode (with `DM_HITCH_DUMP=3000:30`). Cause unknown; a 30-minute session per driver is the next step.
- Blue cards in the crowd in replays (close cameras), on Qualcomm's driver only; Turnip draws them right. Not looked at since the white spectators were fixed.
- Memory: `mem_reserve` and `mem_alias` are Tiebreak's values and `mem_stack` / `app_pool` the defaults; the peak in Status is from one 7-minute run on Turnip, not a 30-minute session.
- About 6,000 write-protection faults a frame (`packaged textures: … write-protection faults`), and `[RED] NVN unimplemented function called: nvnDeviceRegisterFastClearColorui` once at boot. No visible effect.
- Not done: the first-launch shader seed, the companion (none in the catalog), NSP direct.

## Found on this game

- [Single-stage programs paired with a cover](../../../peanuts-docs/reference/shaders.md#single-stage-programs-paired-with-a-cover) (Big Ant's blob)
- [The window texture drawn through another texture object (Android)](../../../peanuts-docs/reference/rendering.md#the-window-texture-drawn-through-another-texture-object-android)

## Files and shaders

- **Chunk chains**, as on Tiebreak: the RomFS is 25,905 files under `data/<2 hex>/<14 hex>`, no extensions; 16,090 of them are chains of length-prefixed zstd chunks, read by `shader_split.py` `chained` with no change. 8,299 are RIFF audio.
- **One shader blob.** `data/e4/5e4095ee55f1e2` (23.0 MB decoded) holds 2,146 NVN control sections: 1,993 graphics, then 153 compute. `bigant_shaders` pairs the graphics ones as on Tiebreak (code areas in their controls' order).
- **Headerless compute code.** The 153 compute code areas fill the end of the blob (from `0x15678d4`) and start straight with Maxwell code, with no `79563412` code header (Tiebreak's have it), so the header search missed them: `1993 of its 2146 control sections paired`. The blob's records still name each one; `bigant_shaders` (igawa6/peanuts-native#2397, on `dev`) looks up, for the controls left unpaired only, a record whose code area lies after the last headered one and starts with a scheduling word. All 153 pair with exactly one code area and pass `check`; Tiebreak's blob, whose controls all pair, reads as before.
- Split result: `shaders: 2146 (compute 153, pixel 1815, vertex 178)`, about 1 minute on the Mac from the dump. No vertex–pixel pair table, so every vertex shader is paired with a cover of one pixel shader (`0dc5b886ee998aa6`, 178 rows in `shader_pairs.tsv`). `shader_files.tsv` (from `DM_SPLIT_FILES`) names the one blob for the targeted split.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). One cutscene hang was seen, at 5.5 minutes on Turnip; the matches and the other modes played through. <!-- PEANUTS: on the 0.2.0 release list -->
