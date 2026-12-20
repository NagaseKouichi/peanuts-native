# Suikoden I&II HD Remaster Gate Rune and Dunan Unification Wars (`01004BD017080000`)

<!-- PEANUTS: a Peanuts Native profile and note (Banana Native has none for this title). -->

Update 1.0.3 (v196608) over the base game, SDK 17.5.7. Unity 2022.3.28f1 IL2CPP with CRIWARE and FMOD, NVN graphics. Modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`.

## Status

Plays on Android on Turnip: boot, the title, the difficulty select, name entry, the opening of Suikoden I with its menus, and the start of Suikoden II, at 30 fps with sound, about 11 minutes with no crash and no `[RED]` line besides the expected "not yet on Android" stubs. On Qualcomm's own driver it plays at 30 fps, but text in the menus and settings flickers (Open). The game asks for present interval 2 itself (`[nvn] the game sets present interval 1 → 2`), so 30 fps is its own pacing; the profile sets no frame-rate key and no cap was measured.

## Tested on

- AYN Thor: Snapdragon 8 Gen 2 (Adreno 740), 12 GB, Android 13.
- Drivers: Turnip Gen8 V39-patched (Mesa 27.0.0-devel, git-2648b2059f, Vulkan 1.4) and the system driver (Qualcomm Adreno Vulkan Driver, build 69e13475cb).
- The Peanuts test app (`dev.nxnative.android.peanutstest`), pack built on Linux.

## Builds

| Module | Build ID |
|---|---|
| `main` | `a481e5e6a88fdfb77e3bb158c3b89b7b` |
| `subsdk0` (NintendoSDK_movie) | `20ddc7f33d8113f6c736225ccd9d15a2` |
| `sdk` | `f6931914435114887d4648aaeeac3f90` |

## What it needs

| Setting | Where | Why |
|---|---|---|
| 5 GB guest layout: `mem_reserve 0x140000000`, `mem_alias 0x118000000`, `mem_stack 0x10000000`, `app_pool 0x40000000` | `game.tsv` | Ace Attorney Investigations Collection's and Cult of the Lamb's layout. With the survey's guess (the same block with a 3.2 GB pool) Unity's address regions reached +4.26 GB of the 4.38 GB alias region within seconds of boot, `[RED] texture object invalid while recording` four times, then a crash at `main+0x9df3e4` (SIGSEGV, nothing mapped) on both drivers |
| `sys_resource 0x1000000` | `game.tsv` | the NPDM's 16 MB of system resource: virtual address memory |
| `mem_map_limit off` | `game.tsv` | as Cult of the Lamb: the game maps up to the whole 1 GB pool (1.00 GB at the peak of the 11-minute run). Not tried with the limit on |
| `depth_mode zero` | `game.tsv` | the game calls `nvnDeviceSetDepthMode` with near = 0 (`[nvn] depth mode near=0`) |
| `shader_groups /Data/=data` | `game.tsv` | the player's serialized files and the `StreamingAssets` bundles are all under `Data/` |

## Files and shaders

- RomFS: 9,686 files, 6.80 GB; 8,982 UnityFS bundles (5.55 GB), 396 CRI ACB and 269 AWB sound files and 15 CRI USM movies, nearly all under `Data/StreamingAssets`.
- 39,999 shaders (19,954 vertex, 19,958 pixel, 86 compute, one geometry): 39,988 from `Data/` through `unityfs.py` and the player's 11 GLSLC outputs in `main`; 19,957 variation pairs.
- `shader_files.tsv`: 38 of the 9,686 RomFS files hold them. Full split with `DM_SPLIT_FILES` 17 s, targeted split (`DM_SPLIT_TARGETED=1`) 4 s, its four tables the full split's byte for byte (Linux PC).

## Open

- **Qualcomm's driver (512.676, build 69e13475cb): text flickers in the menus and settings screens**, most clearly the scrolling hint at the bottom of the difficulty select: once it scrolls its left part drops out and some frames show only scraps of letters. Turnip draws it cleanly. Not fixed by `DM_VK_PUSH_DESC=0`, by `DM_VK_UB_DEFER=0` with `DM_VK_GS_FILL=0` and `DM_VK_PUSH_DELTA=0`, or by `DM_VK_VB_FILTER=0`. Not looked at further.
- Battles, saving and later scenes not checked; Suikoden II only briefly.
- Frame times and game speed not measured; no frame-rate cap offered.
- Memory peak beyond the 1 GB mapped not measured; the layout is borrowed, not sized for this game.
- Not run on the Mac or an iPhone.
- No dual-screen companion.
