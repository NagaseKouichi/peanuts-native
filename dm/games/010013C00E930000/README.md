# Hollow Knight: Silksong (`010013C00E930000`)

Update 1.0.30000 (v655360) over the base game, SDK 20.5.8. Unity 6000.0.50f1 IL2CPP with FMOD (one AudioOut) on NVN. Modules `main`, `subsdk0` (the SDK's movie library, whose `movie::Extractor` demuxes the 27 MP4 cinematics, H.264 and AAC; `Intro_Cinematic.mp4` after a new file) and `sdk`. Plays on the iPhone. On the Mac: the logos, the title, a new file, the intro poem, the opening cinematic with its sound, and Hornet under control in the first two rooms of Moss Grotto (bind, jump, attack), with music and sound, at 60 fps as on the Switch (30 while a cinematic plays, as the game asks); memory flat in play. The base game alone (1.0.27776: another `main`, the same `sdk` and movie module) packs from a derived profile with its own 2,244 shaders and plays the same opening on the Mac with no red line.

## What it needs

| Setting | Where | Why |
|---|---|---|
| Node area cut 1 GB → 62 MB | `dm/tools/sdk_patches.py`, `sdk` build `e01950c5…` (the constructor at `sdk+0x145bec`; the movs at `+0x145bfc` and `+0x145c68`) | Unity 6's address regions start after the node area: +3.00 GB of the alias region in the first room without it, +2.26 GB with it; see [Memory](#memory) |
| `sys_resource 0x1000000` | [`game.tsv`](game.tsv) | the NPDM's 16 MB of system resource: virtual address memory |
| 5 GB guest layout with the hardware pool: `mem_reserve 0x140000000`, `mem_alias 0x118000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | the block of the other Unity games with virtual address memory (256 MB in front + 4.375 GB alias region + 256 MB stack region + 128 MB heap region); the pool is the hardware's (3.2 GB): Unity only reads it through `QueryMemoryInfo`, and nothing maps against it |
| `nn::hid::GetDebugPadStates` | host, `hle_hid.c` (every game) | an `nn::diag` abort in the first frames; see [Services](#services) |
| `shader_groups /Data/=data` | `game.tsv` | everything is under `Data/`: the player's serialized files and the `StreamingAssets` bundles |
| No `pad_layout` (the 2D default) | `game.tsv` | A binds, B jumps, Y attacks; see [Input](#input) and [Open](#open) |

## Frame rate

- 60 fps, as on the Switch. While a cinematic plays the game draws 1280x720 with a window crop and asks for present interval 2 (30 fps).

## Memory

- 16 MB of system resource (virtual address memory) and no heap: Unity 6's `nninitStartup` (`main+0x118cb70`) only calls `QueryMemoryInfo` and `SetMemoryAllocatorForThreadLocal`, so it sets up no StandardAllocator, and nothing aborts at startup as with 2022.3. Unity's own allocator reserves address regions with `nn::os::AllocateAddressRegion` and commits pages with `AllocateMemoryPages` in the alias region.
- **Resolved: the provisional profile's block was far too small.** `main` imports no `SetMemoryHeapSize`, and the provisional profile took that for a game living in its bss (a 1 GB block, 256 MB of alias region) while Unity maps 1.5 GB in the first room. `profile_guess.py` now gives every game with an NPDM system resource the 5 GB block (Absolum and Pokémon Legends: Z-A, heapless too, came out right with it).
- **Current:** the node area still sits at the start of the alias region, so it takes the cut: without it the high-water mark was +1.00 GB at `nninitStartup` and +3.00 GB in the first room of play; with it +2.26 GB, 1.51 GB mapped.
- Measured on the Mac: resident about 2.1–2.15 GB and 1.25 GB of GPU memory, flat for 100 s of play.
- BALL x PIT ([010086A022444000](../010086A022444000/README.md), Unity 6000.0.62f1, SDK 20.5.19) takes its memory the same way and needed only the same cut on its `sdk` build.

## Services

- **Resolved: an `nn::diag` abort with Result 0x2aca in the first frames of `nnMain`** (`bt: sdk+0x514580 main+0x1296c64 …`). `main+0x1296c60` calls `hid::GetDebugPadStates(states, 16)` every frame, and the SDK's own reads a debug pad resource nothing initialized (module 202, hid). The host had only the single-state `GetDebugPadState`; the history form now answers every requested entry as not connected, newest first with consecutive sampling numbers (`hle_hid.c`).

## Input

- A binds, B jumps, Y attacks (the game's own prompts name A and B). It stays docked at 1920x1080 with the 2D pad layout. Whether it reads touch in handheld mode has not been tried.

## Files and shaders

- Nearly everything is in 2,068 Addressables bundles (`StreamingAssets/aa/Switch`).
- 2,450 stage shaders: 1,189 vertex, 1,193 pixel, 67 compute and one geometry shader (which does not build), 11 of them the player's own GLSLC outputs in `main`.
- The bundles carry their type trees (they report the engine version `0.0.0`, Unity's stripped version string), so `unityfs.py` read Unity 6's `Shader` objects with no layout written out.

## Mac routes

- From a fresh save, `DM_KEYS="f1600:A,f1900:A,f2200:A,f2500:A,f2800:A,f9400:A~1.5,f9700:LLeft~60,f9800:B~0.5*60/50,f9830:Y*60/50"` starts a new file in slot 1, plays the poem and the opening cinematic (control at about frame 9,200), binds, and walks left into the second room (its "B Jump" prompt), jumping and attacking as it goes.

<!-- PEANUTS begin: Android -->
## Tested on Android

The test app with this profile only (`-PnxGames=010013C00E930000`), the pack made on a Mac from the `.nup` of the base and the update; the build IDs are the `build` row's (`main` `fc9ea4cc…`, `subsdk0` `c89c804f…`, `sdk` `e01950c5…`). The rewrite cuts nothing in `main` or `subsdk0`; `sdk` gets the SDK-wide function-matched cuts. All 2,450 shaders translate, the geometry shader among them, and pass `spirv-val` (Vulkan 1.3); the library is 5.4 MB. Of what a readiness row could ask for, it needs shader draw parameters (all 1,189 vertex modules), the geometry shader feature (1 module) and storage image writes without format (1 module) (`dm/tools/library_caps.py` on the v655360 Android library, 2,450 modules: 1,189 vertex, 1,193 pixel, 67 compute, 1 geometry); 8 modules use subgroup ballot, shuffle and vote, and none uses more than Vulkan's minimum shared memory.

| Device | Driver | Readiness | Result |
|---|---|---|---|
| Retroid Pocket Flip 2 (Snapdragon 865, Adreno 650, 7.5 GiB, Android 13) | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; package 26.3.0-T30-1.4.359; driver version 0x6802063; Vulkan 1.4.359) | passes | a new save played by hand to the first bench, the first boss and several cinematics: about 17 minutes, 60 fps median (frame time p50 16.7 ms, p95 window 18.8 ms; slowest 788 ms and 744 ms at loads), 0.03 % of frames dropped, footprint 2.04 GB peak, no crash |
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000, 512.676; Vulkan 1.3.128) | passes: no placed maps, so guest memory goes through the exported-memory alias | with `push_desc_qcom_old off`: a new save played by hand through the first boss, no artefacts: about 6 minutes, 60 fps median (frame time p50 16.67 ms, p95 window 18.0 ms), 0.06 % of frames dropped, footprint 1.46 GB peak, no crash and no `[RED]` line |
| AYN Odin 2 | Turnip T30 (as above) | passes | the save played by hand from the first boss's bench to the first bench bought: 28.6 minutes without a break, 60 fps median (frame time p50 16.67 ms, p95 window 18.7 ms; slowest 513 ms at the first load), 0.04 % of frames dropped, footprint 2.1 GB typical and 2.36 GB peak, thermal status 0, no crash and no `[RED]` line. An earlier run of 7 minutes took in the first boss, a bench, a long pause, and sleep and wake, with the same numbers |

Cinematics play at 30 fps, as the game asks, and the game at 60. Input was the Odin 2's built-in controls; the touchscreen was not used.

**Push descriptors on Qualcomm's driver before 512.800.** With push descriptors on (the default), the Odin 2's Qualcomm driver showed brief lighting artefacts in play; with `DM_VK_PUSH_DESC=0` in `env-010013C00E930000.txt` the same stretch showed none, and with the line removed they came back. Turnip showed none with push descriptors on. The profile asked for `push_desc_qcom_old off` (draw and compute layouts took descriptor sets on that driver only), as Untitled Goose Game and Sea of Stars did; since 0.1.11 the replay's rule for Qualcomm's driver before 512.800 (descriptor writes one thread at a time, `DM_VK_DESC_LOCK`) replaces the profile's `push_desc_qcom_old off` for every game (the log says `[auto] DM_VK_DESC_LOCK=1`), not yet checked on this game ([rendering.md](../../../peanuts-docs/reference/rendering.md#push-descriptors-corrupt-deferred-ubo-updates-inside-a-render-pass-on-qualcomms-driver-android)). It cost no CPU here: command recording took 2.10 ms a frame (median) both ways. The artefacts were too brief to catch in a screenshot.

**Frame rate.** The game asks for 60 fps and held it on both devices and both drivers; the profile offers no cap. The game has no on-screen timer and the host has no game-speed line for it, so game speed is not measured (see Open).

On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

**Frame rate on an AYN Thor** (Turnip 27.0.0-R2, 120 Hz panel, 2026-11-30): the profile offers caps 30 to 120 (`present_interval display`, `fps_limit 60`, `fps_limit_max 120`, `fps_limit_min 30`). Each cap a new game from the poem to the Moss Grotto wake-up: 30 ran 29.9 fps (p50 33.4 ms), 60 ran 59.3 (16.9 ms), 120 ran 118.6 (8.4 ms); through the app, Game owned keeps the game's own interval, 60 fps here (the launcher passes `DM_PRESENT_INTERVAL=game`; checked through the app on Hollow Knight, not yet on this game; an earlier 118.5 fps reading came from a test override, not the app). Game speed: the time to the "ACT 1" card was the same at 30, 60 and 120 (123 to 124 s) and the scripted wake-up kept its timing, so the game keeps its speed; at 20 the opening cinematic took 33 % longer, so caps start at 30. <!-- PEANUTS -->

**Memory.** The peak footprint was 2.04 GB on the 7.5 GiB Flip 2 and 2.36 GB on the 11.0 GiB Odin 2 (Turnip; 1.46 GB on Qualcomm's driver).

**Fast Prepare.** [`shader_files.tsv`](shader_files.tsv) names the 20 of 2,118 RomFS files that hold shaders. On a Mac, a full split of 1.0.30000 (with `DM_SPLIT_FILES`) took 10.7 s and a targeted one (`DM_SPLIT_TARGETED=1`) 1.9 s; both found the same 2,450 shaders and wrote the same `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv`, byte for byte, and the targeted split's tables are the profile's.

<!-- PEANUTS end -->

## Found on this game

General host changes first needed here; each applies to every game:

- **`hid::GetDebugPadStates`**, the history form (`hle_hid.c`): [History reads fill every requested entry](../../../peanuts-docs/reference/services.md#history-reads-fill-every-requested-entry).
- **Unity 6 memory with no StandardAllocator and no heap**, and the NSP script's 5 GB block for every game with an NPDM system resource (`profile_guess.py`): [Unity 6 takes its memory with no StandardAllocator and no heap](../../../peanuts-docs/reference/memory.md#unity-6-takes-its-memory-with-no-standardallocator-and-no-heap), [dm/games/README.md, Adding a game](../README.md#adding-a-game).
- **Unity 6 `Shader` objects** read from the bundles' own type trees: [Unity 6 Shader objects](../../../peanuts-docs/reference/shaders.md#unity-6-shader-objects).

## Builds

| Version | SDK | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| 1.1.33182 (`v786432`), the package | 20.5.21 | `cef8a524ed1f33d8760115f2af05d94c` | `a870a783a09f57256d3630b73485398e` | `c668ae02ea221e429677aa61d3dab7c6` |
| 1.0.30000b (`v720896`) | 20.5.8 | `fc9ea4ccc955d5799f37752b2d730b31` | `c89c804fc3b26757661a70fc125aa923` | `e01950c58e17b080c90494784ea1dd29` |
| 1.0.30000 (`v655360`) | 20.5.8 | the same | the same | the same |

## Open

- The pad layout disagrees: the profile has no `pad_layout` (the default `simple`, 2D) and the notes say 2D, but README.md's touch-controls paragraph does not list this game among those that start in 2D.
- Whether it reads touch in handheld mode has not been tried.
- The one geometry shader does not build. <!-- PEANUTS --> On Android it translates and passes `spirv-val` (see Tested on Android).
- <!-- PEANUTS --> **Android, not checked.** Game speed (the game shows no timer and the host has no speed line for it); a run killed by Android and resumed; the touchscreen and remapped controls; Qualcomm's own driver on the Flip 2; phones with less than 7.5 GiB `totalMem`; areas past the first bench bought; on 1.1.33182, the Qualcomm system driver, loading a 1.0.30000/1.0.30000b save, areas past Moss Grotto, and a live device rebuild of 1.0.30000/1.0.30000b against the union shader tables.

## Update 1.0.30000b

Update 1.0.30000b (`v720896`) carries the same three modules as 1.0.30000 (`main` `fc9ea4ccc955d5799f37752b2d730b31`, `subsdk0` `c89c804fc3b26757661a70fc125aa923`, `sdk` `e01950c58e17b080c90494784ea1dd29`), and its targeted split gives the profile's tables byte for byte. The profile registers it as a second build row and as the package version; both versions share one shader set, so `shader_versions` lists both.

Tested on the AYN Thor (Snapdragon 8 Gen 2, Adreno 740, 16 GB, Android 13) with Turnip T30 (26.3.0): built on the phone from a 1.0.30000b dump, a new game started, the title (1.0.30000 shown), the opening and Moss Grotto at 59.5 fps, no frame over 17 ms. Not run: a save from an earlier version, areas past the first room, the system driver.

## Update 1.1.33182

Update 1.1.33182 (`v786432`) upgrades the engine to Unity 6000.0.61f1 IL2CPP and SDK 20.5.21, with new `main` (`cef8a524ed1f33d8760115f2af05d94c`), `subsdk0` (`a870a783a09f57256d3630b73485398e`), and `sdk` (`c668ae02ea221e429677aa61d3dab7c6`; the same `sdk` and movie module builds as Hollow Knight 1.5.12620). The `sdk` build matches the SDK-wide `AddressRegionManager` 1 GB to 62 MB node-area cut automatically at `+0x145d0c` and `+0x145d78`; no fixed `sdk_patches.tsv` row is needed.

**Shaders.** Because of the Unity upgrade, 1.1.33182 produces 2,580 stage shaders (67 compute, 1 geometry, 1,258 pixel, 1,254 vertex; 1,250 pairs; 11 in `main` shared with 1.0.30000 and 2,569 new in `Data/`). The profile's `shader_map.tsv` (5,019 rows), `shader_facts.tsv` (133 rows), `shader_pairs.tsv` (2,435 rows), and `shader_files.tsv` (25 files) hold the union of 1.0.30000/1.0.30000b and 1.1.33182 (`shader_versions v655360 v720896 v786432`), with `shader_optional.tsv` naming the 2,439 keys present only in 1.0.30000/1.0.30000b and the 2,569 keys present only in 1.1.33182. On PC, a full split of 1.1.33182 took 19.59 s and a targeted split (24 of 2,278 RomFS files) took 5.42 s, matching all four tables byte for byte; `shader_split.profile_differs` also matches the original 1.0.30000/1.0.30000b tables against the union.

**Tested on Android (1.1.33182).** AYN Thor (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13, 117.88 Hz panel) with Turnip 27.0.0-R2 (Mesa 27.0.0-devel git-2648b2059f, Vulkan 1.4.367, driver version `0x6863063`), imported and prepared on the device from base `v0` NSZ + update `v786432` NSP (`PN_BUILD_ID=CEF8A524ED1F33D8...`). On-device rewrite took 1 min 7 s, targeted split 15 s (24 of 2,278 files), and shader translation 5 s (2,580/2,580 ok, 2,662 modules all valid for `spirv-val --target-env vulkan1.3`, 6.0 MB library). New game from an empty save: title screen (`1.1.33182` shown), intro poem, `Intro_Cinematic.mp4` movie playback, and 10.94 minutes of active player-controlled play in Moss Grotto (binding, walking, jumping, attacking, exploring rooms) with 0 `[RED]` lines and no crash. SurfaceFlinger frame pacing per cap: 30 fps cap ran 29.77 fps (p50 33.59 ms, max 33.60 ms); 60 fps cap ran 58.94 to 59.17 fps across six 126-frame windows (p50 16.96 to 16.97 ms, p95 16.97 ms, max 25.45 ms; GPU busy p50 2.00 to 2.05 ms); 120 fps cap ran 117.86 fps (p50 8.48 ms, max 8.49 ms; GPU busy p50 2.11 ms). Memory footprint: median 2,275 MiB, peak 2,295 MiB (GPU memory peak 1,009 MiB), thermal status 0. Audio: 120,000 callbacks (2 underruns, 35.0 ms zero-padded in the initial boot block; 0 underruns and 0.0 ms zero-padded across all remaining 118,000 callbacks through the cinematic and gameplay). Fresh-cache pipeline count: 141 pipelines made, 74 prewarm keys (`vk_pipelines.keys`). Not checked: the Qualcomm system driver, loading a 1.0.30000/1.0.30000b save on 1.1.33182, areas past Moss Grotto, and a live device rebuild of 1.0.30000/1.0.30000b with the union tables.
