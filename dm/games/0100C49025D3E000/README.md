# EA SPORTS FC 27 (`0100C49025D3E000`)

Update 1.8d.310c (v393216), SDK 22.2.0, on NVN (API 55.15). **Frostbite** 2025.1.2 (`Info_Nx_retail.BuildSettings`): its data in superbundles (`.toc` tables, `.cas` files, Oodle Leviathan), its NVN renderer in an NRO the game loads at run time, `Engine.Render.Core2.PlatformNvn.nro` (with its symbol file `.nrs` beside it in the RomFS). Modules `main` (185.6 MB of text) and `sdk`; the NRO is collected from the RomFS and rewritten like them.

On the Mac (2026-10-29): the accessibility settings, the EA SPORTS and FC 27 logos, the title, the offline notice (no EA servers), the user agreement, the favourite-team setup, the main menu over its 3D training ground, Kick Off, and a Classic Match (Atlanta United v Orlando City at Mercedes-Benz Stadium): the stadium and crowd, the pre-match presentation (tifo, coaches, line-ups), kick-off, and the first half and into the second (67 minutes of match time) played with the pad (passing, shooting, a goal for Orlando, a corner, the in-game tactics tutorial). The game runs at 30 fps on the Switch; here menus and the match run at 60 ([Frame rate](#frame-rate)): frame time p50 16.7 ms, the match clock at its 30 fps rate. Resident memory stays at about 3.5 GB, GPU allocated 1.9 GB.

## Status

Plays on Android and on the Mac at 60 fps (the game's own 30 on the Switch).

- 1.8f.2caf (the package build), AYN Thor, Turnip 27.0.0-R2 (2026-12-05): a whole first half of a Classic Match with no crash, median 58.5 fps in five-second samples, dips to 30-45 at loads ([Android bring-up](#android-bring-up)). Manager Career's 3D manager draws correctly with igawa6/peanuts-native#2447.
- The 1.8f.2caf regulator now comes from this profile's `fps_lock` row instead of `hle_fpslock.c`. AYN Thor, Turnip 27.0.0-R2 (2026-12-10): the row is found (`1 engine frame-limit row of the profile for build 731ae9fe… (fps_lock)`) and the regulator goes 30 → 60; menus at 59.5-59.7 fps and a Classic Match at 59.6-59.8 fps in five-second samples (two dips to 47-49 of about 20 s, at the match intro and a goal's close-up), no crash in about 8 minutes. That run also showed the simulation rate left at 30 ([Found on this game](#found-on-this-game)), which #2448 fixes.
- On the system driver the menus run, then the GPU driver crashes loading a match (Open).
- 1.8d.6523 and 1.8d.310c: a Classic Match at 59.7-59.9 fps on Turnip R5 (Android) and at 60 on the Mac. 1.8d.f570: not run on the phone.

## Tested on

- AYN Thor: Snapdragon 8 Gen 2 (Adreno 740), 16 GB, Android 13.
- Drivers: Turnip 27.0.0-R2 and v26.2.0 R5; the Qualcomm system driver (build of 12/27/23, before 512.800), which crashes in a match load.
- The Mac host (1.8d.310c, 2026-10-29).

## Builds

| Version | Module | Build ID |
|---|---|---|
| 1.8d.310c (v393216, no `build` row) | `main` | `a48c0de3bc353efa0e4d359bde05ef24` |
| 1.8d.6523 (v458752) | `main` | `570dc9f1750fa7ea9df20b95b482d039` |
| 1.8d.f570 (v524288) | `main` | `464512b32a94dd3b6517a5b5d711d0d0` |
| 1.8f.2caf (v655360, the package) | `main` | `731ae9feaa0c8856657f5123951cf2d2` |
| every build above | `sdk` | `fed212d6e0963706f9f4b16ea5d65879` |

## What it needs

| Setting | Where | Why |
|---|---|---|
| 7 GB block with a 5.25 GB alias region: `mem_reserve 0x1c0000000`, `mem_alias 0x150000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | [`game.tsv`](game.tsv) | Frostbite reserves its arenas as address regions ([Memory](#memory)); the heap region keeps the 1.25 GB the heap check measured (`main` asks for a 1.19 GB heap) |
| `sys_resource 0x600000` | `game.tsv` | the NPDM declares 6 MB of system resource: virtual address memory |
| `shader_key_skip 0x7d0+0x18` | `game.tsv` | the renderer's control-block cache ([Shaders](#shaders)) |
| `shader_groups /Data/=data /Patch/=patch` | `game.tsv` | the shaders are in the base data's and the update's cas files |
| [`dual_want.tsv`](dual_want.tsv) | profile | the pixel shaders blended with their output 1 as the second source (dual-source blending): six of a match, noted with `DM_NVN_DUAL_WANT`, and, named by the Vulkan replay's red line, the manager creation's 3D head (`b5aae7280a615617`) and one of the title's stadium scene (`1029fc461a009a04`) |
| `fps_target 60`, `present_interval display` | `game.tsv` | 60 fps: the host sets Frostbite's simulation rate and the game's frame regulator ([Frame rate](#frame-rate)); the game's present interval 2 is ignored |
| the node-area cut on `sdk` `fed212d6…` | [`dm/tools/sdk_patches.py`](../../tools/sdk_patches.py) SDK-wide rules | SDK 22's AddressRegionManager takes 1 GB of the alias region as its node area ([The SDK's address-region node area](../../../peanuts-docs/reference/memory.md#the-sdks-address-region-node-area)); the SDK-wide rule's implementation 6 gives this build the cut (its row was removed on 2026-10-30, as the rule gives the same cuts) |

## Files

- RomFS: 197 files, 31.8 GB, nearly all in `Data/NX` (the base game's superbundles and 18 install chunks of cas files) and `Patch/NX` (the update's); `Data/layout.toc` names the install chunks, `Data/initfs_NX` is encrypted (the game decrypts it). 83,325 bundles in all. `Scripts/BootIni/MemoryInit.ini` sets the engine's arenas; `oo2tex.key` is Oodle Texture's.
- The save is one container written through `save commit` lines; the game asks the accessibility settings on every start so far.

## Shaders

- **Current:** 7,873 shaders (1,520 vertex, 3,131 pixel, 3,222 compute) from the 10,401 `CompiledBytecode` resources of the bundles: [CompiledBytecode resources in Frostbite superbundles](../../../peanuts-docs/reference/shaders.md#compiledbytecode-resources-in-frostbite-superbundles). The split decodes them with the game's own Oodle in the Mac host in about 30 s. All translate and compile for the Mac.
- **The control-block cache:** `fb::ShaderPlatformDataNvn` (renderer NRO) copies each shader's code into its pool and keeps one copy of each control section in a cache keyed by a hash that leaves out GLSLC's compile information (`s_controlBlockCacheMutex`), so a program gets the control section of the first shader with the same rest: at run time +0x7d0..+0x7e7 name another shader. Without `shader_key_skip`, 10 of the first menus' programs were not in the map (their code areas were the files', their control sections another resource's); with it the 10,342 keys are 7,873 shaders ([Control sections shared among shaders that differ only in their compile information](../../../peanuts-docs/reference/shaders.md#control-sections-shared-among-shaders-that-differ-only-in-their-compile-information)).
- **Open:** the resources name no vertex / pixel pairs (Frostbite pairs them in its pipeline data), so there is no pipeline prebuild list; the prewarm list (`pso_manifest.tsv`) is empty.
- **Resolved:** `dc446d7f52c14ea6` (pixel; `[RED] … B binding fp_t2d_cb196610_10570000 has no resolved slot number`), met in a match, did not load. Its loop over separate texture slots i = 1, 2, … reads each handle word at c2 byte 0x168 + 8i and samples an array of c2 handles at element 45 + i (the handle's byte offset ÷ 8), with one separate sampler word (c2 byte 0x570) ORed into every handle; the translator's 32-element array clamped every index to 31, the build did not decode the sampler word, and it refused the loop's own read of each handle word at a computed c2 index → [Arrays of c2 handles cover the whole table, with a separate sampler word](../../../peanuts-docs/reference/shaders.md#arrays-of-c2-handles-cover-the-whole-table-with-a-separate-sampler-word).
- **Open:** five shaders have a binding whose slot the build does not decode, and the translator leaves out seven (two with a bindless `texture2D` whose handle source it cannot find, four with `PrmtI`, one with `AtomCas`); none was met in the menus or a match.

## Memory

- Frostbite's `VirtualAlloc` (`main+0x17f9884`, `VirtualAlloc_Posix.cpp`) reserves each arena of `MemoryInit.ini` as an address region: 264 regions, 2.8 GB, in its first minute, three of them 512 MB, while it maps 0.7 GB. With the SDK's 1 GB node area they ran past the 4.38 GB alias region within seconds (`Couldn't reserve memory of size: 536870912 …`, then a deliberate store to address 0 at `main+0x17f98c4`). With the node-area cut they reach alias +3.5 GB at the title, +3.75 GB in the menus +4.25 GB 23 minutes into a match and +4.50 GB at 67 minutes (1.3 GB mapped) in a 4.75 GB alias region, hence the 5.25 GB one. Late in that match 655 live regions held 3.05 GB but spanned 4.52 GB: 1.41 GB lay in 654 gaps, nearly one after each region, as the SDK's AddressRegionManager placed them (open: whether the mark levels off over a whole match).
- Measured with a Switch-sized alias region (`DM_ALIAS_SIZE=0x1000000000`, `DM_REGIONS`).

## Frame rate

- **Current:** 60 fps in the menus and a Classic Match (1.8d.310c, Mac): frame time p50 16.66 ms, p95 18.2 ms; the match clock went 02:40 → 04:00 → 05:20 at 10.3 s steps, as at 30 fps (01:20 → 02:39). `fps_target 30` runs the game's own 30.
- **What sets 30 on the Switch:** three things, each needed. Frostbite's `SimulationTimeSettings` (`ForceSimRate` 30, `MaxSimFps` 30) caps the simulation's ticks; the game's frame regulator, an object at `[main+0xda20e38]` whose tick (`main+0x99ea580`) waits 1 / `[+0x8]` s from the last frame (the constructor sets 60.0 at `main+0x99e80c8`), gets 30.0 in `[+0x8]` and `[+0x10]` from `main+0x5d501c0` whenever `GameRenderSettings.Enable` is 1, a constant of this build; and `BaseDisplaySettings.PresentInterval` is 2.
- **What the host does:** the simulation settings are found by name in `main`'s reflection data, on any build ([Frostbite's simulation rate, found by name](../../../peanuts-docs/reference/frame-rate.md#frostbites-simulation-rate-found-by-name)); the regulator is a build-gated row of `hle_fpslock.c` (the game sets 30 again at some screen changes; the host writes 60 back); `present_interval display` ignores the interval. Only the simulation and the regulator at 60 together give 60 at the right speed: the regulator and present interval alone gave 60 frames a second with the match clock at half speed (3.65 game seconds a second); the simulation at 60 with the regulator at 30 (a build without the row) gives 30 fps at the right speed.
- **Not needed:** `GameplayFeatures.DeltaTicks` (4.0; it becomes the int at `main+0xd10b6d8` that sets the gameplay rate `60 / DeltaTicks` at `[regulator]+0x1e54c`) stays as the game sets it. Forcing that int to 1 instead crashed the match at kick-off (`main+0x4ccd66c`).
- **1.8d.6523:** `main+0x5d66b50` writes 30.0 to the two rate fields using the pointer at `main+0xda450d8`. `main+0x9a09100` reads the first rate field. The host has a separate regulator row keyed to this update's main build ID. <!-- PEANUTS -->
- **1.8d.f570 (v524288, `main` 464512b3…, `sdk` the same build):** the regulator row carried over on 2026-11-19 by disassembly of this `main` alone (the earlier mains were not at hand for `nso_fnmap.py`): the setter at `main+0x5d75d90` is the earlier builds' instruction for instruction (`GameRenderSettings.Enable` at `+0x1f5`, then `fmov v1.2d, #30.0; stur q1, [x9, #8]` at `main+0x5d75db8`, the only such store in the text), the regulator's global is `main+0xda5d0f8` (bss), and the tick at `main+0x9a1ddc0` reads the rate as `ldr d0, [x8, #8]` from it. Its targeted split (2026-11-19) holds all 7,876 shaders of 1.8d.6523's tables and 8 pixel shaders more, in `Patch/NX/superbundlelayout/installpackage_03/cas_01.cas`: the map lists them with the source prefix `/v524288/` and `shader_versions` names both updates, as a split of both versions writes them (1.8d.6523's dump was not at hand for that split, so the 8 rows were added from 1.8d.f570's split by hand). Not yet run on the phone. <!-- PEANUTS -->
- **1.8f.2caf (v655360, `main` 731ae9fe…, `sdk` the same build):** the regulator row carried over on 2026-12-05 by disassembly of this `main` alone: the setter at `main+0x5d78490` is 1.8d.f570's instruction for instruction (`fmov v1.2d, #30.0; stur q1, [x9, #8]` at `main+0x5d784c8`, the only such store), the regulator's global is `main+0xda67198` (bss), and the tick reads the rate as `ldr d0, [x8, #8]` at `main+0x9a25e1c`. Its full split (2026-12-05, Windows, the ooz decoder) has exactly the profile's 7,883 shaders, so `shader_versions` names it. <!-- PEANUTS -->
- **Open:** each new build needs the regulator row carried over the same way (`nso_fnmap.py` when the previous `main` is at hand, then the setter and the regulator's global by disassembly): `main` has unwind entries for only 405 functions, so a function-matched cut cannot follow it. Until then such a build runs at 30 fps at the right speed. <!-- PEANUTS -->
- **Open: the crowd twitches at 60 fps** (1.8f.2caf, AYN Thor, Turnip R2, 2026-12-05): in the stadium the crowd's animation moves in uneven steps at 60 and is smooth with the in-game panel's cap at 30, so it still advances at 30 Hz while the frames come at 60 (likely tied to `DeltaTicks`, which stays as the game sets it, above); where the game sets the crowd's rate is not found. <!-- PEANUTS -->

## Android bring-up

- **AYN Thor, Turnip v26.2.0 R5, update 1.8d.6523:** The game reaches and starts an offline Classic Match between Atlanta United and Orlando City. In five-second samples the match presented at 59.7–59.9 fps before a brief dip to 57.8, and at 29.9 fps after switching back. The match clock advanced 84 seconds in 11.2 seconds at the 60 fps target and 80 seconds in 11.1 seconds at 30 fps.
- **Resolved:** The pitch, players, ball and stands render in the Classic Match after [sparse pool buffer bindings resolve their physical backing](../../../peanuts-docs/reference/nvn-objects.md#sparse-pool-buffers-on-the-vulkan-replay). The original runs showed a black or incomplete 3D scene and reported skipped draws and zeroed vertex streams. The fixed run presented at 59.8–59.9 fps across five-second gameplay samples on Turnip R5. The stadium introduction dipped to about 39 fps.
- **AYN Thor, update 1.8f.2caf (2026-12-05):** on Turnip 27.0.0-R2 a whole first half of a Classic Match with no crash, the regulator at 60 (median 58.5 fps in five-second samples, dips to 30-45 at loads). On the system driver (Qualcomm, driver build of 12/27/23, before 512.800) the menus ran at 57-60 fps, then the GPU driver crashed while loading the match (SIGSEGV in `libc.so` called from `vulkan.adreno.so`, no guest frame). Open: whether 1.8d crashes there too (its Android runs were all on Turnip). A later start on the system driver crashed before the menus (SIGSEGV at `vulkan.adreno.so+0x1ec9ac`). <!-- PEANUTS -->
- **Manager Career's 3D manager (1.8f.2caf, Turnip R2):** the head drew black until the host copied the game's D32S8 depth into a D32 target, kept a fifth learned view format for the compute pass's shader image, and `b5aae7280a615617` joined `dual_want.tsv`; then it draws correctly. **Open:** lighter blocks of about 16 px flicker along the manager's outline, sometimes where the head was a frame before. Dropping compute shader `68c821ab2c6281c3` (it projects a simple model of the character, about 128 points) or `6aa3af31831910f6` (it builds its triangles per screen area) removes them; the 16 px tile passes at the next frame's start (`0102f08b35c1ac91`, `8fedef6919dfeb43`, `6d56bdf9c717b821`) read their output. Not the cause: barriers after dispatches and the game's barriers made full, deferred inline updates, the shuffle path (`DM_VK_SHUFFLE_LDS` either way); also on Turnip v27.0.0-R3. <!-- PEANUTS -->

## On the Mac

- After the NSP script's `--platform mac` build, its printed command runs the game; the work folder's `run/boot.sh <log> [secs] [VAR=…]` runs a renamed copy of the host (`build/fchost`); `run/ctl.sh "snap NAME" "A" "wait 3" …` drives a run started with `DM_CTL=<work>/run/ctl.txt DM_PRESENT_LINK=0`.
- First start: the accessibility settings are up about 15 s after start. A (Continue), A (skip the logo), A (Let's Play!), A (OK on the offline notice), A (Continue on the user agreement), A, A, A (country, league, club of the favourite team), then the main menu; B closes its welcome panel, Down four times selects Kick Off.
- With that save (the work folder's `run/save`): the title is up about 20 s after start; A, A (title, offline notice), Down four times and A (Kick Off), A (Classic Match), A (Start Match), A (the difficulty notice), about 45 s of loading, then hold A (`A~2.5`) twice to skip the presentation. The left stick moves, A passes, B shoots.

## Found on this game

General changes first needed here; each applies to every game on the same path:

<!-- PEANUTS(upstream-candidate): nxnative 84e63860 -->
- **Resolved: a second controller ended the game** (1.8d.6523, GitHub issue #239: an Xbox and a DUALSHOCK 4 controller on a Lenovo Legion Tab, not yet rerun with the fix on a phone): the game passes `account::GetUserId` a handle it built itself → [`account::GetUserId` copies the Uid of any handle](../../../peanuts-docs/reference/services.md#accountgetuserid-copies-the-uid-of-any-handle).
- **Resolved: a first run's black pitch blamed on the GPU driver** (Android) → [Background pipeline builds blamed on the GPU driver](../../../peanuts-docs/reference/rendering.md#background-pipeline-builds-blamed-on-the-gpu-driver-android). <!-- PEANUTS -->
- **Resolved (Android, AYN Thor, 0.1.7 dev, 2026-11-21): every 3D scene black for the whole first run** (the menu's training ground, the team sheet's players, the stadium and the pitch; the HUD, radar and scorebug drew, 60 fps, still black 7 minutes into a match). It looked like a Turnip 27.0.0-R2 problem, but a second run on R2 drew everything and a first run on R5 was black too. The game had no seed list, so its first run made every pipeline in the background and skipped the draws waiting for one; a skipped draw's result that the game keeps stayed wrong for the session ([A draw skipped for its pipeline left a result the game kept](../../../peanuts-docs/reference/rendering.md#a-draw-skipped-for-its-pipeline-left-a-result-the-game-kept-android)). The profile now has a seed (`vk_prewarm.bin`, 358 keys: 290 graphics, 68 compute, from Thor runs of the menus and a Classic Match on R2 and R5), so the first start shows Preparing shaders (about 40 s) and makes them before the game. Checked on a first run with no cache on R2: the training ground, the team sheet, the stadium and the match draw. Learning the view formats ahead (the first run's `37 → 98` view at 512x512 is still logged) made no difference without the seed. <!-- PEANUTS -->
- **Resolved: a text longer than a branch reaches** (185.6 MB): the rewriter splits the patch area in two → [Two patch areas for a text longer than a branch reaches](../../../peanuts-docs/reference/rewriter.md#two-patch-areas-for-a-text-longer-than-a-branch-reaches).
- **Resolved: no shader container found** → [CompiledBytecode resources in Frostbite superbundles](../../../peanuts-docs/reference/shaders.md#compiledbytecode-resources-in-frostbite-superbundles) (`dm/gfx/tools/frostbite.py`).
- **Resolved: `vi::CreateLayer` with `LayerCreationSettings` (SDK 22)** → [`vi::CreateLayer` with `LayerCreationSettings` (SDK 22)](../../../peanuts-docs/reference/services.md#vicreatelayer-with-layercreationsettings-sdk-22).
- **Resolved: builder storage getters** (`nvnTextureBuilderGetMemoryOffset`, `…GetRawStorageClass`) → [Builder storage getters](../../../peanuts-docs/reference/nvn-objects.md#builder-storage-getters).
- **Resolved: the SDK 22 node area** → [The SDK's address-region node area](../../../peanuts-docs/reference/memory.md#the-sdks-address-region-node-area).
- **Resolved: a depth plane copied into a depth-only texture** → [Depth plane copies between depth formats](../../../peanuts-docs/reference/rendering.md#depth-plane-copies-between-depth-formats).
- **Resolved: 30 fps** (the simulation rate) → [Frostbite's simulation rate, found by name](../../../peanuts-docs/reference/frame-rate.md#frostbites-simulation-rate-found-by-name).
- **Resolved: the simulation rate left at 30 in some runs** (Android, 1.8f.2caf) → [Engine limiters looked for before the modules were relocated (Android)](../../../peanuts-docs/reference/frame-rate.md#engine-limiters-looked-for-before-the-modules-were-relocated-android).
- **Resolved: a shader with an array of c2 handles and a separate sampler word** (its lights) → [Arrays of c2 handles cover the whole table, with a separate sampler word](../../../peanuts-docs/reference/shaders.md#arrays-of-c2-handles-cover-the-whole-table-with-a-separate-sampler-word).
- **Resolved: `[RED] sampler ID 4096 not registered`** at the title, separate textures bound with bit 32 set → [Bound handles are the driver's 32-bit words](../../../peanuts-docs/reference/nvn-objects.md#bound-handles-are-the-drivers-32-bit-words).
- **Resolved: a copy to address 0 at the match load**, `nvnBufferMap` of a GPU-only buffer → [`Map` of a pool without CPU access returns NULL](../../../peanuts-docs/reference/nvn-objects.md#map-of-a-pool-without-cpu-access-returns-null).
- **Open: stutter at 60 fps in a match (Android, GitHub issue #392)** <!-- PEANUTS --> → [Lock handoffs to a sleeping waiter queue up threads that share a lock](../../../peanuts-docs/reference/threads.md#lock-handoffs-to-a-sleeping-waiter-queue-up-threads-that-share-a-lock-android): `PN_LOCK_SPIN=50` in the game's Extra environment.

## Open

- **iPhone:** not built or tested. The 7 GB block is more than the 5 GB proven on a phone without the extended-virtual-addressing entitlement, so the game's arenas likely need less address space there (open: whether its command line or `MemoryInit.ini` can size them).
- **Gameplay:** a whole match, its result screens, other modes (Career, Ultimate Team offline parts, Tournaments), other stadiums and weather, local multiplayer and other languages are untested.
- Online play needs EA's servers: offline only.

<!-- PEANUTS begin: picture shapes -->
## Picture shapes (Android)

**Untested.** Game settings › Display offers **Fill the screen** on 1.8d.6523 through 1 `aspect_plan` row that nobody has seen on a device (the game is not in `peanuts/aspect-tested.tsv`, and the Fill choice says so). They are every place this build's main has the packed 1920x1080 sizes in code and the 16/9 float words, from a scan of the code on 2026-11-21 with each expected word read on the pack; no community patch stands behind them. With Fill the 3D view may follow the screen, the HUD and menus may not, or the game may draw wrongly or not start. Fit and Stretch are unchanged. Open: every screen, at any shape.

<!-- PEANUTS end -->

## Engine frame-limit row (`fps_lock`)

One `fps_f64` row per main (until 2026-12 rows of `hle_fpslock.c`'s `k_locks`): the game's frame regulator, an object behind a global whose `+0x8` double is the rate its tick
waits for (1 / `[+0x8]` seconds since the last frame) and `+0x10` the rate it reports (two copies). Its constructor sets 60.0; a setter sets both to 30.0 whenever GameRenderSettings.Enable
is 1 (`fmov v1.2d, #30.0; stur q1, [x9, #8]`), a constant of the Switch build. The simulation's own rate is Frostbite's SimulationTimeSettings, which the host sets by name: on a build
without a row the game keeps 30 fps at the right speed (the simulation at 60 and the regulator at 30: match clock as at 30). The game asks for present interval 2
(BaseDisplaySettings.PresentInterval), which the profile's `present_interval display` ignores.

- 1.8d.310c, main `a48c0de3bc353efa0e4d359bde05ef24` (no `build` row): the regulator at `[main+0xda20e38]`, its constructor `main+0x99e80c8`, its tick `main+0x99ea580`, the setter `main+0x5d501c0`.
- 1.8d.6523, main `570dc9f1750fa7ea9df20b95b482d039`: `main+0x5d66b50` loads the regulator at `[main+0xda450d8]` and writes both doubles at `+0x8`; `main+0x9a09100` reads its rate from `+0x8`.
- 1.8d.f570 (v524288), main `464512b32a94dd3b6517a5b5d711d0d0`: the same regulator behind `[main+0xda5d0f8]`. Found 2026-11-19 by disassembly of this main: the setter `main+0x5d75d90` is
  1.8d.310c's and 1.8d.6523's (GameRenderSettings.Enable at `+0x1f5`, the same store at `main+0x5d75db8`), and the tick `main+0x9a1ddc0` reads the rate as `ldr d0, [x8, #8]` from the same global.
