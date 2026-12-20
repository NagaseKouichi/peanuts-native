# BALL x PIT (`010086A022444000`)

Update 1.293 (v393216), SDK 20.5.19 (its own `sdk` build). Unity 6000.0.62f1 IL2CPP with FMOD, Addressables and Rewired, on NVN, as Hollow Knight: Silksong ([010013C00E930000](../010013C00E930000/README.md)). Modules `main`, `subsdk0` (the SDK's movie library) and `sdk`. Plays on the iPhone (IPA 1.1 GB); 60 fps. It needed no host change. <!-- PEANUTS --> On Android the profile is for update 1.308 (v524288), which changed only `main`; see [Tested on Android](#tested-on-android).

On the Mac: the boot, the title, a new game, the intro and the descent into the pit, the first dive and its tutorial (moving, aiming and shooting the balls, gems and XP, the enemy waves that overrun the player and end it), and the base-building tutorial (the sidebar, the build menu, placing a wheat field and a forest, the first harvest with ZR), with FMOD sound. 60 fps (frame time p50 16.66 ms, p95 about 16.8 ms; GPU 1–5 ms a frame), about 1.6 GB resident and 0.7 GB of Metal allocations, flat over 10 minutes; no red line on that route. The title is up within 25 s of launch. The prewarm list covers that route (297 lines).

## What it needs

| Setting | Where | Why |
|---|---|---|
| Node area cut 1 GB → 62 MB | `dm/tools/sdk_patches.py` SDK-wide rules, `sdk` build `8bfebccd…` | Unity 6 takes all its memory through `AllocateAddressRegion`, after the node area; see [Memory](#memory) |
| `sys_resource 0x1000000` | [`game.tsv`](game.tsv) | the NPDM declares 16 MB of system resource, so `IsVirtualAddressMemoryEnabled` is true |
| 5 GB block: `mem_reserve 0x140000000`, `mem_alias 0x118000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | Engage's block of the other Unity games with virtual address memory (4.375 GB alias region) |
| `pad_layout full` | `game.tsv` | the 3D gamepad layout: in a dive the right stick aims |

## Memory

- As Hollow Knight: Silksong: 16 MB of system resource, no heap (`main` never sets one), Unity 6 reserving and committing its memory itself through `nn::os::AllocateAddressRegion` and `AllocateMemoryPages` in the alias region, Engage's 5 GB block, and the node-area cut on this `sdk` build.
- **Node area cut** on `sdk` build `8bfebccd6f5c1392597b364b9ab22a8d`: its AddressRegionManager constructor is the SDK 20.5.22 build's (Tears of the Kingdom's, [0100F2C0115B6000](../0100F2C0115B6000/README.md)) at the same offsets: the constructor at `sdk+0x145cfc`, the limit at `sdk+0x145d0c`, the occupied length at `sdk+0x145d78` (`mov w8 / w9,#0x3fe00000` → `#0x3e00000`).
- The provisional profile was right as generated; the `sdk` build only needed the cut ([The SDK's address-region node area](../../../peanuts-docs/reference/memory.md#the-sdks-address-region-node-area)).
- Measured on the Mac over 10 minutes of the first dive and the base: the alias region's high-water mark +2.00 GB of 4.375 GB, 1.26 GB mapped, 1.6 GB resident, 0.7 GB of GPU memory, flat.

## Rendering

- Docked, the game draws 1280x720 into 1920x1080 window textures and crops the window to 1280x720 (`nvnWindowSetCrop`), which the present scales to the screen. A Mac shot shows the crop only with `DM_NVN_SHOT_OUT`.

## Files and shaders

- 38,099 shaders (18,913 vertex, 18,917 pixel, 116 compute, 76 hull and domain, one geometry), 11 of them the player's own GLSLC outputs in `main`; everything is under `Data/` (`shader_groups /Data/=data`).
- Addressables: 11 bundles in `StreamingAssets/aa/Switch`; FMOD banks in `StreamingAssets` (one stereo AudioOut).
- The loose serialized files (`resources.assets`, `sharedassets1.assets`, the built-in resources) have no type trees. They borrow the `Shader` tree that 10 of the bundles carry (the same type hash; `shader_split.py` defers a file that raises `NoTree` to a second pass), so `unityfs.py` needed no layout, as for Silksong ([Unity 6 Shader objects](../../../peanuts-docs/reference/shaders.md#unity-6-shader-objects)).
- `romfs_marker` is `Data/sharedassets1.assets`.

## Input

- Docked with the 3D pad layout (`pad_layout full`); it reads no touch. In a dive the left stick moves, the right stick aims, ZR shoots and X toggles autofire. In the base the left stick moves the build cursor, A confirms, B goes back, X opens the sidebar, ZR sends a worker out to harvest and ZL + R pans.

## Mac routes

- The work folder's `run/ctlrun.sh <run>` starts a run with `DM_CTL`; `run/see.sh <shot> <wait> <presses…>` presses and takes a screenshot; `run/route.sh <prefix>` plays the route above from a fresh save (start the run with `SV=` set to an empty save folder).

<!-- PEANUTS begin: Android -->
## Tested on Android

**1.308 (v524288).** The update changed `main` (`c2742236…`); `subsdk0` (`b1b31ebc…`) and `sdk` (`8bfebccd…`) are 1.293's, so the node-area cut still applies (the pack's rewrite matched it at `sdk+0x145d0c` and `sdk+0x145d78`). The `build` row for 1.308 is added and is the `package`. The shader tables are of 1.308 alone (`shader_versions v524288`): 45,595 shaders (22,661 vertex, 22,665 pixel, 116 compute, 76 hull and 76 domain, one geometry), 11 of them in `main`. 384 of 1.293's 38,099 keys (192 vertex, 192 pixel) are not in 1.308, so a 1.293 dump packs from a derived profile, as Absolum's older build does. The 1.293 row stays for the Mac.

The test app with this profile only (`-PnxGames=010086A022444000`), the pack made on a Mac from the `.nup` of the base and the 1.308 update; the build IDs are the 1.308 `build` row's. All 45,595 shaders translate and pass `spirv-val` (Vulkan 1.3).

| Device | Driver | Readiness | Result |
|---|---|---|---|
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; package 26.3.0-T30-1.4.359; driver version 0x6802063; Vulkan 1.4.359) | passes | a new save played by hand for about 19.5 minutes: the first stage and most of its boss fight, with fusions, evolutions and many balls on screen; 60 fps median (frame time p50 16.7 ms, p95 window median 19.0 ms, worst window 23.2 ms; slowest frame 405 ms at the first load), 20 of 70,178 frames dropped (0.03 %), footprint peak 2.06 GB (median 1.98 GB), no crash, no `[RED]` line. A short run before it (1.4 minutes, into a new game) looked the same: 60 fps, peak 1.92 GB |
| AYN Odin 2 | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000, 512.676) | passes: no placed maps, so guest memory goes through the exported-memory alias | it runs (1.2 minutes to a new game, then a dive; 60 fps median, 7 of 4,188 frames dropped, peak 1.59 GB, no crash, no `[RED]` line), but it **draws wrongly**: a grid of square blocks, about 16 game pixels across and evenly spaced, is black or holds stale content, and the blocks move every frame. Seen on the character select, the level select (the pit and the HUD) and in a dive (the floor and the enemies' shadows). Turnip draws the same scenes correctly. Neither known fix for this driver helps: with push descriptors off (`DM_VK_PUSH_DESC=0`, the log showing 0 pushes) and with deferred uniform updates off (`DM_VK_UB_DEFER=0`) the blocks stay. The host already sets `DM_VK_DYN_FILTER=0` and `DM_VK_DEPTH_ONLY_BLEND=1` on this driver. Cause not found (see Open) |

Input was the Odin 2's built-in controls with the default mapping; the touchscreen was not used.

**Frame rate.** The game held 60 fps in every run; the profile offers no cap (the host's log: this `main` has neither a frame step nor an engine frame limit, so the game paces itself on the 60 Hz vsync). The game has no on-screen timer and the host has no game-speed line for it, so game speed is not measured (see Open).

**Memory.** The peak footprint was 2.06 GB on the 11.0 GiB Odin 2 over 19.5 minutes, near the Mac's 1.6 GB resident and 0.7 GB of GPU memory.

**Fast Prepare.** [`shader_files.tsv`](shader_files.tsv) names the 20 of 57 RomFS files that hold shaders. On a Mac, a full split of 1.308 (with `DM_SPLIT_FILES`) and a targeted one (`DM_SPLIT_TARGETED=1`) each took about 4 s; both found the same 45,595 shaders and wrote the same `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv`, byte for byte, and the targeted split reported "its tables are the profile's, byte for byte".

<!-- PEANUTS end -->

## Found on this game

- The spin-wait search's store rule takes more loops here: `main` 87 → 94, and the movie library's thread loop in `subsdk0` is wider: [development.md, Power](../../../peanuts-docs/development/development.md#power).

<!-- PEANUTS begin: Android -->
On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

## Open

- **Qualcomm's driver 512.676 on the Odin 2 draws a grid of black or stale blocks** (Tested on Android). Push descriptors off and deferred uniform updates off do not fix it; the cause is not found. Turnip is not affected. Newer Qualcomm drivers (512.800 and later) were not tried.
- **Android, not checked.** Game speed (no on-screen timer, no host speed line); a long run on Qualcomm's driver; the base and its hub past the first stage; the second stage and later; the DLC; a run killed by Android and resumed; the touchscreen and remapped controls; sound by ear; other devices, including phones with less than 11 GiB `totalMem`; 1.293 on Android.
- `pso_manifest.tsv` (the prewarm list) is from the Mac's 1.293 route and was not remade for 1.308.
<!-- PEANUTS end -->
