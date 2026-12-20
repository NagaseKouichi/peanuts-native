# Need for Speed: Hot Pursuit Remastered (`010029B0118E8000`)

Update 1.0.3 (v196608) over the base game (v0), SDK 10.4.1. Criterion's engine (ported by Stellar Entertainment) on NVN, with Bink movies and Criterion's Bundle 2 (`.BNDL`) files. Modules `main`, `subsdk0` (GLSLC, NVN's runtime shader compiler; not loaded, nothing calls it), `subsdk1` (NintendoSDK_movie) and `sdk`.

Status: plays on the Mac (Apple M4, 2026-10-28): boot, the Autolog connection screen (offline, it goes on by itself), the career map, car select and whole races (Grand Ocean Road, Mystic Lake Road, South Face Drive, First Offence with the gold medal), at 60 fps with sound, a Switch Pro Controller and saves. In two sessions of 7 and 11 minutes: no crash, no new red line; at 60 fps 81% of the 300-frame windows held 16.7 ms (the others, menus and loading screens, 18 ms), 0.37% of the frames dropped, GPU 6.3 ms a frame (p50), the main thread about 4 ms.

## Tested on

A contributor's tests on 1.0.3 (routes and durations not recorded):

- **iPhone 18 Pro Max** (`iPhone19,3`, iOS 27.0.1, 2026-10-30; Xcode 27.1, a free Personal Team, `com.apple.developer.kernel.increased-memory-limit`): works and looks good. The log passed 6,000 frames with no crash and no missing shader; sampled windows held about 16.7 ms, which does not measure whole races. Some audio underruns; the same `nvnDeviceGetInteger` and format 0x27 lines as on the Mac.
- **Mac** (Apple M4, macOS 26.6.2, Xcode 27.1, 2026-10-29): reaches the menu at 30 fps, before the 60 fps profile. 55 seconds under Metal API validation: 1,200 frames and the startup logos, no crash or missing shader, all 2,154 shaders compiled.

Android, 2026-12-07: Retroid Pocket G2 (Snapdragon G2 Gen 2, Adreno 735, 8 GB, Android 15), a test app built from `dev` (`2871f236`) with this profile, update 1.0.3 (`.nup` of the base and the update, pack from the same tree: all 2,154 of the profile's shader keys, 2,447 Vulkan modules, every one valid for `spirv-val`), Standard performance mode, SGSR 1, no frame rate cap, build ID `799d1061…` in the log. Figures from the log's 5-second readings. The player saw no glitch: the prerendered movies, music and pictures as expected.

- **Turnip 27.0.0-R2** (Mesa 27.0.0-devel `2648b2059f`): 33 minutes, 8 or 9 races on desert, forest and coast routes, in rain and dry weather, on fast and slow cars. All 400 readings at 58.6 fps or more (median 60.0); on-screen frames p99 16.85 ms (median of the windows), 22 dropped presents in all. GPU busy p50 10.7 ms (the highest 5-second p90 20.5 ms). Footprint 2,899 MiB at the start, 3,112 MiB at most, 2,335 MiB at the end: no growth. Android's thermal status 0 at every one-minute sample (`dumpsys thermalservice`). Audio: 132 underruns in 998,000 callbacks (199 ms zero-padded). `dumpsys meminfo` reads the app at about 70 MB PSS: the guest's memory is in placed and file-backed maps it does not count, so the footprint above is the figure to compare. No crash.
- **Turnip T30** (26.3.0-devel `62ac221a33`): 6 minutes, a race: all 69 readings at 58.2 fps or more (median 60.0), GPU busy p50 7.1 ms, footprint peak 3,119 MiB, 21 audio underruns in 168,000 callbacks.
- **Qualcomm's driver** (system, build `ae801e1e7c`): 6 minutes, a race: median 59.7 fps, 65 of 75 readings at 58 or more (the lowest 53.9), GPU busy p50 14.1 ms (p90 up to 19.4 ms), footprint peak 2,586 MiB, thermal status 0, 51 audio underruns in 186,000 callbacks.
- On all three the only `[RED]` lines are the two `nvnDeviceGetInteger` items (0x60, 0x61) noted above for the Mac and a view of a format 0x27 image in a format its list lacks, viewed in its own format (once or twice a run).

## What it needs

| Setting | Where | Why |
|---|---|---|
| The shaders of `SHADERS.BNDL` | `shader_split.py` `bnd2_shaders` | the 2,112 GLSLC outputs are in zlib resources of a Criterion Bundle 2 ([GLSLC outputs in Criterion's Bundle 2 resources](../../../peanuts-docs/reference/shaders.md#glslc-outputs-in-criterions-bundle-2-resources)) |
| `fps_target 60`, `present_interval display` | [`game.tsv`](game.tsv), `hle_fpslock.c` | 60 fps (30 on the Switch), see [Frame rate](#frame-rate) |
| The frame limiter's spin cut (`main+0x4835a4`) | [`patches.tsv`](patches.tsv) | the engine's own 30 fps wait |
| Metal encoding on its own thread (host default on the Mac since 0.1.11, as on iOS) | none (`nvn_rec.h`) | the game waits on its fence every frame; see [Frame rate](#frame-rate). The profile set `enc_thread on` until then |

The rest of the profile is what `profile_guess.py` made of the survey: the 3.25 GB heap of the hardware pool, no virtual address memory.

The reader's [resource checks](../../../peanuts-docs/reference/shaders.md#glslc-outputs-in-criterions-bundle-2-resources) change nothing on 1.0.3: over all 3,370 bundles (161 of them stored, the rest compressed; 518,261 blocks) the output is byte for byte that of the unchecked reader, nothing is rejected, and `SHADERS.BNDL` gives the same 2,112 GLSLC outputs.

## Frame rate

- **Current: 60 fps.** The engine has a 60 fps mode: a uint32 at `main+0xf0043c` (0 at boot) makes it take its frame time from the timer object at `[main+0xed96a8]` (+0x30 the frame in system ticks, +0x28 a tenth of it) and step the game by the floats at `[main+0xeffc60]` +0x30 (2D) and +0x50 (3D). All of these already hold 60 fps values when the game runs (320,000 ticks, 1/60 s): the host writes the mode switch (`hle_fpslock.c`, `MODE_U32`) and keeps the others at the target (`TICKS_U32`, `SECS_F32`; at 30 it writes 640,000 and 1/30). At 30 fps the frame limiter (`main+0x483530`) spins on the system tick (`main+0x86f070`) until `[x19+0x20]` ticks per frame have passed; the rewriter cuts its branch back (`main+0x4835a4`), and the host paces the presents (`present_interval display`; the game asks for interval 2). From masagrator's FPSLocker config for this build (FPSLocker-Warehouse, `patches/010029B0118E8000/799D1061182C1302.yaml`; the frame-time instruction found by theboy181); each value was checked in the running game before writing.
- **Resolved: 18.1 ms frames (55 fps) in races at 60.** The game calls `nvnSyncWait` twice a frame on a fence it places after its submission, so with Metal encoding on the submit thread the frame was the game's work (about 4 ms) plus the host's encoding (2.5 ms) plus the GPU (6.3 ms) in series. A lower frame-tick target (66, 80, 120 fps) and handheld mode (GPU 5.4 ms) changed nothing; with `DM_NVN_ENC_THREAD=1` the race frames hold 16.66 ms (p95 16.9–17.5). The profile's `enc_thread on` made that the Mac default for this game; since 0.1.11 it is the Mac default for every game (owner decision 2026-12-07, not run on a Mac after the change), and the row is gone.
- Game speed at 60 was checked by play: races, the timer and the AI run at normal speed.

## Rendering

- **Resolved: a crash at the first loading screen** after `texture upgraded to allow format views` (a 4096x1024 texture, base format 73, sampled as format 70): the upgrade's copy ended the render pass while the draw bound its arguments ([A texture upgrade while a draw binds its arguments ends the pass](../../../peanuts-docs/reference/rendering.md#a-texture-upgrade-while-a-draw-binds-its-arguments-ends-the-pass)).
- **Current:** `vertex attribute format 0x27 (8 / 16-bit integer) feeds a float input`, converted on the CPU at replay; no visible effect.
- `nvnDeviceGetInteger` items 0x60 and 0x61 are answered 0, as before; no visible effect.

## Services

- Autolog, the game's online layer, finds no network (`nifm` answers as offline) and the game goes on to the career map after its connection screen.

## Found on this game

General changes first needed here; each applies to every game:

- [GLSLC outputs in Criterion's Bundle 2 resources](../../../peanuts-docs/reference/shaders.md#glslc-outputs-in-criterions-bundle-2-resources) (`shader_split.py`)
- [A texture upgrade while a draw binds its arguments ends the pass](../../../peanuts-docs/reference/rendering.md#a-texture-upgrade-while-a-draw-binds-its-arguments-ends-the-pass) (`nvn_mtl.m`)
- `hle_fpslock.c`: frame times in system ticks, frame steps in seconds and a mode switch as frame-limit fields; `nvn_rec.h` `rec_on`, the encode thread this game first set with `enc_thread`

## Engine frame-limit row (`fps_lock`)

Five `fps_lock` rows for main `799d1061182c1302e08e706b84ce76e5` (1.0.3; until 2026-12 rows of `hle_fpslock.c`'s `k_locks`): Criterion's frame timing. A uint32 in main's
bss (`main+0xf0043c`, `mode_u32`) selects the engine's 60 fps mode, in which it takes its frame time from the timer object at `[main+0xed96a8]`: `+0x30` the frame in system ticks (19.2 MHz,
640,000 at 30 fps; `ticks_u32` scale 19200000) and `+0x28` a tenth of it (scale 1920000); the game's own step, at `[main+0xeffc60]` `+0x30` (2D) and `+0x50` (3D), is a float of seconds per
frame (`secs_f32`). Its limiter, a spin on the system tick at `main+0x483588..+0x4835a4`, is cut by the rewriter (`patches.py`). From masagrator's FPSLocker config for this build
(FPSLocker-Warehouse, `patches/010029B0118E8000/799D1061182C1302.yaml`; the frame-time instruction found by theboy181).
