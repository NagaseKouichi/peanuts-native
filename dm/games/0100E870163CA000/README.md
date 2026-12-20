# Batman: Arkham Asylum (`0100E870163CA000`)

Base game 1.0.0 (v0), no update. SDK 14.3.0, the same `sdk` build as Batman: Arkham Knight's (`2aef2cff…`). Rocksteady's Unreal Engine 3 (package version 579, licensee 0x15) on NVN, with FMOD for the sound and Bink for the movies (`.bik`). Modules `main` and `sdk`.

## Status

Plays on a Retroid Pocket G2 on Turnip 27.0.0-R2 and on Qualcomm's driver, the picture as on the Switch, its cutscenes with their sound: 30 minutes of continuous play per driver from a new game and an empty pipeline cache, no crash ([Tested on](#tested-on)). It needs two open pull requests to be prepared on `dev`: #2129 (the Oodle worker, the issue #2013) and #1773 (two-part vertex shaders) ([What it needs](#what-it-needs)). Caps of 30 (the default), 40 and 60 fps; 60 holds only in light areas on this device, and much better with the replay changes of #2307 ([Frame rate](#frame-rate)).

## Tested on

- 2026-12-03, Retroid Pocket G2 (Snapdragon G2 Gen 2, Adreno 735, Android 15, 8 GB), the test app `dev.nxnative.android.peanutstest`, build ID `adc8fed8…` in the log: without `mem_used` the game aborted in `nninitStartup` on both drivers (`SetHeapSize 0xc9400000 + modules 0x4400000 > app pool`); with it, about 3 minutes on Turnip T30 and 2 on Qualcomm's driver. That APK had replay changes that are not in this pull request, so it is not counted below.
- 2026-12-08, the same Retroid Pocket G2, the test app `dev.nxnative.android.peanutsasylum` built from this profile on `dev` `143f070d` with #1773's `vertex_ab` change and #2259 (the command encoder's ring, which Qualcomm's driver needs), its pack of 41,809 shaders and 45,037 modules made with #2129's Oodle worker, build ID `adc8fed8…` in the log. Each run from a new game (the opening, its cutscenes, Intensive Treatment, Killer Croc's cell) and, for the soaks, an empty pipeline cache. Memory is the PSS of the `:game` process from `dumpsys meminfo`, sampled every minute:

  | Driver | Cap, output | Run | Frames / time | 5 s windows at the cap (≥ cap − 0.5) | Frame time p50 / p95 (median of the 10 s windows) | Result |
  |---|---|---|---|---|---|---|
  | Turnip 27.0.0-R2 (Mesa 27.0.0-devel `2648b2059f`) | 30, 1920×1080 | play soak | 56,254 / 31.5 min | 334 of 376 (mean 29.8 fps; the others 25 to 29.5 in heavy rooms) | 33.35 / 35.14 ms (worst window 40.72) | no crash, no shader missing; 2 to 2,136 draws a frame, 62 pipelines made; 4 audio underruns in 31 min, every cutscene with its sound; PSS 2.01 → 2.71 GB while new areas came in, flat for the last 10 min; GPU busy p90 at most 25.3 ms |
  | Qualcomm `ae801e1e7c` (01/03/25) | 30, 1920×1080 | play soak, the same route | 55,811 / 31.3 min | 319 of 374 (mean 29.7 fps) | 33.35 / 35.33 ms (worst window 41.72) | no crash, no shader missing; 2 to 2,266 draws, 64 pipelines made; 2 audio underruns; PSS 1.94 → 2.65 GB, flat for the last 8 min; once, a bright star-shaped artifact in the middle of the screen for a few seconds ([Open](#open)) |
  | Turnip 27.0.0-R2 | 40, 1280×720 | play to Killer Croc's cell | 14,162 / 6.1 min | 50 of 73 (mean 38.6 fps; below 37 only in the first loads) | 25.03 / 27.69 ms in the cell (worst window 29.43) | Killer Croc's cell at 38.7 to 39.9 fps, 1,350 to 1,430 draws, the replay recording 16 to 18 ms a frame |
  | Turnip 27.0.0-R2 | 60, 1280×720 | play to Killer Croc's cell | 17,940 / 6.0 min | 19 of 72 (mean 49.5 fps) | 22.85 / 25.61 ms in the cell | light areas at 58.5 to 59.7 fps; Killer Croc's cell at 41 to 46 fps, the replay recording 14.7 ms a frame |
  | Turnip 27.0.0-R2, the device's performance mode | 60, 1280×720 | the same | 19,233 / 6.3 min | 27 of 75 (mean 51.1 fps) | 23.06 / 24.49 ms in the cell | Killer Croc's cell at 45.9 fps (41.9 to 50.0) |
  | Turnip 27.0.0-R2, performance mode, with #2307 | 60, 1280×720 | the same | 19,782 / 6.0 min | 36 of 71 (mean 55.5 fps) | 17.59 / 18.94 ms in the cell | Killer Croc's cell at 57.0 fps (55.4 to 59.6): the recording 8.2 ms, GPU busy p90 10.8 ms (20.4 ms without #2307) |

  The game opens two audio outputs: `nn::audio`'s renderer (Bink's movies) and FMOD's 6-channel `AudioOut`; the underruns above are the renderer's.

## Builds

| Version | Display | `main` build ID | `sdk` build ID |
|---|---|---|---|
| v0 (base) | 1.0.0 | `adc8fed84d846ee84f174351c9584d52` | `2aef2cffb104ee7c9e212fd2f4c731e9` |

## What it needs

| Setting | Where | Why |
|---|---|---|
| Node area cut and regions of 4 MB and more aligned to 2 MB | `dm/tools/sdk_patches.py`, the SDK-wide rules on `sdk` build `2aef2cff…` | the same `sdk` build as Batman: Arkham Knight's: the rewrite applied all five by function match (`sdk.cuts.tsv`). The game sets a heap and uses no address regions (0 MB of system resource) |
| The Oodle worker's multi-array decoder sized for 63 arrays (#2129, for the issue #2013) | `dm/third_party/ooz` | 10 Leviathan blocks (1 of 1,063 in `Startup.xxx`, 9 of 446 in `Garden_B7.xxx`) stop the worker, so the split cannot read the two packages and Prepare stops: 189 of the profile's 41,809 shaders missing. With 64 entries every block decodes to its raw size |
| Two-part vertex shaders with c1 between the parts (#1773) | `dm/gfx/tools/dmsh_build.py` `vertex_ab` | the library stops at the first such shader (`000c0d79f24520bb`): 1,366 of the 1,837 two-part vertex shaders keep c1 on its own page between the parts, which #1773's `has_a_c1` takes. With it: 45,037 modules, all valid for `spirv-val` |
| `mem_used 0x4800000` | [`game.tsv`](game.tsv) | 72 MB: the default 64 MB made the heap request fail at boot ([Memory](#memory)) |

No `patches.py` and no `shader_key_skip`: no shader was missing from the library on the device. The cutscenes' sound needed no change of its own: #1917 lets a renderer without effects update without waiting, and the game's renderer has none ([Movies](#movies)).

## Files and shaders

- RomFS: 2,822 files, 6.80 GB: 2,674 cooked packages (`BmGame/CookedSwitch/*.xxx`, 3.98 GB), the texture cache (`Textures.tfc`), 42 Bink movies (`BmGame/Movies/*.bik`, 2.82 GB), the localised config files (`Coalesced_*.bin`) and the global shader cache (`GlobalShaderCache-Switch.bin`, `BMSG`).
- The packages' chunks are Oodle Leviathan (`8c 0c`) in blocks of 0x20000 bytes; Batman: Arkham Knight's are Mermaid (`8c 0a`).
- No `CombinedShaderCache-Switch.xxx`, unlike Batman: Arkham Knight: the materials' shaders are inside the cooked packages themselves. `shader_split.py` decodes every package and finds them with the same reader ([Unreal Engine 3 shader caches (Oodle packages)](../../../peanuts-docs/reference/shaders.md#unreal-engine-3-shader-caches-oodle-packages)): 41,809 shaders (30,155 pixel, 11,654 vertex), the vertex shaders paired as single-stage programs with a cover of one pixel shader (`19ef1cd147c3eee9`; Batman: Arkham Knight's split picks two). The conflicts table is empty.
- `shader_files.tsv`: the 575 packages that hold shaders. Full split 17.7 s, targeted split 10.2 s (x86-64 Linux, WSL2); the four tables of the two are the same, byte for byte, and the profile's.

## Movies

- 42 Bink 1 movies (`BIKi`), 1280x720 at 29.97 or 30 fps, the boot movie (`STARTUP.BIK`) 1920x1080. Sound: DCT tracks at 48 kHz; the boot movie has one stereo track, the cutscenes 11, of which the game plays 7. Bink decodes on the CPU into three linear R8 1280x720 textures that the CPU writes in place and plays its sound through `nn::audio` renderer voices (PCM16 at 48,048 Hz).
- RAD's sound driver updates the renderer dozens of times a pass. Before #1917 each update waited for the render thread's next frame, the voices ran dry and the cutscenes fell to 11 to 16 fps without their sound (the issue #2030, closed). The game's renderer opens with 0 effects, so #1917 lets those updates through (`audren: renderer 0: 0 effects, its updates are not held` in the log): every cutscene of the soaks played at 30 fps with its sound, on both drivers.

## Frame rate

- 30 (the default, the game's own), 40 and 60. `UGameEngine::GetMaxTickRate` (`main+0x71f104`) returns the float at `GEngine` + `0x758` (`GEngine`: `main+0x249f530`), and the game steps by the time that really passed, cut to `MaxDeltaTime` at `+0x760`: the host writes the limit's rate to the first (`fps_memory … target_f32`) and `4.4 / (fps + 60)` s to the second (49 ms at 30, 44 ms at 40, 37 ms at 60, above each cap's frame time), and presents a frame at each display tick (`present_interval display`: the game asks for interval 2). Since a step is the time that passed, a frame under the cap is shorter on screen, not slower in the game.
- On the Retroid Pocket G2 ([Tested on](#tested-on)): 40 holds at 720p, Killer Croc's cell included. 60 holds in light areas (58.5 to 59.7 fps) and falls to 41 to 46 fps in Killer Croc's cell, in the standard and in the performance mode alike: the replay records 14 to 15 ms a frame there at 1,300 draws, and the GPU p90 stays near 20 ms. With #2307 (incremental uniform-buffer shadows, same-bytes texture re-uploads skipped, the host's query writes announced) the cell runs at 52 fps in the standard mode and 57 fps in the performance mode. A faster phone should hold 60 more often.
- At 1080p the GPU is the limit (busy p90 up to 25 ms at 30 fps), so 40 and 60 are for 720p on this device.

## Memory

- **Resolved: the game aborted at boot.** `main` sizes its heap as the pool − the used memory reported; with the default 64 MB and 68 MB of rewritten modules, `SetHeapSize(0xc9400000)` failed and `nninitStartup` aborted (`nn::diag` abort, `sdk+0x8da18`). `mem_used 0x4800000` (72 MB), as `profile_guess.py` gives from the rewritten modules and from the log's heap line ([`mem_used`](../README.md)).
- The other memory keys are the survey's (`mem_stack` and `app_pool` are left at the defaults, which are their values): the NPDM declares 0 MB of system resource (Batman: Arkham Knight declares 32 MB). Unlike Batman: Arkham Knight, the game needed no host allocator: it runs with its own UE3 allocator. The soaks reached 2.71 GB (PSS) on Turnip and 2.65 GB on Qualcomm's driver and held there.

## Found on this game

#2013 (the Oodle worker, fixed by #2129), #1773's two-part vertex shaders, #2030 (the renderer updates, covered by #1917), and the replay costs of #2307.

## Open

- #2129 and #1773 landing; then the tables and the library from `dev`, and a smoke run on a build of this branch.
- On Qualcomm's driver, once in the 30-minute soak, a bright star-shaped artifact in the middle of the screen for a few seconds, not seen on Turnip; nothing in the log. It looks like a value out of range spread by the bloom pass (the class of [A NaN kept in a target by ONE, ZERO blending (Android)](../../../peanuts-docs/reference/rendering.md)); not tracked down yet.
- The app's own import and Prepare of the NSP (the runs used a pack made on a PC from the same tree).
- `pso_manifest.tsv` and a prewarm seed (the runs' pipeline keys).

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
