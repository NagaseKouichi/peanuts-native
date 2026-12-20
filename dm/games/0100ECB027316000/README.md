# Japanese Rural Life Adventure (`0100ECB027316000`)

Update 1.2.0 (v524288) over the base game. SDK 20.5.21, the same `sdk` and `subsdk0` builds as Hollow Knight's (`c668ae02…`, `a870a783…`). Unity 6000.0.60f1 (IL2CPP) on NVN, with FMOD for the sound. Modules `main`, `subsdk0` (`NintendoSDK_movie`) and `sdk`.

## Status

Plays on an AYN Odin3 on Qualcomm's driver and on Turnip Gen8 V39, from the title to the village and the first tasks: no crash, no `[RED]` line beyond the expected stubs ([Tested on](#tested-on)). Caps of 30, 40, 45, 60 (the default), 90 and 120 fps, game speed normal at each ([Frame rate](#frame-rate)). The ground (the tilemap layer) goes black for single frames with the replay's default `DM_VK_BAR_KEEP=1`; `DM_VK_BAR_KEEP=0` removes it ([Open](#open)).

## Tested on

- 2026-12-09, AYN Odin3 (Snapdragon 8 Elite, Adreno 830, 16 GB, Android 15), the test app `dev.nxnative.android.peanutstest` built from `main` `663e598b` (0.1.11) with this profile, a pack made on a Windows PC from the same tree, build ID `46ea3366…` in the log:

  | Driver | Cap | Result |
  |---|---|---|
  | Qualcomm (system), Vulkan 1.3.284 | 60 | 60.8 fps median, frame time p50 16.5 ms, p95 18.0 ms; GPU busy 0.8 ms a frame; memory footprint 0.82 to 0.89 GB; save written |
  | Qualcomm (system) | 120 | 119.5 fps after the first 10 s, GPU busy 1.0 ms a frame |
  | Qualcomm (system) | 30, 40, 45, 90 | played by the tester, game speed normal |
  | Turnip Gen8 V39 patched (Mesa 27.0.0-devel `2648b2059f`, driver ID 18) | 90 | 89.3 to 90 fps, frame time p50 11.11 ms, GPU busy 2.0 ms a frame; 86 pipelines made from an empty cache, no crash |

  The tables of this pull request are the ones the device ran with, but for `shader_map.tsv`'s header line (the profile's `shader_note`), regenerated on `dev`.

- 2026-12-11, the same Odin3 on Turnip Gen8 V39, the test app built from this branch on `dev` (`feb0a1f4da60`, shader chain `077302b21a05`) with `baseline 1`, the app's cap at 90: the smoke route ([Smoke route](#smoke-route)) with `peanuts/scripts/device_smoke.py`, a warmup run and ABBA, 130 s each: PASS, 89.9 to 90.0 fps over the window, frame time p50/p95 11.11/11.2 ms, frames 11468 to 11489 by the stop; no crash, hang, `[RED]` or `[gate]` line, no shader missing from the library, no failed pipeline.

## Smoke route

`smoke.tsv` is a phone's route only (`android_*` rows): an empty save, A on the title, A on slot 1's New Game, Down three times to OK on the character screen and A, then A every 3 to 4 s through the train ride and the arrival into the first task ("Weed the area around the entrance", player control from about 90 s); Left and A on the weeds beside the path, Right and A on the other side, a walk down and up. The presses are in seconds. `reach 4800@125` leaves room for the default 60 fps cap (the runs at 90 had presented about 11,000 frames by then).

## Builds

| Version | Display | `main` build ID | `subsdk0` build ID | `sdk` build ID |
|---|---|---|---|---|
| v524288 | 1.2.0 | `46ea33662e6ed4d02fd5c5f335310f86` | `a870a783a09f57256d3630b73485398e` | `c668ae02ea221e429677aa61d3dab7c6` |

## Files and shaders

- RomFS: 131 files, 0.13 GB: the player's serialized files under `Data/` (`globalgamemanagers`, `sharedassets*.assets`, `unity default resources`) and 68 UnityFS bundles under `Data/StreamingAssets/aa/Switch/` (Addressables).
- `shader_split.py` reads the Shader and ComputeShader objects through `unityfs.py` (Unity 6000.0) and the 11 GLSLC outputs Unity's player keeps in `main`: 590 shaders (259 vertex, 263 pixel, 67 compute, 1 geometry), 262 variation pairs; 3 vertex shaders paired as single-stage programs with a cover of 2 pixel shaders. The conflicts table is empty. 626 Vulkan modules, every one valid for `spirv-val`; the library is 1.9 MB.
- `shader_files.tsv`: the 11 files that hold shaders. Full split 2.3 s, targeted split 2.4 s (Windows 11, x86-64); the four tables of the two are the same, byte for byte, and the profile's.

## Memory

The survey's keys, which are Hollow Knight's: the NPDM declares 16 MB of system resource, `main` never sets a heap, and Unity maps its memory itself in the alias region (a 5 GB block with a 4.375 GB alias region). No `mem_used`.

`baseline 1`: the game takes default gate 1 (`DM_VK_IMG_DECL_REMAKE`); its runs print no `[gate]` line, so the gated switch is never read on this game's path. Epoch 2 (`DM_VK_IMG_DEAD`, `DM_VK_TEX_LINGER_FRESH`) came after these runs, so the game stays at 1 until a run with them.

## Graphics

- `depth_mode zero`: the game sets near = 0 at startup (`[nvn] depth mode near=0` in the log). Without the key the pipeline bases made before the game runs were prepared for the other mode and made again (`shader parts: the game's depth mode (near = 0) is not the one they were prepared for`).

## Frame rate

- Unity 6 steps by the time that passed, as Hollow Knight does: `present_interval display` with the host's frame limiter, 60 fps by default (`fps_limit 60`), caps from 30 to 120 (`fps_limit_min 30`, `fps_limit_max 120`, `fps_modes 30,40,45,60,90,120`). 90 and 120 are offered on a panel of 120 Hz.
- The tester played each cap and found the game speed normal; it was not measured against a clock.

## Found on this game

The single black frames of the ground with `DM_VK_BAR_KEEP=1` ([Open](#open)).

## Open

- **The ground black for single frames** (the tilemap layer; the trees, houses, the character and the interface stay). On the Odin3 on Qualcomm's driver a 15 s screen recording of play had 4 such frames (mean luma 103 → 69 for one frame) with the default `DM_VK_BAR_KEEP=1`, and 0 in 15 s of the same play with `DM_VK_BAR_KEEP=0` (`env.txt`); the replay statistics line counts 38 game barriers a frame inside a draw pass, all taken inside it. A barrier the replay keeps inside the pass orders something the following draws need here; which write it is has not been tracked down. Until then the game needs `DM_VK_BAR_KEEP=0`, which a profile cannot set.
- A run of 10 minutes or more per driver, the memory peak, and the game speed measured against a clock.
- The app's own import and Prepare of the NSPs (the runs used a pack made on a PC).
- A prewarm seed: the system driver's pipeline keys are attached to the pull request; Turnip's run ended before its keys were written.
