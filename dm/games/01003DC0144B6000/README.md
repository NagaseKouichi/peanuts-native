# Outer Wilds (`01003DC0144B6000`)

Updates 1.1.14 (v65536) and 1.1.15.1027 (v327680) over the base game, SDK 14.3.0 (the same `sdk` build as the Batman: Arkham games'). Mobius Digital's Unity 2019.4.40f1 (IL2CPP) with FMOD, on NVN. Modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`.

## Status

Both updates were tested on an AYN Odin 3. Both show the same pre-existing [title-screen colour issue](#rendering). The 40 fps option limits presentation while Unity targets 60 physics steps per second. See [Frame rate](#frame-rate) and [Open](#open).

## Tested on

- 2026-12-13, AYN Odin 3 (Snapdragon 8 Elite, Adreno 830, 16 GB, Android 15), dual-version test APK based on ba7e3151. See the [validation matrix](#odin-3-validation-matrix) for the full loop on Turnip, timed running on Qualcomm and the v65536 regression with its regenerated pack.

- 2026-12-12, AYN Odin 3 (Snapdragon 8 Elite, Adreno 830, 16 GB, Android 15), v327680 with the two-build profile on ba7e3151, main `cd9af768…`. Qualcomm system driver (build 3967b80d3b, 0x80320048), SGSR 1, background pipelines and frame generation off. The player reported success at all three caps and a persistent colour problem at the title screen. The log covers 4,880 frames across 127.4 seconds of pacing windows with no crash marker or `[RED]`. See [Frame rate](#frame-rate).

- 2026-12-12, AYN Odin 3 (Snapdragon 8 Elite, Adreno 830, 16 GB, Android 15), original v65536 profile at ba7e3151, main `30daeef6…`, SGSR 1, background pipelines and frame generation off. At the 30 fps cap the Qualcomm system driver (build 3967b80d3b, version 0x80320048) reached frame 1,800. The last 300 frames measured 33.37 ms median and 33.43 ms p95. One earlier five-second window fell to 21.2 fps. Turnip_faux123_1.3.1 (Mesa 26.3.0-devel, 0x6802063) reached frame 1,333, with 33.38 ms median and 33.42 ms p95 for frames 901–1,200. The player saw the colour issue on both drivers. No crash marker or `[RED]` in those logs. Neither run included #2699.

- 2026-12-06 and 2026-12-07, Retroid Pocket G2 (Snapdragon G2 Gen 2, Adreno 735, Android 15, 8 GB), a test app built from `dev` (24425704) with this profile and the LUT fix below, Turnip T30 (26.3.0-T30-1.4.359) and the Qualcomm system driver (762.31), build ID `30daeef6…` in the log: no crash and, with this profile's memory rows, no `[RED]` line but the Android stubs of the Mac renderer's statistics.

## Builds

| Version | Display | `main` build ID | `subsdk0` build ID | `sdk` build ID |
|---|---|---|---|---|
| v65536 (update) | 1.1.14 | `30daeef64b06974ca04d63e78e587766` | `c781dd63daf0ddcdb9975da50a198f93` | `2aef2cffb104ee7c9e212fd2f4c731e9` |
| v327680 (update) | 1.1.15.1027 | `cd9af768102ed946bf265100f3ccdeed` | `c781dd63daf0ddcdb9975da50a198f93` | `2aef2cffb104ee7c9e212fd2f4c731e9` |

## What it needs

| Setting | Where | Why |
|---|---|---|
| `address_space 39` | [`game.tsv`](game.tsv) | the NPDM declares the 39-bit address space (META +0xc, type 3): the Switch's 64 GB alias region ([Memory](#memory)) |
| `depth_mode zero` | `game.tsv` | the game calls `nvnDeviceSetDepthMode` with near = 0 (`[nvn] depth mode near=0`) |
| `fps_lock` rows for `vSyncCount` and `fixedDeltaTime` | `game.tsv` | the game steps physics, the player and the camera 30 times a second ([Frame rate](#frame-rate)) |
| `recommend any pso_async=off` | `game.tsv` | the LUT is drawn once; a skipped draw leaves it black for the session ([Rendering](#rendering)) |
| The LUT generator's lost constants (#2141) | the shader tools | Title-screen colours are incorrect on both Odin 3 drivers ([Rendering](#rendering)) |

## Files and shaders

- v65536 before combining the tables. RomFS: 320 files, 3.76 GB (`Data/StreamingAssets` 2.38 GB of asset bundles, the Unity data files, `Data/Managed`).
- Original v65536 split with `shader_split.py`: 20,199 shaders (10,075 pixel, 10,102 vertex, 21 compute, 1 geometry): 20,188 from the Unity assets and bundles, 11 GLSLC outputs of Unity's player in `main`. `shader_files.tsv`: the 12 files that hold them. Full split 13.7 s, targeted split 4.3 s (x86-64 Linux, WSL2); the four tables of the two are the same, byte for byte, and the profile's.

The two full splits share 20,059 keys. The union has 20,495. The later update adds 296 keys tagged with its version. The 140 untagged keys exclusive to 1.1.14 are listed in `shader_optional.tsv`. Some pipeline pairs occur in just one update even though both shaders exist in each. `pso_pairs_optional.tsv` lists the 86 pairs absent from v65536 and 16 absent from v327680 after excluding missing shaders.

| Update | Shader count | Full split | Targeted split | RomFS files scanned by targeted split |
|---|---:|---:|---:|---:|
| v65536 | 20,199 | 13.86 s | 8.61 s | 12 of 321 |
| v327680 | 20,355 | 9.19 s | 8.16 s | 12 of 339 |

On x86-64 Linux with one add-on per image, each targeted split matched its independent full split byte for byte in all four output tables. The timings include concurrent work and come from separate runs. The union split took 15.51 s. Use a directory named `v327680` above the second RomFS for the union. The raw NUP path supplies a numeric directory without the version prefix.

The two packs translated all 20,199 and 20,355 shaders respectively. Offline Vulkan 1.3 validation passed on all 23,349 and 23,507 modules, including variants. The three rewritten v65536 modules matched the original single-build pack byte for byte.

## Memory

- **Resolved: a black menu, `texture object invalid while recording` and draws skipped for their index buffers.** `StandardAllocator` takes the 3.2 GB application pool as one address region at alias +0.06 GB, and Unity's own regions come after it: in the 4.38 GB alias region they reached +3.76 GB. A smaller pool does not help: with 1 GB and 2 GB the game crashed while loading (`MapPhysicalMemory` refused with the pool full, then a write to `NULL` in `Loading.PreloadManager`); it maps more than 2 GB. The NPDM declares the 39-bit address space, so `address_space 39` gives the alias region the Switch's 64 GB and the pool stays 3.2 GB: no red line since.
- The other memory keys are the survey's; the NPDM declares 16 MB of system resource.

## Rendering

- **Pre-existing upstream colour issue (#2141).** On the Odin 3, the player reproduced the title-screen colour problem on both v65536 and v327680 with both the Qualcomm system driver and Turnip Faux123 1.3.1. It was already present with the original v65536 profile. The player previously verified the fix in [PR #2699](https://github.com/igawa6/peanuts-native/pull/2699) on v65536. The fix remains separate from this profile change and has yet to be verified on v327680.
- **Grey scene and dark rings around bright stars on Turnip.** Unity Post Processing v1's `Hidden/Post FX/Lut Generator` (pixel shader `1336ea8a75a3b653`) builds the 1024 x 32 colour grading LUT. Its ACEScc conversion lost two half-precision subnormal constants (the threshold 2^-15 and 2^-16) when it was compiled for the Switch, so black takes `log2(0)`. Banana Native's translator restores the two constants for exactly this shader (its `unity_acescc_lut`, matched by the code's SHA-256 from the SPH); the code here is byte for byte that one. With that change built locally the intro is black with clean stars on Turnip. Making `log2(0)` return -inf in the translator instead did not change the picture.
- **Resolved by the profile: the whole picture black on Qualcomm's driver.** The LUT is drawn once at scene load; with background pipelines (`DM_VK_PSO_ASYNC`, the launcher's default) its draw was skipped while its pipeline was made on a cold cache, and the LUT stayed all zeros, alpha too (`DM_VK_IMG_DUMP=1024x32`, RGBA16F). With `DM_VK_PSO_ASYNC=0` the title draws right, so the profile recommends background pipelines off.

## Frame rate

- 30 fps on the Switch: the game's one quality level ("Switch") has `vSyncCount` 2, and the game sets `Time.fixedDeltaTime` to 1/30 at run time (the `TimeManager` in `globalgamemanagers` has 1/60), so physics, the player and the camera step 30 times a second: presenting at 60 alone looked like 30. Read live with `DM_CTL` `memdump`: `targetFrameRate` -1, `vSyncCount` 2, `fixedDeltaTime` 0.0333.
- On v65536 the `fps_lock` rows follow the engine target. Unity's managers are a table at `main+0x4c83608` (`GetManagerFromContext`, `main+0x5c6fb0`); `QualitySettings` is index 11 (levels at +0x30, 0xa8 bytes each, `vSyncCount` at +0x68; `set_vSyncCount` `main+0xe48d70`), `TimeManager` index 7 (`SetFixedDeltaTime` `main+0x643ce4` writes the step at +0x48 and +0x50 and its rate at +0x58). At the 60 cap the live values read `vSyncCount` 1, `fixedDeltaTime` 0.0167, rate 60.
- Measured on the Retroid Pocket G2 (Turnip T30): at 60, 16.67 ms median and p95 16.7 to 16.8 ms in play; at 30, 33.3 ms median. The player found the camera smooth and the game's speed right at 40 and 60 (physics steps in seconds, so the speed does not change with the cap). Entering play the game itself loads on its main thread: frames of up to 1 s at any cap (no GPU time, no new pipeline), then none.

- For v327680 the registered Unity getters and setters for quality and fixed delta time lead to slots 11 and 7 at main+0x4cdf720 and main+0x4cdf700. The quality level layout matches 1.1.14. The fixed-step routine matches byte for byte (88 bytes, unique in each main), including the two step stores and the reciprocal rate. Each main has its own four rows. Both NPDMs request the same 39-bit address space.

### v327680 on the Odin 3

A complete 300-frame window within each steady cap on the system driver gave the following timings. These windows exclude transitions. The first 300 frames included a 12.13 s maximum, and frames 3,001–3,300 included an 8.83 s maximum. A 12.4 s pacing window spanning the latter pause averaged 11.7 fps.

| Selected cap | Frame range | Median | p95 | Nearby five-second rate |
|---|---|---|---|---|
| 30 | 901–1,200 | 33.37 ms | 33.45 ms | 30.0 fps |
| 40 | 2,701–3,000 | 24.67 ms | 24.70 ms | 40.7 fps |
| 60 | 4,501–4,800 | 16.45 ms | 16.48 ms | 60.8 fps |

The launcher's `Profile.fpsModeTarget` maps 40 and 60 to the same engine target. `SidePanel` applies the display limit separately. The log records a change from two vsyncs to one, both fixed steps from 0.03333 to 0.01667 seconds and the rate from 30 to 60. No 0.025-second step was observed. A 40 fps display reading alone does not verify 40 Hz physics. The test did not measure movement against an external clock.

### Odin 3 validation matrix

The 2026-12-13 logs use Turnip Faux123 1.3.1 (Mesa 26.3.0-devel, 0x6802063) or Qualcomm 800.72 (0x80320048). Each cap column gives seconds summed from rounded pacing windows and the count within ±1 fps over all windows at that target. The last main frame limit agreed with the ADPF target period throughout. Windows can include loading, transitions and pauses. Timing counts come from separate frame-time reports.

| Log time | Update and driver | 30 fps | 40 fps | 60 fps | Total seconds | Timed frames | Graphics pipelines |
|---|---|---:|---:|---:|---:|---:|---:|
| 160641 | v327680 Turnip | 55 (6/11) | 2210.2 (420/440) | 85 (15/17) | 2350.2 | 95,399 | 1,341 |
| 170940 | v327680 Qualcomm | 70 (12/14) | 85 (15/17) | 70 (12/14) | 225 | 9,899 | 1,199 |
| 175121 | v65536 Qualcomm | 90 (15/18) | 20 (3/4) | 2007 (386/401) | 2117 | 124,799 | 1,204 |

For per-cap timings, discard the first timing report after each cap change. Cells show the median of the remaining window p50 values and the single slowest frame in ms, with the number of reports in parentheses. Startup is included.

| Log time | 30 fps | 40 fps | 60 fps |
|---|---:|---:|---:|
| 160641 | 33.355 / 33.48 (2) | 24.66 / 3488.79 (289) | 16.44 / 87.31 (15) |
| 170940 | 33.36 / 38.21 (5) | 24.66 / 99.60 (10) | 16.68 / 22.57 (13) |
| 175121 | 33.37 / 11000.75 (8) | 24.68 / 25.08 (2) | 16.44 / 2262.99 (401) |

- In log order, the medians of window p50/p95 values were 24.65/24.70, 24.66/24.71 and 16.44/16.49 ms. The slowest individual frames were 3488.79, 789.55 and 11000.75 ms respectively. These are whole-session summaries across caps.
- The longest v65536 60 fps segment covered 1786.9 s. Of 357 pacing windows, 347 were within 1 fps. Frame-time reports wholly between the first and last pacing endpoints (frames 8695 to 116722) gave median p50/p95 of 16.44/16.48 ms and a maximum of 2262.99 ms.
- All three logs show shader inputs `4c8c0a95a652`, four rows selected for the matching main above, and changes in both directions for vsync, both step values and fixed rate. No crash marker, `[RED]`, Vulkan error, pipeline failure or reported audio underrun appeared in these logs.
- The player completed one loop at 40 fps on Turnip and reported normal gravity, orbits, movement, jumping, ship controls and audio. Timed runs on v327680 Qualcomm were comparable at all three caps. Reading Nomai text while stationary pauses simulation, explaining small differences in manually timed orbits. These observations do not establish exact clock agreement.

## Open

- No full-process memory peak or memory-sampled soak. Qualcomm coverage of v327680 was short. The Odin 3 Turnip reference for v65536 used the original profile.
- Verify the colour fix separately on v327680. This profile does not include #2699.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
