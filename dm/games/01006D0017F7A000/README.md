<!-- PEANUTS: adapted from nxnative's Brothership profile at 2f959ed. -->
# Mario & Luigi: Brothership (`01006D0017F7A000`)

## Status

Source profile for update 1.0.1 (`v65536`). What ran on Android, with Background pipelines on:

- **Turnip, first launch from a fresh cache, no seed:** the 3D beach is white while the HUD draws normally; the white scene is a draw skipped while its pipeline was built. **Second launch with the keys the first one wrote** (or with a starter seed): the beach draws in full colour at once. On an AYN Odin 2 with Turnip 27.0.0-R2 the second launch played 12.5 minutes past the beach save (the beach and cliffs, `?` blocks, the first battle against two Seedles, 11 minutes of walking and jumping) with no errors, 285 graphics and 68 compute pipelines, peak `VmHWM` 3,578,036 kB, SurfaceFlinger 56.5 fps on average (interval p50 / p95 / p99 16.67 / 16.67 / 33.33 ms, slowest 416.7 ms) and a median game speed of 0.99. The app's cap setting was 60 in that run; the profile had no frame rate rows then, so the game kept its own 30. On an AYN Thor with PurpleVK T30 (26.3.0-devel) the beach save, a fight and a walk ran 2 min 45 s at 29.6 fps (4,856 frames) with no errors.
- **Qualcomm's system driver: not playable.** The beach is white on the first and the second launch (startup prewarm is off on this driver by default). On the Thor (driver build `69e13475cb`) the game crashed 61 s after start in `libnxhost.so` `malloc_usable_size`, in a game thread. On the Odin 2 (build `1a285a84ae`) the beach drew in full colour only with Background pipelines off, and the first battle's transition crashed in `libllvm-qgl.so` (`CreateQGLCShader`, from `vkCreateGraphicsPipelines`). An earlier Thor run with startup prewarm forced on crashed in `vulkan.adreno.so` while loading the save.
- A first launch on Turnip needs a prewarm seed, or a second launch, to draw the beach.
- Frame rate: 1.0.1 has reviewed FPSLocker Warehouse rows. Android offers Game owned, 20, 30, 40, 45 and 60 fps and starts at 60; see [Frame rate](#frame-rate). No phone run has checked them yet. The 120 fps numbers below are Mac measurements of version 1.0.0 and are not offered on Android.

## Tested on

- **AYN Thor** (Qualcomm QCS8550, 14.9 GiB available RAM, Android 13): host builds `707856782d57` (fresh-cache key captures of both drivers) and `a2d8aeb2c76f` (the gameplay runs above), PurpleVK T30 26.3.0-devel (`git-62ac221a33`, driver `0x6802063`) and the system driver (`0x802a4035`). Fast Prepare: the full split 40 s, the targeted split 35 s (2 of 119 RomFS files), the four tables identical.
- **AYN Odin 2** (Snapdragon 8 Gen 2, Adreno 740, 16 GB, 14.9 GiB visible, Android 13, 60 Hz panel), host `a2d8aeb2c76f`: import 5 min 30 s from the base NSP and the 1.0.1 update NSP, Prepare about 28 min (45,824 of 45,824 shaders, 0 failed, 81,417 SPIR-V modules; the targeted split matched the profile's tables byte for byte). The first split stopped at 101 of 114 chunks with `ENOSPC` on the internal data partition, with about 2 GB free, and finished in 19 s once space was freed. Turnip 27.0.0-R2 (`git-2648b2059f`, driver `0x6863063`) and the system driver (`1a285a84ae`).
- **Apple M6 Mac**, headless, 2026-11-04, version 1.0.0: an empty save through the opening movie, the title, the beach and the first battle to its results screen, then the autosave. The 30 and 60 fps runs reported no red lines. The Mac measurements are in Frame rate below.

## Builds

| Version | Package | Main build | Evidence |
|---|---|---|---|
| 1.0.1 | `v65536` | `bf0607ac795b593a3f685934c249147c` | Full and targeted shader splits verified. A second launch (or a seeded first launch) reached the beach on Turnip; Qualcomm's system driver did not play. |
| 1.0.0 | `v0` | — | Historical Mac testing. |

The Android shader split used the 1.0.1 NUP on the AYN Thor, with four workers and the game's Oodle decoder. The full split took 40 s, and the targeted split took 35 s. The targeted split selected 2 of 119 RomFS files. Its `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv`, and `pso_pairs.tsv` matched the full split byte for byte.

## What it needs

No rewriter cuts of its own and no `patches.py`.

| Setting | Where | Why |
|---|---|---|
| `depth_mode zero` | [`game.tsv`](game.tsv) | the game sets near = 0 at startup (log: `depth mode near=0`); the NSP script's heap check found it |
| FMallocBinned3 constructor call cut, engine region given what the alias region has room for | the rewriter's engine-wide rules (`dm/tools/ue_malloc.py`, `dm/tools/ue_region.py`), no build ID | as the other Unreal 4.27 games (log: `62.00 GB asked, 2.81 GB of address space`) |
| Node area cut 1 GB → 62 MB, regions aligned to 2 MB | `dm/tools/sdk_patches.py`, the SDK-wide rules on `sdk` build `5bcf525f…` | the same `sdk` as OCTOPATH TRAVELER II |
| 3.75 GB guest block: `mem_reserve 0xF0000000`, `mem_alias 0xC8000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | the layout of the other Unreal 4.27 games, in place of the provisional 64 GB alias region |
| `sys_resource 0x5000000` | `game.tsv` | the NPDM declares 80 MB of system resource |
| `shader_groups GlobalShaderCache=global #Engine/=engine #Vermillion/=game` | `game.tsv` | the global shader cache, the engine's materials and the game's |
| `fps_target 60`, `present_interval display`, `fps_limit 60`, `fps_modes 20,30,40,45,60`, two `fpslocker` rows | `game.tsv` | the 1.0.1 frame rate caps; see [Frame rate](#frame-rate) |

## Frame rate

On Android, update 1.0.1 uses the rows of the FPSLocker-Warehouse file for that build, [`01006D0017F7A000/BF0607AC795B593A.yaml`](https://github.com/masagrator/FPSLocker-Warehouse/blob/v4/SaltySD/plugins/FPSLocker/patches/01006D0017F7A000/BF0607AC795B593A.yaml). The `zero_i32` row writes 0 to both copies of `r.VSync` through the pointer at `main+0x651f708`. The `target_f32` row writes the chosen cap to both copies of `t.MaxFPS` through the pointer at `main+0x6d1a498`. The host paces presents on the display (`present_interval display`, `fps_limit 60`). Game speed follows the cap because Unreal steps the game by the time that passed between frames; the Mac runs below show this on 1.0.0. The file's `block: timing` entry is not a memory write and has no row.

The measurements below are from the Mac on 1.0.0; they are not Android caps. The game's Switch device profile inherits `rhi.syncinterval=2` (30 fps). The Mac tests used the host's Unreal frame-limit overrides.

- The same scripted route from an empty save, run side by side at 30 and at 60 fps (`run/ab.sh`), shows the same stage at the same times in all seven shots compared, from the movie's end through the title to the beach scene, at 30.0 and 59.8 fps: the game steps by the time that really passed. The first battle was played through at 60 fps (a timed stomp gave its EXCELLENT, the jump counters landed), and at 30 fps up to its stomps and enemy turns, before that run's time limit. `DM_FPS_TARGET=30` keeps the game's own 30.
- At 60 fps the windows of 300 frames stay at 58–60 fps; the dips to 49–54 are scene starts and the runs' own screenshots.
- **Historical Mac test at 120 fps**. The game also sets `t.MaxFPS` to 30 at run time, and the host's write follows the hold (`main: Unreal t.MaxFPS … 60 → 120 fps`). This holds in no particular version, since the rewriter finds Unreal's variables by name in any build; 1.0.0 is the one run, as the update in hand is damaged. The speed checks and first frame rates below ran headless on an M6 on 2026-11-05, one run at a time, from `run/save_ref`, with no red lines, and with another session's game running on the same Mac (scripts in the work folder's `run120/scripts`).
  - Speed, walking: the same timed walks (0.3 to 1.5 s, out and back), twice at each rate, covered 1,376 px of scene at 120 and 1,376 px at 60. Hold by hold the ratio is 0.95–1.04, within what repeats at one rate differ by (one hold 237 and 277 px apart at the same rate), except a 0.5 s hold that scrolled the scene about 0 px at both rates.
  - Speed, the first battle: the same walk reaches the same places and the same battle at both rates. With no press during them, the stomp (14.5–19 s, shots every 0.2 s) lines up with no shift between the rates and the enemies' turn ends at 29.4 s in all four runs. One 120 run's stomp came 2.0 s early, the spacing of the presses, so a press landed one earlier; the two runs at 120 differ by the same. This rules out double or half speed, not a difference of a few percent.
  - Frame rate: 119.4 fps in most windows of 300 frames on the beach and in the battle, and 60–72 for about 30 s of one battle (the host holds 60 when frames are late). Not measured with the Mac otherwise idle. CPU energy about 2.0–3.0 W against 1.1–1.5 W at 60.
  - In a window on a 120 Hz screen, with the Metal HUD and sound (about 3 minutes, same day, no other game running, no red lines): 119.3 fps at the end of the run, 2.16 W of CPU energy, and of 67 windows of 300 frames the slowest 1% took 8.33 ms in 36 and 16.67 ms in 23. The other 8 reached 25 to 108 ms; what was on screen then is unknown. The frame step fell to hold 2 five times and came back each time, the longest for about 560 frames, near the start.
  - Not measured at 120: timed stomps and counters landing (the presses were blind), the opening's Bink movie.

### Frame generation on Android (`fg_grid`)

`fg_grid on` (PR #961) presents frame generation's generated frames and the game frame after them on the panel's measured refresh grid. Without it, a game frame a little late restarts the chain of desired present times from now, off the grid, and some game frames are on screen for 1 and 3 refreshes instead of 2: a judder in motion.

Measured on an AYN Thor (Adreno 740, 60 Hz panel) with Turnip (Mr Purple T30, Mesa 26.3.0-devel), 1.0.1, the 30 fps cap with frame generation x2 (Lossless, motion estimation 100 %), walking in one area, switching `DM_VK_FG_GRID` live in one run, about 70 s per phase (windows of 300 game frames, `panel up to frame` lines):

| Phase | `DM_VK_FG_GRID` | Game frames | 1 refresh | 2 refreshes | 3 refreshes | 4+ | Desired times on the grid | Frame time p50 / p95 | Presented fps |
|---|---|---|---|---|---|---|---|---|---|
| A1 | 1 | 2,098 | 0.2 % | 99.2 % | 0.2 % | 0.4 % (one 220 ms hitch) | 2,095 / 2,102 | 33.4 / 36.0 ms | 59.8–60.0 |
| B | 0 | 2,098 | 4.1 % | 91.6 % | 4.4 % | 0 % | 142 / 2,100 (the switch's window) | 33.4 / 36.5 ms | 59.7–60.0 |
| A2 | 1 | 2,096 | 0.6 % | 98.4 % | 0.9 % | 0.0 % | 1,932 / 2,100 (from the switch's window on: all) | 33.4 / 36.0 ms | 57.9–60.0 |

Off, 8.5 % of game frames were held for 1 or 3 refreshes; on, 0.4 % (A1) and 1.5 % (A2, its first window holding the switch). The game's own frame times and the presented rate do not change.

`dumpsys SurfaceFlinger --latency` on the game's layer, same setup at motion estimation 50 %, about 2 s each: with `fg_grid` off the compositor showed 47.4 of 60 frames a second (33 of 125 refreshes held an image twice, mostly dropped generated frames); on, 59.9 (125 of 125 refreshes a new image).

### Frame generation on Android (`fg_compositor_rotate`)

`fg_compositor_rotate on` (PR #961): while frame generation is on, the swapchain is made in the window's orientation and the compositor turns the picture to the panel, instead of the present drawing it pre-rotated into a swapchain in the panel's portrait orientation. On the AYN Thor above, pre-rotated, a black bar flashed along the picture's left edge (the portrait panel's first scanned rows), most where water filled the left of the picture, with frame generation on only and with `fg_grid` on or off. The frames themselves were clean: the generated frames (`DM_LSFG_DUMP`), a 60 fps screen recording (361 frames) and screenshots showed no dark left edge; the panel stayed at 60 Hz. With the compositor rotating (`DM_VK_PRETRANSFORM=0` live, then the profile switch; the layer still composed by the display hardware, transform 90), the bar was gone, and 59.4 and 59.9 of 60 frames a second reached the screen in two 2 s windows. Without frame generation the game is drawn pre-rotated as before.

## Memory

On the Mac, on the small layout, through the first battle: 4.2 GB resident with 1.6 GB of Metal allocations at 60 fps (3.1 GB resident at 30 fps at the same stage of an earlier run), the alias region mapped up to +1.25 GB of 3.12 GB, the Unreal heap up to 1.00 GB. Not measured over a long run or on an iPhone.

## Files and shaders

- `Vermillion/Content/Paks/Vermillion-Switch.ucas` / `.utoc` (6.9 GB, TOC version 3, Oodle in 256 KB blocks, not encrypted, 56,109 chunks: 52,123 export bundles and 3,985 bulk data) hold the cooked packages. `Vermillion-Switch.pak` (version 11, 477 MB, 4,461 files, index not encrypted) holds the rest: Wwise banks and `.wem` files, fonts, localization, configs and the global shader cache. 111 `.bk2` movies lie loose in the RomFS.
- Shaders: 45,824 unique (13,581 vertex, 28,296 pixel, 3,814 compute, 133 geometry), inline in the export bundles. The split takes 39 s. A first full Mac build compiles them in about 45 minutes on an M6 (10 GB of libraries).
- The movies draw through a material, `Vermillion/Content/UI/Movie/MovieBinkMaterial.uasset`, so no shader of their own had to be found.

## Sound

Three outputs: renderer 0 (48 kHz, 32 voices, `main+0x358ca1c`), whose frames are not silent only during the movie; Wwise's own AudioOut (`main+0x365061c`, beside `AK::EventManager` in `main`); and Unreal's mixer on renderer 1 (32 kHz, 64 voices, `main+0x30a4ff0`), silent through all 108,000 frames of the movie, the field and the battle. With the renderers silent in the field, the sound there is Wwise's: no clipping, RMS about 1,000 in `DM_AUDIO_DUMP`, which interleaves all three outputs. The sound itself is still to be listened to. Those measurements predate per-renderer audio blocks: the movie's frames on renderer 0 could then be overwritten by renderer 1's silence before they played, which has not been checked on this game.

## Input

- A notice about autosave comes first on an empty save (A). The opening movie, about 2.5 minutes, took neither A nor Plus as a skip. Blind A presses at the title start a new game, and pass the beach scene.
- With a save the title goes to Load (A, A); control comes back in about 40 s from boot, with no movie.
- On the beach the crabs are scenery, and the rock wall north of the start is passed at its west end, over the round ledges. The left stick walks relative to the camera. The first battle starts on touching a sprout on the upper ledge.
- In a battle, A opens Jump, chooses the target, and lands the stomp and the jump counter when pressed in time. Tutorial pages turn and close with A.

## Mac routes

The work folder's `run/` has `host.sh` (copies a host to `build/mlhost`), `boot.sh <log> [seconds] VAR=…` (headless), `see.sh`, `shots.sh`, `mash.sh`, `sum.sh`, `stop.sh`, `to_battle.sh` (from control at the beach start to the first battle), `fight.sh` (A once a second, with shots), `ab.sh` (the frame-rate comparison) and `rec.sh` (recording the prewarm list). `run/save_ref` holds the autosave at the beach start.

## Found on this game

General change first needed here:

- **More than one audio renderer** (`hle_audren.c`): [A game with more than one renderer](../../../peanuts-docs/reference/audio.md#a-game-with-more-than-one-renderer).

On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

## Open

- **Current (2026-11-05):** the translator deletes 22 bindless accesses in 22 shaders (22 compute; imageBuffer 22), whose results read 0: `0117c7c8fbb6a5f2` `1ca3816f389a18ce` `4361dbbe8797c4da` `43bbad1ccaa23ea7` `55d9bc02a957cfc0` `58ebebab3418e50d` `632d83ffd8db2071` `6a89a43f0576e2b2` `73c08353f5d37896` `7acf11f6ad2d5919` `855ea5d0afce0e9b` `997096cef1c7b5f6` `ac980d4c676534bc` `ace307c991c69468` `b0786eaacfe8e5e5` `b407c64ae334d810` `c25e6888e5ff5949` `c4ef1679388f7ce1` `c7db95be19f06c62` `e00fb401a551b766` `e3a0dc30ae36ab4f` `f73848747856be53`. The cause is not traced, and whether a route reaches them is not known.
- On the Mac, past the first battle nothing is tested. No IPA, no iPhone run.
- The sound has not been listened to, and no route was found to make Unreal's renderer sound.
- Android: Qualcomm's system driver is not playable (white beach, then a crash in the driver's shader compiler or in `malloc_usable_size`); not traced.
- Android: no 60 or 120 fps override is offered. Frame times and game speed per cap were measured only at the game's 30 (Thor) and not under a profile row; frame generation was measured on the Thor only.
- Android: a first launch on Turnip draws the beach white until a second launch or a prewarm seed; no seed is in the profile.
- Not played on Android: past the first battle on Cliffside Islet, the later islands, sailing, puzzles and bosses. Not run with the base game alone (1.0.0) or on Adreno 8xx.
