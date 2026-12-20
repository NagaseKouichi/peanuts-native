# INAZUMA ELEVEN: Victory Road (`0100B36008F90000`)

Update 7.0.0 (v1048576) over the base game, SDK 20.5.15. LEVEL5's engine on NVN, CRIWARE audio and movies (`subsdk0` is NintendoSDK_movie). Modules `main`, `subsdk0` and `sdk`. The base game alone stops at START GAME with "Please apply the latest update" (igawa6/peanuts-native#242), so the profile registers the update only.

## Status

7.0.0 runs on an AYN Thor past START GAME (which the base game alone refuses) into its menus, team management and the story's school walk, lit right with the profile's exposure fix; the game's software keyboard goes to the launcher's input box (team name). Not yet run through a match.

## Tested on

- AYN Thor (Snapdragon 8 Gen 2, Adreno 740, 16 GB, Android 13), Turnip 27.0.0-R2 (Mesa git-2648b2059f): first launch prepared 2,127 programs in 16.9 s; both DLC given to the game; the game's own 30 fps (interval 2), 29.6-29.9 fps, footprint 3.2 GB, no crash. Qualcomm's own driver not run.

## Builds

| Version | `main` | Note |
|---|---|---|
| 7.0.0 (v1048576) | `61af58dc…` | the profile's package build |

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x140000000`, `mem_alias 0x118000000`, `address_space 39`, `sys_resource 0x1000000` | `game.tsv` | the NPDM declares 16 MB of system resource and a 39-bit address space; `main` sets no heap and maps its memory itself (survey guess, not yet checked on a phone) |
| `mem_used 0x7000000` | `game.tsv` | the modules are 96.8 MB before the rewrite, past the default 64 MB of used memory |

## Frame rate

The game holds 30 fps on the Switch (present interval 2) behind its own FPS lock. FPSLocker Warehouse's 7.0.0 file (`61AF58DCEA549EFA`) clears the lock flag, the byte at `main+0x3bc8917` (`main+0xcba388`, `ldrb w8, [x22, #0x3f]`, reads it beside `+0x3e` and the mode byte `+0x42`): the profile's `fpslocker` `zero_u8` row (a byte cleared at any address with an atomic byte store, `fpslocker_rows.h` `fpw_apply_bytes`), with `present_interval display`, a default limit of 60 and opt-in 90 / 120 (method D, [FPS-METHODS.md](../../../peanuts-docs/development/FPS-METHODS.md)). On an AYN Thor (Turnip 27.0.0-R2) in the school: 60 cap 58.7-59.8 fps (GPU 12.8-14 ms, about 750-950 draws), 30 cap 29.8 fps; the game looked to run at its normal speed at 30, 45 and 60 (watched by the owner, not timed against a clock). 90 and 120 run at the panel's 60 Hz once a cap of 60 or less has set it. The Warehouse file's dynamic-resolution patch (a code patch at `main+0xcbeabc` that points the resolution target at the FPS target) is not ported.

## Rendering

- **Resolved: every 3D scene washed out to white** (the school's first walk; the 2D name plate and subtitles drawn right), the same on Turnip 27.0.0-R2 and on Qualcomm's own driver. The eye adaptation is a chain of three compute shaders passing one float: `aa1e2088438fb769` writes the scene luminance, `bfb5447801b11144` averages it, `af82c539a6d64d5f` adapts it, and the tonemap (`dc99b707b5f62842`, Reinhard on `key / (adapted + 0.001)`) reads the result from a storage buffer. The game binds those storage buffers with a size of 4 bytes and averages 64 floats there; the Switch does not bounds-check global memory, but Vulkan's 4-byte range kept one value of 64: the average came out 64 times too small (`DM_VK_SB_PEEK`: 0.296875 in, 0.00463867 out), the adapted luminance settled near 0.01, and the tonemap's output rose to 41-49 from inputs of about 3. The replay now binds every storage buffer with its whole placed run, as the Switch reads it, for every game (`DM_VK_SB_UNBOUNDED`, default 1; first a profile option of this game): the average then equals its input and the school draws at night as it should. Found with `DM_VK_NANSCAN` (no NaN or values above 64: ruled out overflow), `DM_VK_RT_LOG`, `DM_VK_TEX_STATS` and `DM_VK_SB_PEEK`.

## Files and shaders

- 952 RomFS files in the update, the game's files in CRI CPK archives under `data/packs/`.
- 1,491 shaders (compute 46, geometry 19, pixel 715, vertex 711): 1,478 Level-5 NNDXDHSC objects in the data CPKs and 13 in the NRO modules; 2,127 variation pairs. The split from the `.nup` took 10.5 minutes on the PC, most of it reading the CPKs; the pack then took 28 s.
- Targeted split (`DM_SPLIT_TARGETED=1`): 4 of 952 RomFS files read, 2.7 s against 10.5 minutes for the full split; its four tables match the full split's byte for byte. `shader_files.tsv` lists the 4 files a full split found shaders in (written by a full split with `DM_SPLIT_FILES`, 10.4 minutes on the PC, its four tables the profile's byte for byte).
- `data/ounce/shader/1.00.41/` in one CPK is the Switch 2 Edition's shader set: its 1,980 objects carry their SPH at the start of the code (no NVN code header), so `nndx_shader` refuses them (`[RED] … 2d.fsb: NNDXDHSC stage differs from the graphics header`) and that file's shaders are left out. The Switch game does not read them.

## Importing

The 7.0.0 update's large NCZ has 157,670 ranges, past the importer's limit of 65,536 (`NCZ_MAXSEC` in `dm/peanuts/import/nx_ncz.c`): the import stops with "has a bad range table (157670 ranges): the file is damaged", though nsz verifies the file. Decompressed to an NSP first, it imports.

## Open

- A match, Qualcomm's driver, prewarm seed.
- The importer's NCZ range limit.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->