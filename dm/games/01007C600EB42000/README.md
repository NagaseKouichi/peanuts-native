# No More Heroes 3 (`01007C600EB42000`)

<!-- PEANUTS: Peanuts-only profile (Banana Native has none for this title) -->

*No More Heroes 3* (Grasshopper Manufacture; Unreal Engine 4.26 / 4.27: `FMallocBinned3`; SDK `10.4.1`, NVN, Wwise). `subsdk0` is the movie module. `main` imports `nn::ro`, but the RomFS has no NRO.

## Status

Provisional (2026-11-30). Packed on the PC from update 1.1.1 with both DLC: all three modules rewritten, all 49,869 shaders translated and valid for `spirv-val`. On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

AYN Thor (Turnip 27.0.0-R2, 2026-11-30): boots with the memory keys as guessed (footprint up to 2.4 GB), difficulty select, the opening movies (subsdk0 movie decoder) and the playable Deathman prologue at 59.2-59.3 fps (GPU p50 5.3 ms, up to 710 draws a frame) with input, audio (48 kHz, 2 underruns at the start only) and the pause menu; no crash in two runs (about 38 and 12 minutes), warm relaunch prewarms 144 pipelines in 1.6 s with no prepare. The Deathman boss was not beaten, so the 3D game after it is untested, and no save is written before it. The profile offers frame rate caps from 20 to 120 fps (see [Frame rate](#frame-rate)).

**Background pipelines off** (`recommend any pso_async=off` in `game.tsv`): on a first run with them on, a scene was lit green while the draws whose pipelines were still being made were skipped, and a warm cache drew it right, the same first-run case as other Unreal 4.26 / 4.27 games. A run with the recommendation applied drew the difficulty select right.

## Frame rate

Unreal steps the game by the time that passed, so a cap changes the frame rate but not the game speed. The game holds 30 fps only by `rhi.SyncInterval 2`. The profile offers caps from 20 to 120 fps, 60 by default, 90 and 120 experimental: `fps_target 60` writes `rhi.SyncInterval 1` by name, and two reviewed rows for `main` 1.1.1 set `t.MaxFPS` to the cap and turn `r.VSync` off (the FPSLocker Warehouse has no config for this game; the addresses were found by the rewriter's registration search and checked against this `main`).

Measured on the AYN Thor (Snapdragon 8 Gen 2), Android 13, Turnip 27.0.0-R2, 2026-11-30, in a new game up to the Deathman fight. Rendered fps: 20.0 at 20, 29.9 at 30, 39.5 at 40, 45.0 at 45, 59.3 at 60, 90.0 at 90, 118.6 at 120. Game speed held: the opening of the fight followed the same timeline at 20 and at 60 (screenshots every 0.85 s). The panel ran at 118.5 to 120 Hz, so 90 and 120 were shown.

## Builds

| Version | Display | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| `v262144` | `1.1.1` | `8f55f6f72c9e9f4e0b6f2872f3d6bc48` | `84e50460493a12f26100e5150fbff271` | `d9add76fc264863d85fbbd1d70076c76` |

The base game (`v0`) is not listed: the update is the package build.

## Shaders

The RomFS is one Unreal pak, `JACKET/Content/Paks/JACKET-Switch.pak` (6.7 GB; its index reads without a key), and 53 loose `.mp4` movies. The pak holds two shader code archives, `ShaderArchive-Global-GLSL_SWITCH.ushaderbytecode` (1,578 shaders) and `ShaderArchive-JACKET-GLSL_SWITCH.ushaderbytecode` (49,529), every shader an LZ4 block, as DRAGON QUEST III HD-2D Remake: no Oodle and no host run. The split decodes them itself (`DM_UE_DECODE`, `ue_ondevice.py`) in about 2 s; without it it stops with `[RED] the RomFS has Unreal shader archives, but there are no decoded shader code archives`. 49,869 unique stage shaders: 6,696 vertex, 42,497 pixel, 673 compute, 3 geometry; groups `game` 48,295 and `global` 1,574. 6,696 variation pairs. The Vulkan library is 843.6 MB (2,830.6 MB of SPIR-V before compression).

No `pc_build.tsv` yet: the PC builder refuses this game (`/ue_shaders/` rows) unless `DM_UE_SHADERS` names the decoded folder; the phone's Build decodes the archives itself.

## Rewrite census

From the `v262144` (`1.1.1`) pack:

- `main`: 21,857,910 instructions (1,782 undecodable), 64,279 `x18` uses. The rewriter found `FMallocBinned3` (Unreal Engine 4.26 / 4.27), the engine region reserved from `nninitStartup`, and the console variables `t.MaxFPS`, `rhi.SyncInterval`, `r.Streaming.PoolSize`.
- `sdk`: the AddressRegionManager node-area cut (1 GB to 62 MB) and the 2 MB region alignment matched, as the other Unreal games' SDKs.

## Memory

The survey's guess for Unreal: the NPDM declares 80 MB of system resource, and `nninitStartup` reserves a large address region for `FMallocBinned3`, so the 64 GB alias region of the Unreal bring-up (`mem_reserve 0x1028000000`, `mem_alias 0x1000000000`); the rewriter cuts the allocator and fits the region to the alias region (`dm/tools/ue_malloc.py`, `ue_region.py`), as Octopath Traveler 0. No `mem_used`: with a system resource the game sets no heap against the pool. On the AYN Thor the layout works as guessed: a 62 GB region in the 64 GB alias region, footprint peak 2.4 GB, no refused map.

## Add-on content

Two DLC, `01007C600EB43006` and `01007C600EB43008` (T-shirts), each a 4-byte dummy RomFS: entitlement only. The host must report both as owned.

## Open

- The 3D game after the Deathman prologue: not reached (the boss was not beaten; no save before it).
- Game owned runs uncapped with display pacing (`present_interval display`) rather than at the game's own rate: here 118.6 fps instead of 30.
- Not tested: saves, Qualcomm's system driver.
- SDK 10.4.1: NVN object sizes per peanuts-docs/reference/nvn-objects.md.
- Companion: none.
