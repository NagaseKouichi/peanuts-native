# DRAGON QUEST I & II HD-2D Remake (`0100D7C01F254000`)

Update 1.0.2 (v131072), SDK 18.3.2. Square Enix / Artdink, Unreal Engine 4.27.2, NVN, CRIWARE sound and Sofdec movies. Modules `main`, `subsdk0` (`NintendoSDK_movie`) and `sdk`.

## Status

Both games are playable on Android with Turnip v27.0.0-R2. Combat and audio worked in both games. The Android profile defaults to 60 fps and offers Game owned, 20, 30, 40, 45 and 60 fps. Use Turnip on the AYN Thor; see [Open](#open) for the Qualcomm system driver issue.

## Builds

| Update | Version | `main` build ID |
|---|---|---|
| 1.0.2 | `v131072` | `ddb633241838c09038ff06706f68aecc` |

## Tested on

### Mac: M4 Pro

On 2026-10-31, both games booted, created adventure logs and resumed their autosaves after restarting.

- DQ I reaches free movement in Tantegel Castle after the opening and king's dialogue. Its early test used an incomplete shader subset.
- DQ II reaches Midenhall after companion naming, the Moonbrooke attack and the king's dialogue, then continues down the castle stairs into town. Movement, camera, running, minimap, dialogue and tutorial cards work, including inline controller icons. A clean restart renders the castle exterior with no missing-shader errors; the route continues through the market to the south gate.

The complete Mac shader build, GPU pipeline archive and self-contained Mac app passed build and signature checks on 2026-11-01. No iPhone build or test yet.

### Android: AYN Thor, Turnip v27.0.0-R2

The AYN Thor (Adreno 740, 16 GB RAM, Android 13) ran update 1.0.2. The tester played combat in both games. Audio worked, and Vulkan pipeline compilation was active.

The original profile held 15, 20, 30 and 60 fps. At 60 Hz, its whole-refresh Unreal sync interval could not hold 40 or 45 fps. The current Android profile uses the Unreal frame limiter. It does not offer 15 fps.

With the new profile, live switches to 40, 45, 60 and 30 fps took effect on the 60 Hz display. Measured render rates were 39.5 to 40.2, 44.8, 59.5 to 59.9 and 29.9 to 30.1 fps, respectively. At 40 fps, the median of complete frame-window medians was 25.00 ms and the slowest sampled frame was 59.70 ms. At 45 fps, the values were 22.22 ms and 42.76 ms. The tester saw no change in combat animation speed after switching caps and checked the animations again in a separate run. The tester reported the same distance in a three-second walk at 20, 30, 40, 45 and 60 fps.

The follow-up run measured all five numeric caps with the new profile. The table uses complete 300-frame windows in steady play. It excludes startup and cap transitions. The median is the median of the window medians. The slowest frame is the largest frame time in the included windows.

| Cap | Measured render FPS | Median frame (ms) | Slowest frame (ms) |
|---:|---:|---:|---:|
| 20 | 19.9 to 20.0 | 49.96 | 59.32 |
| 30 | 29.7 to 30.1 | 33.30 | 55.94 |
| 40 | 39.8 to 39.9 | 25.00 | 33.03 |
| 45 | 44.4 to 45.1 | 22.22 | 53.17 |
| 60 | 59.4 to 60.0 | 16.65 | 30.54 |

The peak sampled memory footprint in the numeric-cap run was 3,311 MiB.

In a separate Game owned session, the game used its original presentation interval with no host frame limit. After startup, the log recorded 10 min 20 s of samples at a median of 30.0 fps. The median frame time was 33.30 ms (median of complete 300-frame windows after startup). The slowest sampled frame was 539.19 ms during a scene change after a battle. The peak sampled memory footprint was 3,927 MiB. The log recorded no failed pipelines or missing-shader warnings. The game exited normally.

The tester reported the same distance in a three-second walk with Game owned. At each offered setting, the game advanced by 10 seconds in 10 seconds of real time in the tester's check. In more than ten minutes of play across both games, the tester checked combat, the in-game combat speed settings, several abilities and later-game boat travel in DQ II. The tester reported no issues.

A separate 60 fps run on Turnip v27.0.0-R2 started with no prewarm keys. It saved 608 Vulkan pipeline keys: 464 graphics and 144 compute. The game exited normally.

### Android: AYN Thor, Qualcomm system driver

Update 1.0.2 launched at the 60 fps cap on Qualcomm 676.53 (build `69e13475cb`). The scene was severely overexposed. See [Open](#open).

### Android: AYANEO Pocket S2, Turnip T30 26.3.0

On 2026-12-05 (Snapdragon G3 Gen 3 / Adreno 750, 8 GB, Android 14), a source-built 0.1.11 test app built update 1.0.2 (`v131072`) on the device and entered the rendered Square Enix opening: 3,300 frames at 60.0 fps shown, 0 failed graphics or compute pipelines, a 2,165 MiB process footprint in the last 300 frames. The system driver, the game selector, longer play and save/load were not checked.

## What it needs

| Setting | Why |
|---|---|
| `depth_mode zero` | The registered build selects near-zero NVN depth; offline pipeline bases must use the same vertex entry. |
| `fps_target 60` | The shared Unreal console-variable rule sets `rhi.SyncInterval=1`; see [Frame rate](#frame-rate). |
| General FMallocBinned3 and engine-region rules | Unreal reserves 62 GiB and normally builds large allocator pools. The shared rewriter and host use the host allocator and fit the engine region into the profile's alias space. |
| SDK function-matched node-area and alignment cuts | SDK build `f118ae1c…` matches the shared AddressRegionManager cuts: 62 MiB node area and 2 MiB region alignment. |
| `mem_reserve 0xF0000000`, `mem_alias 0xC8000000`, `mem_stack 0x10000000` | A 3.75 GiB block, 3.125 GiB alias region, 256 MiB stacks and 128 MiB heap region, after the block's 256 MiB prefix. |
| `app_pool 0xCD500000`, `sys_resource 0x5000000` | Application memory budget and the NPDM's 80 MiB system resource. |
| `pad_layout full` | D-pad and both sticks for the 3D interface. |

No game-specific code patch or fixed-address observation gate is needed.

## Frame rate

The base pak's `Engine/Platforms/Switch/Config/BaseSwitchEngine.ini` sets `r.VSync=1`. `Nicola/Config/Switch/SwitchDeviceProfiles.ini` sets `rhi.syncinterval=2` and `r.Streaming.PoolSize=850`. None of the 44 config files sets `FrameRateLimit` or `t.MaxFPS`. The original profile uses the shared Unreal present-interval rule.

The Android profile uses [FPSLocker Warehouse v4's settings for update 1.0.2](https://github.com/masagrator/FPSLocker-Warehouse/blob/v4/SaltySD/plugins/FPSLocker/patches/0100D7C01F254000/DDB633241838C090.yaml). They set `t.MaxFPS` and the frame-time budget, and clear `r.VSync` for the matching executable build. The host handles display pacing. At 40 and 45 fps on a 60 Hz panel, display intervals can vary even when the render rate is stable. The profile does not change the streaming pool.

## Memory

The normal-layout startup log reports `62.00 GB asked, 2.81 GB of address space`. The script's earlier region-check log deliberately used a 64 GiB alias region to measure the uncapped request; its 62 GiB report is not a failed cut. The initial heap request is about 6 MiB. A ten-minute diagnostic-subset run through DQ II's opening and Midenhall peaked at 4,237 MiB physical footprint; the last five minutes ranged from 4,035 to 4,137 MiB. That preview did not use uniform extent tables; memory with the completed build remains unmeasured. The shared [Unreal allocator and engine-region rules](../01003E601E324000/README.md#memory) apply without game-specific cuts.

## Files and shaders

Two encrypted-index version 11 paks under `Nicola/Content/Paks/`: the base `Nicola-Switch.pak` and update `Nicola-Switch_0_P.pak`, about 8.22 GiB combined. The base has 268,956 entries and the patch 10,430. The shared pak reader obtains the AES key from the game's code; no key belongs in this profile. Shader code archives are LZ4 compressed and split into global and game packages, with 69,924 unique shaders. The complete Mac build on 2026-11-01 has 69,924 successful records, no failed side libraries, no unrecognized bindings and no driver reads outside the host's filled ranges. Its chain is `e65a4ebd3322`, with profile input digest `9bcfe89d0d4a`.

For Android Fast Prepare, the full split took 170.34 s and the targeted split took 137.80 s. Both produced byte-identical tables for 69,924 shaders. No regular RomFS file was needed after the Unreal archive decode, so the profile does not need `shader_files.tsv`.

The six DLC entries are licence-only. Their ownership metadata stays beside the build; no extra content files are required for startup.

The Mac archive contains 5,324 pipeline bases for `applegpu_g16s`. Five layer-writing vertex shaders are excluded as they are in the host. The completed libraries and uniform tables have not had another gameplay replay; testing stopped at the user's request to save time.

## Mac routes

Open `DRAGON QUEST I & II HD-2D Remake.app` beside the NSP build folder to choose settings and play. The bundle contains the rewritten modules, game files, fonts, DLC ownership metadata, full Mac libraries and their matching uniform tables.

Game-derived artifacts stay beside the NSPs in `0100D7C01F254000-work/`. Its `run/boot.sh LOG SECONDS [VAR=value ...]` runs the host and rewritten modules with isolated test saves; `run/ctl.sh` drives input and captures frames. Diagnostic subset libraries are in the build's `shader/bringup_cache`; full libraries are in `shader/cache`. Missing-stamp warnings apply only to the diagnostic subset, which is not a completed shader build.

In event dialogue, hold X to fast-forward; A advances and confirms the default answer. B closes the tutorial cards before the left stick can move the player. The right stick rotates the camera. The combined title leads to a game selector; wait for its transition before pressing Left or Right.

## Found on this game

- [ADR-relative jump tables with 64-bit bounds](../../../peanuts-docs/reference/rewriter.md#adr-relative-jump-tables-with-64-bit-bounds): the main module's `cmp x9,#4` exposed the shared recognizer's width assumption. The fix follows register-copy provenance and accepts either comparison width.

- [Partial vertex builds missing paired pixel sources](../../../peanuts-docs/reference/shaders.md#partial-vertex-builds-missing-paired-pixel-sources): fifteen startup-cache vertices lacked the paired pixel inputs' default outputs. The general dependency and cache-publication fix rebuilds them before the Mac archive is packed.

## Open

- Qualcomm 676.53 on the AYN Thor: severe overexposure at the 60 fps cap ([screenshot](https://github.com/igawa6/peanuts-native/pull/1661#issuecomment-7392055279)). It was not observed on Turnip v27.0.0-R2.
- Visual replay and memory measurement with the full Mac libraries.
- Later areas in both games and combat on the Mac. Ten shader records carry the translator's unresolved `imageBuffer` handle-source diagnostic; those paths were not played.
- Unsigned iPhone build and user-run iPhone validation.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). Use Turnip: on Qualcomm's own driver (676.53) the picture is overexposed at 60 fps. <!-- PEANUTS: on the 0.2.0 release list -->
