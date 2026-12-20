# Mario + Rabbids Kingdom Battle (`010067300059A000`)

Update 1.9.589692 (v589824) over the supplied base game, SDK 4.4.0, Ubisoft's Snowdrop engine on NVN, with Havok and Wwise. The loaded modules are `main`, `subsdk0` (GLSLC) and `sdk`. The supplied DLC packages are indices 1–4. Brief Mac gameplay testing passed; iOS is unvalidated.

<!-- PEANUTS begin: Android -->
## Android

**Current (2026-12-01): plays on Android with no profile change.** Banana Native's profile (`1.9.589692`, `v589824`, main build `3B39E0C06B8841F1`, with all four DLC packages) plays as it is: no `game.tsv` key, `patches.tsv` cut or shader table changed. Packed on macOS from a `.nup` (`v589824` + DLCs 1–4): the targeted split matched the profile's tables byte for byte (11,625 stages: 254 compute, 734 pixel, 10,637 vertex), and all 11,875 Vulkan SPIR-V modules passed `spirv-val --target-env vulkan1.3` (56.1 MB compressed library; 140.2 MiB pack; no `[RED]` line).

- **Turnip (AYN Odin2 Portal, Adreno 740, Android 13 / SDK 33, 15 GiB RAM, Turnip v30 whitebelyash branch / Mesa 26.3.0-devel `git-9c51ede50f`, driver ID 18 via `DM_VK_DRIVER`), Docked (`1920x1080`), `DM_LANG=es`:** ~23 minutes (41,405 frames, `DM_LSFG=0`) of gameplay. Clean picture with no rendering artifacts. Stable 30 fps (game median 30.2 fps, 29.6–31.9 fps across 90 readings; frame time p50 33.2 ms [33.07–33.36 ms], p95 35.86 ms [33.99–37.56 ms], worst 80.7 ms at frame 399 during startup; 1 of 41,390 frames dropped across 138 windows of 300 frames; GPU busy p50/p90 14.7/14.8 ms). Process footprint 1,957–2,666 MiB (median 2,543 MiB, peak 2,666 MiB), GPU memory 447–986 MiB (median 901 MiB, peak 986 MiB), thermal status 0. In an earlier ~5-minute Turnip run (9,134 frames, median 29.9 fps, 4 of 8,990 dropped, 0 audio underruns), enabling Lossless Scaling frame generation doubled presentation to ~60.4 fps with only minor, barely noticeable artifacts.
- **Qualcomm system driver (AYN Odin2 Portal, Adreno 740, Android 13, Qualcomm Adreno Vulkan Driver build `69e13475cb`, Vulkan 1.3.128), Docked (`1920x1080`):** ~12 minutes (21,764 frames) through opening cutscenes, exploration and the first two battles. Stable 30 fps (game median 30.2 fps, 29.6–32.3 fps; frame time p50 33.14 ms, p95 34.44 ms, worst 69.51 ms; 0 of 21,590 frames dropped; GPU busy p50/p90 16.8/17.1 ms; footprint 1,560–2,044 MiB, GPU memory 420–876 MiB; thermal status 0; 0 audio underruns). Minor visual artifacts appear on some characters' hair and some flags (clean on Turnip).
- **Non-fatal `[RED]` lines logged on both drivers:** 8 startup warnings for an unaligned texel buffer offset (not a multiple of the device's 64-byte alignment; 0 per frame during gameplay), 1× `SRC1 blend factor with no dual-source module` (expected from fragment `fd260ce50f4a5625` under [Mac testing](#mac-testing), which writes only colour 0), and 1× CPU indirect-count multi-draw fallback.
- **Not tested on Android:** Handheld mode, Donkey Kong Adventure and Ultra Challenge DLC gameplay, on-device Build (the pack was built on macOS), and any dual-screen companion.
<!-- PEANUTS end -->

## Memory

- `nninitStartup` sets a 100 MB heap. The NPDM declares 16 MB of system resource, and Snowdrop commits its pages through virtual address memory. The profile keeps the 5 GB guest block, with a 4.375 GB alias region and 256 MB stack region, as its base layout; it states the NPDM's 39-bit address space (`address_space 39`), so the host gives the alias region the Switch's 64 GB, reserved without commit, with the block grown by the difference ([The Switch's alias region for a 39-bit address space](../../../peanuts-docs/reference/memory.md#the-switchs-alias-region-for-a-39-bit-address-space)).
- **Resolved: startup null write at `main+0xea25b8`** (first by build-gated cuts, now by the 64 GB alias region: the cuts are gone). [Separate virtual ranges in Snowdrop's page allocator](../../../peanuts-docs/reference/memory.md#separate-virtual-ranges-in-snowdrops-page-allocator). The allocator constructor (`+0xea217c`) reserves three adjacent 4 GB ranges and does not check reservation failure. In the 4.375 GB alias region the profile's build-gated platform cuts reduced the combined reservation to 3 GB: 2 GB for large allocations, 512 MB for 512 KB pages and 512 MB for 64 KB pages. The constructor's size fields, both combined-size uses and the large allocator's independent maximum page count (`+0xea21f4`, 32768 pages) changed together. Its fixed 1 MB large-allocation metadata reserve was sufficient. The reserve wrapper (`+0xf59fc8`) discards incoming x1/x2, allowing the large-size field override before the call.
- **Resolved: SDK virtual-range overhead.** [The SDK's address-region node area](../../../peanuts-docs/reference/memory.md#the-sdks-address-region-node-area) and [large-region alignment](../../../peanuts-docs/reference/memory.md#1-gb-alignment-of-regions-of-1-gb-and-more). SDK build `9de92bad67c4150268943ab4843ace65` has the older VammManager constructor (`sdk+0x93dd8`): a full 1 GB node area, with its limit at `+0x93dfc` and occupied length at `+0x93e8c`. Both become 64 MB; the large-region alignment at `+0x93fe0` becomes 32 MB. These are platform-limit cuts in `sdk_patches.py`.
- **Open:** no run yet of the layout without the cuts (three 4 GB ranges, 12 GB, in the 64 GB alias region, as on the Switch); iOS keeps the 4.375 GB alias region, which it does not fit.

## Files and shaders

- The merged RomFS contains 4,004 files, about 2.82 GB, under `moria/sdf` and `moria/sdfconfig`. Shader objects are in Snowdrop's BERG data slices.
- **Resolved: no shaders found.** [Shader records in Snowdrop SDF data slices](../../../peanuts-docs/reference/shaders.md#shader-records-in-snowdrop-sdf-data-slices). This game uses the zlib record codec; 151 cache records are themselves wrapped in SDF zstd chunks. The section layout matches Sparks of Hope's zstd records. The nested records add 151 stages, including the two fragment programs first missed at the language screen. The controls are 0x838 bytes, and compute code has no code-area header.
- The supplied update and DLC union has 11,625 stages: 10,637 vertex, 734 fragment and 254 compute. Vertex programs use the single-stage cover pairing.
- **Resolved: empty runtime capture stopped packing.** [A GLSL language preamble is not a complete shader](../../../peanuts-docs/reference/shaders.md#a-glsl-language-preamble-is-not-a-complete-shader). The only `#version` string is a 646-byte header with type macros and no entry point. The initial 30-second run reached its frame loop without calling GLSLC.
- **Resolved: GLSLC rewrite assertion at `subsdk0+0x7340b8`.** [Index copied before the bounds check](../../../peanuts-docs/reference/rewriter.md#index-copied-before-the-bounds-check). The copy is 71 instructions before the dispatch, across two switches preserving the index and checked register.

## Mac testing

- **Resolved: first-level pipeline compiler abort.** [An unwritten secondary blend source](../../../peanuts-docs/reference/rendering.md#an-unwritten-secondary-blend-source). Fragment `fd260ce50f4a5625` writes only colour 0, while the draw uses SRC_ALPHA / SRC1_ALPHA for RGB and ZERO / SRC1_ALPHA for alpha. Metal 4's blend specialization crashed in the compiler service; the MTLDevice path reported the missing secondary output. The host folds factors for an absent secondary source to its zero choice. Matching the original GPU's missing-output value remains open in the reference entry.

Game files, logs, saves and binary analysis stay beside the NSPs in `010067300059A000_build` and `010067300059A000-work`. The build script's Mac command supplies the merged RomFS image, all four DLC roots and the shader cache. Use a fresh `DM_CTL` file for each run.

Tested on 2026-10-28 with the registered update, all four DLC images and all 11,625 stamped Mac shader libraries. Language selection, title and campaign menus, File 1 creation, the opening movie, the World 1-1 introduction and pause/resume work. A one-second left-stick movement moved the party along the path and collected two coins. The final run reported no missing shaders or failed pipelines. Testing stopped after this brief exploration check, as requested; battles and sustained play remain untested. Audio was disabled in the final control check.

From a saved File 1, A passes the title, Main Story and file selection. Y skips an already-seen cutscene. Restart Chapter from the pause menu marks the chapter introduction as seen and lets Y skip its replay. Use A for the Ziggy card and Beep-0 dialogue, then the left stick to move the party. The profile's `pso_manifest.tsv` records the menus, introduction and first exploration pipelines.

## iOS build

The NSP script produces the unsigned `MarioRabbidsKingdomBattle.ipa` (about 5 GB), with the update, all four supplied DLC images and 14,143 iOS Metal libraries (11,625 stages plus variants). It has not been installed or tested on an iOS device.

## Found on this game

- [An unwritten secondary blend source](../../../peanuts-docs/reference/rendering.md#an-unwritten-secondary-blend-source).
- [Index copied before the bounds check](../../../peanuts-docs/reference/rewriter.md#index-copied-before-the-bounds-check).
- [Separate virtual ranges in Snowdrop's page allocator](../../../peanuts-docs/reference/memory.md#separate-virtual-ranges-in-snowdrops-page-allocator).
- [The SDK's address-region node area](../../../peanuts-docs/reference/memory.md#the-sdks-address-region-node-area).
- [1 GB alignment of regions of 1 GB and more](../../../peanuts-docs/reference/memory.md#1-gb-alignment-of-regions-of-1-gb-and-more).
- [Shader records in Snowdrop SDF data slices](../../../peanuts-docs/reference/shaders.md#shader-records-in-snowdrop-sdf-data-slices).
- [A GLSL language preamble is not a complete shader](../../../peanuts-docs/reference/shaders.md#a-glsl-language-preamble-is-not-a-complete-shader).

## Open

- Check later battles, the Donkey Kong DLC and sustained memory use.
- iOS testing is performed by the user.
- PEANUTS, Android: Handheld mode, DLC gameplay, on-device Build and the minor hair/flag artifacts on Qualcomm's system driver ([Android](#android)).

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
