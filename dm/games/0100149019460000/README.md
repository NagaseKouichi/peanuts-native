# Master Detective Archives: RAIN CODE (`0100149019460000`)

<!-- PEANUTS: Peanuts-only profile (Banana Native has none for this title) -->

*Master Detective Archives: RAIN CODE* (Spike Chunsoft / Too Kyo Games; Unreal Engine 4.26 / 4.27: `FMallocBinned3`, project `RC`; SDK `14.3.0`, NVN, CRIWARE). `subsdk0` is the movie module (`NintendoSDK_movie`). The `sdk` and `subsdk0` builds are the same as [DRAGON BALL: Sparking! ZERO](../010035F022078000/README.md)'s. `main` imports `nn::ro`, but the RomFS has no NRO.

## Status

Provisional (2026-11-30). Packed on the PC from update 1.4.0 with the four chapter DLC: all three modules rewritten, all 35,537 shaders translated and valid for `spirv-val`. On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

AYN Thor (Turnip 27.0.0-R2, 2026-11-30): boots with the survey's memory keys (62 GB engine region in the 64 GB alias region, footprint up to 3.6 GB), all four DLC mounted, title, New Game, difficulty select, the opening movie (subsdk0 movie decoder) and free walking in the station; 59.2-59.8 fps almost throughout (dips to 37-38 on two loads), GPU busy p50 5-10 ms; audio at 48 kHz with underruns at the start only; no crash in 3 runs; autosaves written and resumed with Continue; a relaunch reads the pipeline cache and starts without a prepare. The profile offers frame rate caps from 20 to 120 fps (see [Frame rate](#frame-rate)).

**Background pipelines off** (`recommend any pso_async=off` in `game.tsv`): on a first run with them on, the opening scene after New Game (the crystal room with Shinigami) was lit bright green from its first frame; a cold run with them off drew it right, with first-run stalls of up to 0.8 s.

## Frame rate

Unreal steps the game by the time that passed, so a cap changes the frame rate but not the game speed. The game's config caps it at 30 fps (`t.MaxFPS 30`, `rhi.SyncInterval 2`). The profile offers caps from 20 to 120 fps, 60 by default, 90 and 120 experimental: `fps_target 60` writes both by name, and on 1.4.0 the FPSLocker Warehouse rows set `t.MaxFPS` to the cap and turn `r.VSync` off (both addresses checked against this `main`).

Measured on the AYN Thor (Snapdragon 8 Gen 2), Android 13, Turnip 27.0.0-R2, 2026-11-30, from Continue through the train cutscene to a short walk in the first car. Rendered fps: 19.8 at 20, 30.0 at 30, 39.5 at 40, 44.9 at 45, 59.4 at 60, 67-89 at 90 and 67-106 at 120 (the train car is GPU-bound there). Game speed held at every cap: the cutscene took 101-111 s each time and the walk ended at the same spot. Game owned kept the game's own 30. The panel ran at 118.5 to 120 Hz, so 90 and 120 were shown.

## Builds

| Version | Display | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| `v458752` | `1.4.0` | `b9e42653fb44ef2b8eee7989fcce1387` | `c781dd63daf0ddcdb9975da50a198f93` | `2aef2cffb104ee7c9e212fd2f4c731e9` |

The base game (`v0`) is not listed: the update is the package build.

## Shaders

The RomFS is Unreal IoStore: `RC/Content/Paks/pakchunk0-Switch.utoc` / `.ucas` (10.5 GB) beside `pakchunk0-Switch.pak` (4.7 GB), the patch containers `pakchunk0-Switch_0_P.*` and `global.utoc` / `.ucas`. The shaders are inline in the cooked packages (no shader code archives), Oodle-compressed; the split decodes them with the ooz worker (`DM_OODLE_OOZ`). 35,537 unique stage shaders: 8,808 vertex, 25,517 pixel, 1,099 compute, 113 geometry; 32,633 first found in the IoStore container and 1,557 in the pak's `Engine/GlobalShaderCache-SF_GLSL_SWITCH.bin`. 8,808 variation pairs. The split took 88 minutes on the PC (J=8). The Vulkan library is 703.3 MB (2,392.1 MB of SPIR-V before compression).

No `pc_build.tsv` yet: the PC builder refuses this game's Oodle streams until one says `decode oodle` (as Captain Tsubasa 2's, Unreal IoStore with Oodle).

## Rewrite census

From the `v458752` (`1.4.0`) pack:

- `main`: the rewriter found `FMallocBinned3` (Unreal Engine 4.26 / 4.27, constructor call cut at `0x10ca770`), the engine region reserved from `nninitStartup` (`0x10c9f24`), and the console variables `t.MaxFPS`, `rhi.SyncInterval`, `r.Streaming.PoolSize`.
- `sdk`: the AddressRegionManager node-area cut (1 GB to 62 MB) and the 2 MB region alignment matched.

## Memory

The survey's guess for Unreal: 80 MB of system resource in the NPDM, the 64 GB alias region of the Unreal bring-up (`mem_reserve 0x1028000000`, `mem_alias 0x1000000000`); the rewriter cuts the allocator and fits the engine region to the alias region (`dm/tools/ue_malloc.py`, `ue_region.py`). No `mem_used`. Works on the AYN Thor (log: `address region 62.00 GB at alias +0.06 GB`, Unreal heap on a host malloc zone up to 1 GB, footprint up to 3.6 GB in the opening). DRAGON BALL: Sparking! ZERO (same SDK modules) runs with a smaller layout (`mem_reserve 0xF0000000`, `mem_alias 0xC8000000`, `sys_resource 0x1E00000`, `ue_texture_pool 1000`): the fallback if a later scene runs short.

## Add-on content

Four chapter DLC, `0100149019461002` to `0100149019461005`, each with its own IoStore containers (`pakchunk22` to `pakchunk25`, 52 MB to 810 MB). The split read them with the update; every shader key they hold is already in `pakchunk0`, so the table has no DLC-only rows. The pack lists them as add-on content 2 to 5. The standalone *How to Be a Master Detective* (`010025601988A000`) is a separate application and not part of this profile.

## Open

- Played only the prologue (the station, before the train): later chapters, the mystery labyrinth and the DLC chapters themselves were not entered.
- A first-run prewarm seed would let Background pipelines stay on.
- Not tested: Qualcomm's system driver, a 10-minute session.
- SDK 14.3.0: NVN object sizes per peanuts-docs/reference/nvn-objects.md.
- Companion: none.
