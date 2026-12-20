# TRIANGLE STRATEGY (`0100CC80140F8000`)

Update 1.1.1 (v262144) over the base game, SDK 12.3.2 (the same `sdk` and movie builds as OCTOPATH TRAVELER II). Square Enix / Artdink, Unreal Engine 4.27.0 (`SDK MW+EpicGames+UnrealEngine-4_27_0`): everything in one pak (`Newera/Content/Paks/Newera-Switch.pak`, 5.85 GB), NVN, PhysX, CRIWARE sound (a 6-channel AudioOut beside the audio renderer), the title's background movies through the SDK's movie module. Modules `main`, `subsdk0` (the movie module) and `sdk`. 60 fps (30 on the Switch) by the host's write of Unreal's present interval.

Status: brought up on the Mac on 2026-11-02: the update notice, the title and its background movies, a new game, the narrated opening, the prologue's scenes and world map, the first battle (Wolffort Harbor: moving the camera, attacks, a fire spell, enemy turns, level ups, its tutorials), the quicksave and its load. At a steady 60 fps (frame time p50 16.7 ms, p95 about 17 ms) with sound. The battle's last enemy was not reached, so the end of a battle and everything after it are untested. No IPA has been built and nothing has run on an iPhone.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `depth_mode zero` | [`game.tsv`](game.tsv) | the game sets near = 0 at startup (log: `depth mode near=0`), so the pipeline bases made before it runs take the `main0_z` vertex entries |
| `fps_target 60` | `game.tsv`, `hle_fpslock.c` | the host writes 1 into `rhi.SyncInterval`, which the game sets to 2; see [Frame rate](#frame-rate) |
| FMallocBinned3 constructor call cut, with gate `OBS_UE_MALLOC` | the rewriter's engine-wide rule (`dm/tools/ue_malloc.py`), no build ID | the host's allocator runs Unreal's heap (`hle_uemalloc.c`); see [Memory](#memory) |
| Engine region given what the alias region has room for, 2.81 GB: gate `OBS_UE_REGION` on the store of its size, `main+0xd18fd0`, and `main+0xd18fdc` made `mov x1, x8` | the rewriter's engine-wide rule (`dm/tools/ue_region.py`), no build ID; the host's room (`hle_svc.c`) | Unreal's `nninitStartup` reserves 62 GB by default; see [Memory](#memory) |
| Node area cut 1 GB → 62 MB, regions aligned to 2 MB | `dm/tools/sdk_patches.py`, the SDK-wide rules on `sdk` build `5bcf525f…` | the same `sdk` as OCTOPATH TRAVELER II |
| 3.75 GB guest block: `mem_reserve 0xF0000000`, `mem_alias 0xC8000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | the layout of the other Unreal 4.27 games: alias region = node area + the engine region + 256 MB for regions made later |
| `sys_resource 0x5000000` | `game.tsv` | the NPDM declares 80 MB of system resource |
| `pad_layout full` | `game.tsv` | the 3D layout: the right stick turns the battle camera. It plays with the controller, so it stays docked (1920x1080) |
| `shader_groups ShaderArchive-Global-=global ShaderArchive-=game` | `game.tsv` | the two shader code archives: the engine's global shaders and the game's material shaders |

## Frame rate

- **Current:** 60 fps (30 on the Switch). The game sets `rhi.SyncInterval` to 2; the host writes 1 whenever it does (`main: Unreal rhi.SyncInterval … 2 → 1 vsyncs`).
- The same scripted route at 30 and at 60 fps (`run/ab.sh`, frame time p50 33.3 → 16.7 ms) showed the opening narration's map at the same stage in shots at 70, 80, 90 and 100 s: the game steps by the time that really passed. Battles were played at 60 fps but not compared with 30. `DM_FPS_TARGET=30` keeps the game's 30.

## Memory

- **Current: a 2.81 GB engine region in a 3.75 GB block.** On the Mac, through the title, the prologue and the first battle: the alias region mapped up to +1.25 GB of 3.12 GB, the Unreal heap up to 1.00 GB, 3.75 GB resident with 1.86 GB of Metal allocations.
- **Open: a step of about 730 MB of Metal allocations in the battle.** Around frame 67,000 of one run, per-frame arena blocks went from 40 to 169 in a stretch with many geometry draws, taking the run to 4.3–4.5 GB resident and 2.6 GB of Metal allocations. It then stayed flat for the 33,000 frames to the run's end, so it is no leak, but what asked for it is not known, and it may matter on the iPhone.
- **Resolved: an abort at boot in the 3.75 GB block** (`nn::diag` abort from `main+0xd0f130`, just after the NVN device starts), while the provisional 64 GB alias region booted. The rewriter did not recognise this build's reservation, where x1 is set from the constant after the store of the size, so the engine asked for its whole 62 GB. The rewrite said so in a `[RED]` line: [Unreal's engine address region and its options](../../../peanuts-docs/reference/memory.md#unreals-engine-address-region-and-its-options).

## Files and shaders

- The update (1.23 GB) is a delta over the base RomFS, so the merged extraction holds the whole game. The two shader code archives are in the pak (`ShaderArchive-Global-SF_GLSL_SWITCH.ushaderbytecode`, 29 MB, and `ShaderArchive-Newera-SF_GLSL_SWITCH.ushaderbytecode`, 693 MB decoded), each shader LZ4-compressed, so `uepak.py` decodes them and no host run is needed.
- Shaders: 25,887 unique (4,017 vertex, 21,108 pixel, 694 compute, 68 geometry). The game has no PC version in this repository, so the facts table holds only compute group sizes.
- Prewarm list ([`pso_manifest.tsv`](pso_manifest.tsv), 2,439 lines): recorded on the Mac with prewarm off over the boot, the title and its movies, a new game, the prologue into the first battle, turns of that battle with attacks, and a load of its quicksave. From an empty save with it and `DM_PSO_PREPARE=1`, the route to that battle's opening dialogue built nothing on demand (an empty `pso_user.tsv`). The prewarm counts its 8 geometry variant lines (`_bg3`, `_bgv`) as not in the shader map, though their base shaders are there; OCTOPATH TRAVELER II's list has such lines too.

## Input

- The update notice on a fresh save closed with B and not with A. A turns a help page and B closes it; on the first battle's move tutorial B is greyed out on its first page. Plus opens the skip prompt in scenes that can be skipped (the battle's opening dialogue cannot). A dialogue choice shows no cursor at first: press a direction, then A.
- A battle's command menu: A on a unit's square opens it; with the cursor on another square A gives `Simulation`, a preview in which nothing can be issued, and B twice returns to the unit.

## Mac routes

The work folder's `run/` has `host.sh` (copies a host to `build/tshost`), `boot.sh <log> [seconds] VAR=…`, `seq.sh` / `see.sh` / `mash.sh` (presses and shots), `stop.sh`, `to_battle.sh` (blind route from an empty save to the first battle's opening dialogue, about 9 minutes), `to_load.sh` (from a save with a quicksave back into that battle), `fight.sh` (attack and end-turn cycles), `ab.sh` (the frame-rate comparison) and `rec.sh` (recording the prewarm list). `run/save_ref` holds a quicksave in the first battle. There is no [`smoke.tsv`](../README.md) yet.

## Found on this game

General changes first needed here; each applies to every game:

- **The engine region's size set again after its store** (`dm/tools/ue_region.py`, `patch_nso.py`): [Unreal's engine address region and its options](../../../peanuts-docs/reference/memory.md#unreals-engine-address-region-and-its-options).
- **Movies into BGRA8 client textures** (`hle_movie.c`, `md_out_tex`): [A BGRA8 client texture gets its movie with red and blue swapped](../../../peanuts-docs/reference/movies.md#a-bgra8-client-texture-gets-its-movie-with-red-and-blue-swapped). The title's great hall had blue torches and a blue floor circle before it, warm ones after.

On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

## Android

PEANUTS: this profile is Banana Native's. Android adds two `game.tsv` keys (`fps_modes 20,30,60` and `recommend any pso_async=off`, both below; `push_desc_qcom_old off` until 0.1.11) and `shader_files.tsv`; no shader table or code changed. Packed on macOS from update 1.1.1 (v262144) over the base game. The PC builder refuses the game (its map has `/ue_shaders/` rows and it has no `pc_build.tsv`), but its two shader code archives are LZ4 only (1,540 + 24,964 entries, no Oodle): `uepak.py job` and `finish` decode them in under a second, and with `DM_UE_SHADERS` set to that folder the full split (32 s, every RomFS file including the 6.3 GB pak) and the targeted split (4 s) both give the profile's `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv` byte for byte (25,887 shaders). `shader_files.tsv` holds no RomFS file: every shader comes from the decoded archives. The pack has no `[RED]` line and every SPIR-V module passes `spirv-val`.

### Tested on

| Phone | Driver | What ran | Result |
|---|---|---|---|
| AYN Thor (Snapdragon 8 Gen 2, Adreno 740, 12 GB, Android 13) | Turnip 27.0.0-R2 | 2026-11-29, `dev` at 9d4bd345, empty pipeline cache, no seed: the update notice, the title, a new game, the narrated opening, the prologue's scenes and world map, the first battle (Wolffort Harbor) to its end, 19 minutes | 59.7 to 60.0 fps throughout (last window: frame time p50 16.8 ms, p95 18.9 ms, slowest 22.8 ms); 987 graphics and 33 compute pipelines, none failed, 43 made on the frame path; no crash |
| the same | Turnip 27.0.0-R2 | 2026-11-29, warm: the opening again, then every offered cap for 35 s each (below) | the opening map drawn in full; peak 2.98 GB resident (`VmHWM`), about 1.4 GB of it graphics |
| the same | Qualcomm 512.676.53 (build 69e13475cb) | 2026-11-29, `dev`, empty cache, as the profile was before this change (push descriptors on) | crashed when the first scene loaded (see Open); the same crash in 4 of 4 earlier runs on `main` (2026-11-28), within 40 s to 3 min |
| the same | Qualcomm 512.676.53 | 2026-11-29, `dev`, empty cache, `DM_VK_PUSH_DESC=0` (what `push_desc_qcom_old off` sets): the opening, the Wolffort scenes, the first battle, 11.5 minutes | no crash; median 53 fps (frame time p50 17.6 ms), 46 fps in parts of the battle; the character sprites and the trees are not drawn (see Open) |

### Frame rate

- Method C (`FPS-METHODS.md`): the host writes Unreal's `rhi.SyncInterval` by name; the game steps by elapsed time. The profile's `fps_target 60` holds at the start of a game (`main: Unreal rhi.SyncInterval (game thread) 2 → 1 vsyncs (game profile fps_target)`) since 0e2a39d66.
- Measured on Turnip 27.0.0-R2 (2026-11-29), each cap set from the in-game panel while a scene played, about 35 s each; game speed is the host's own reading (`game … of real time`):

  | Cap | Rate | Median frame time | Slowest | Game speed |
  |---|---|---|---|---|
  | 60 (the default) | 59.7 to 59.9 fps | 16.8 ms | 24.6 ms | 0.99 |
  | 30 | 29.9 fps | 33.5 ms | 44.6 ms | 1.01 |
  | 20 | 19.9 fps | 49.8 ms | 386.9 ms | 0.96 |
  | 15 | 15.0 fps | | | 1.00 |
  | Game owned (the game's 30) | 29.9 fps | 33.5 ms | 80.3 ms | about 1.0 |
  | 45 | 59.8 fps: not held | 16.8 ms | 22.9 ms | 0.99 |
  | 40 | 29.9 to 59.8 fps: not held | 16.8 ms | 105.8 ms | 1.00 |

- 45 and 40 cannot be held: Unreal's interval counts whole vsyncs, and the host says so (`rhi.SyncInterval cannot hold 45 fps (whole vsyncs only): left as the game sets it`). `fps_modes 20,30,60` takes them off the lists; 15 held too but is not a rate `fps_modes` can list. At 20 the game set its own interval back four times in 35 s and the host wrote it again, hence the slowest frames there.

### Open

- **A first launch with no pipeline cache draws the opening map white with `pso_async=on`.** On the narrated map ("The Kingdom of Glenbrook …") only the castle on the right and the frame are drawn over white; with a warm cache the whole map is (0 draws skipped). The cold run skipped 29,157 draws waiting for pipelines (5,763 by that scene, the longest wait 3,046 ms): the case in [A draw skipped for its pipeline left a result the game kept](../../../peanuts-docs/reference/rendering.md). `recommend any pso_async=off` (`DM_VK_PSO_ASYNC=0`) fixes cold-start rendering on both Turnip and Qualcomm 512.676.53 (verified on AYN Thor with empty cache and no seed, 2026-11-30: Background pipelines defaults to off as Recommended, opening map draws cleanly from frame 1, at the cost of one-time cold-start compile stutters — 192 PSOs / 8.15 s total on Turnip, spikes up to 1.8 s on Qualcomm — before settling at 56–60 fps). The keys files of both drivers' cold runs are attached to the pull request for the seed: a Turnip seed (533 keys, `vk_prewarm.py seed`, tried locally and not committed) removes the cold-start compile stalls on Turnip (0 pipelines made on the frame path through the opening map), while Qualcomm's driver before 512.800 forces `DM_VK_PREWARM=0` so `pso_async=off` is still needed there and for unseeded scenes.
- **Qualcomm 512.676.53, push descriptors on: SIGSEGV in the driver.** `vulkan.adreno.so+0x1ed124` (once `+0x1ed17c`), a read at `0xa8`, from `vkCmdPushDescriptorSetKHR` on `vk-enc` (once) and from `vkUpdateDescriptorSets` on `vk-replay` (four times); no GPU fault in the kernel log. A local diagnostic that printed each thread's last descriptor call in the crash report found no null descriptor in the crashing call, and a check of every write against destroyed images, views, buffers, samplers and reset descriptor pools found no stale handle. With `DM_VK_ENC=0` there was no driver crash in 10 and 16 minutes (two runs on `main`); with `DM_VK_PUSH_DESC=0`, none in 11.5 minutes on `dev`. The profile set `push_desc_qcom_old off` therefore (it cost replay time on this driver, the frame rates above). The crash is at one address reached from both descriptor calls on two threads, so since 0.1.11 the replay's rule for Qualcomm's driver before 512.800 (descriptor writes one thread at a time, `DM_VK_DESC_LOCK`) replaces the profile's `push_desc_qcom_old off` for every game on that driver ([rendering.md](../../../peanuts-docs/reference/rendering.md#push-descriptors-corrupt-deferred-ubo-updates-inside-a-render-pass-on-qualcomms-driver-android)); not yet run on this game.
- **Qualcomm 512.676.53: character sprites and trees are not drawn.** Their ground shadows are. Reproduced in a frame capture and `nxreplay` (with every pool placed at Initialize, as the replay then did, and `DM_VK_PSO_ASYNC=0` on this Thor): on Turnip the replay matches the live frame to 3 pixels, on Qualcomm the 9 characters and every tree are missing with all 918 draws made. Skipping on Turnip only the characters' two pixel shaders (`0f6dcbe7bd609fe5`, `ed397c69d2faf01a`) gives Qualcomm's picture; the trees are the 74 draws whose vertex shader reads one 512x512 texture (pixel shaders such as `60c363b929b67207`). `DM_VK_RT_LOG` shows the same state, textures and vertex data on both drivers. Each character is drawn twice: a depth pre-pass (vertex `5222e6af7e425d00`, pixel `0f6dcbe7bd609fe5`: depth write on, compare 6, two textures read for its cut-out) in a render pass **with no colour attachment**, then the colour pass (vertex `6be7c85250d05183`, pixel `ed397c69d2faf01a`) with depth compare EQUAL and no depth write. This looks like the driver bug of 46b681a9 (a draw that writes no colour gets wrong varyings) in a pass that has no colour target, which `DM_VK_DEPTH_ONLY_BLEND` (on in these runs) cannot reach. Not changed by `DM_VK_PUSH_DELTA=0`, `DM_VK_TBUF=0`, `DM_VK_TBUF_GW=0`, `DM_VK_VIN_DYN=1`, `DM_VK_SUBGROUP_GS=0`, `DM_VK_INSTANCE=0` or `DM_VK_GS_FILL=0`; `DM_VK_OCCLUSION=0` drew the scene blown out with a `CP opcode error` in the kernel log, and `DM_VK_DYN_FILTER=1` hung the GPU in the replay.
- **Once, on `main` with `DM_VK_ENC=0`, a SIGSEGV in the game's own code** after about 10 minutes on Qualcomm's driver (`main+0x1e6a734`, a read at `0x8`, on the game's render thread). Not seen again, not seen on Turnip; not looked into.
- **Stalls:** one frame of about 3.9 s right after the start of a cold run, as in OCTOPATH TRAVELER II, and a few frames of 0.4 to 0.6 s in 19 minutes.
- On Turnip 27.0.0-R2 the kernel log has `kgsl: CP: AHB bus error` about twice a second, as with OCTOPATH TRAVELER II on the same driver; nothing visible comes of it.
- **Checked with this profile in the test app:** the in-game panel offers Game owned, 60, 30 and 20.
- **Not checked:** anything after the first battle's results; loading a save; a cold first launch with a seed beyond the opening map; Qualcomm's driver with the replay's descriptor lock (`DM_VK_DESC_LOCK`, which replaced `push_desc_qcom_old off`); a companion (there is none).
