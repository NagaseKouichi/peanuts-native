# NEO: The World Ends with You (`010043B013C5C000`)

Update 1.03 (`v196608`) over the base game, SDK 10.4.1. **Unity 2019.4.16f1** (IL2CPP) with CRIWARE (`.usm` movies, `.cpk`) and FMOD, rendering with **NVN**, 64-bit. Modules `main`, `subsdk0` (Nintendo's movie library) and `sdk`. `sdk` and `subsdk0` are the same builds as [PICROSS S GENESIS & Master System edition](../010089701567A000/README.md)'s (Unity 2019.4, SDK 10.4.1).

## Status

**Plays on Android.** The profile started from `build_ipa_from_nsp.py`'s provisional profile; its alias region follows PICROSS S GENESIS's and its stack region is the Switch's own 2 GB (Found on this game); nothing else needed changing: every module converts with the rewriter as it is, and no game patch is needed. With Direct NSP loading (the base NSP, the 1.03 update and both DLC), the app prepared the game on the phone and ran it from a new game through the opening into play, with its CRI movies (hardware decode) and sound (2 audio underruns at the start, then none). The game reports update 1.03 running and both add-ons linked. No crash, no failed pipeline, and no `[RED]` line besides the Mac-only `gfx: mtl_*` statistics every Android run prints.

- **Turnip 27.0.0-R2**: 14.5 minutes of play. 60 fps (the median of the replay's 5 s pace readings 60.0; 172 readings, the lowest 39.9 while the first shaders loaded). Frame time p50 16.67 ms, p95 19.0 ms (medians over 169 windows of 300 frames; the worst window's p95 55.9 ms). 43 frames over 100 ms in the session, at loads and first shader use. Footprint up to 2.8 GB.
- **Boot smoke route** (`smoke.tsv`, `device_smoke.py`, Turnip 27.0.0-R2, a warm-up and 8 runs of 150 s from an empty save into the opening's Shibuya Scramble scene): 9 of 9 reached about 8,800 frames, 58.4 to 58.9 fps in the window, p95 17.1 to 17.7 ms. SurfaceFlinger over the same runs (`dumpsys SurfaceFlinger --latency` on the game's layer): 75,759 frames in 21.6 minutes, 58.4 fps, p50 and p95 16.68 ms, 99.3 % of frames on one refresh of the 60 Hz panel; the longer frames (up to 0.55 s) are at the loads.
- **Qualcomm's own driver (system)**: 2.3 minutes from the same save into play. 59.8 fps median (27 readings), frame time p50 16.66 ms, p95 25.3 ms (25 windows). Footprint up to 2.0 GB.

## Tested on

- AYN Thor: Snapdragon 8 Gen 2 (QCS8550, Adreno 740), 12 GB, Android 13.
- Turnip 27.0.0-R2 (StevenMXZ's release v39, `Mesa 27.0.0-devel (git-2648b2059f)`, driver version `0x6863063`, Vulkan 1.4.367).
- Qualcomm's own driver (system): driver build 69e13475cb of 12/27/23, driver version `0x802a4035`.
- The app's default settings.

## Frame rate

Game owned: the game presents at 60 fps by itself, and the profile offers no cap.

**Game speed: real time, at any frame rate.** The game steps by elapsed time, not by frames. Checked with the host's frame limiter, which holds any game below its own rate and makes a game that counts frames run slow: the same empty-save route (A every 5 s from 20 s, timed in seconds, so the presses fall at the same moments) ran twice at the game's own 60 fps (about 8,800 frames in 150 s) and twice with `DM_FPS_LIMIT=30` (`main: frame limit 30 fps`, 4,466 frames). The screenshots every 5 s show the same screens at the same seconds (the add-on notices at 70 s, the Shibuya Scramble and Hachiko scenes at 135 to 145 s), the capped runs at most a few seconds behind, with the gap not growing; a game that counts frames would have been about 70 s behind by 145 s. So 10 game seconds take 10 s at 60 fps and below it (2026-12-08, AYN Thor, Turnip 27.0.0-R2).

## Builds

| Module | Build ID |
|---|---|
| `main` | `59fdec2df3dffe4a8d2dc772025585b2` |
| `subsdk0` | `84e50460493a12f26100e5150fbff271` |
| `sdk` | `d9add76fc264863d85fbbd1d70076c76` |

The display version is 1.03 (the game's own version string), `v196608`; the profile's `build`, `package` and `shader_versions` rows all say `v196608`. The base game alone (`v0`) is not a build of this profile.

## Shaders

- `shader_split.py` writes 25,543 rows into `shader_map.tsv` (compute 21, geometry 2,402, pixel 9,248, vertex 13,872): 25,532 from the Unity Shader objects in the UnityFS bundles under `Data/` (`shader_groups /Data/=data`) and 11 whole GLSLC outputs in `main`.
- `shader_files.tsv` from a full split with `DM_SPLIT_FILES`. A targeted split (`DM_SPLIT_TARGETED=1`) reads 23 of the RomFS files and writes `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv` byte for byte as the full split does: on a Mac 16 s full, 4 s targeted.

## Found on this game

- **Memory.** `mem_reserve 0x340000000` and `mem_alias 0x318000000`, PICROSS S GENESIS's rows (the same SDK and Unity, whose allocator was refused with the survey's smaller alias region). Measured in the 14.5-minute run: the alias region mapped up to +3.21 GB of its 12.38 GB, no allocation refused.

- **Stack region.** `mem_stack 0x80000000`, Horizon's own 2 GB for a 39-bit address space (as Sea of Stars; reserved without commit, so no RAM). With the default 256 MB, one boot of five of the smoke route died at about 110 s: the game aborted in `nn::os::CreateThread` → `CreateAliasStackUnsafe` (`sdk+0x33e4dc`) on an `IL2CPP Threadpool worker`, with about 46 thread stacks mapped, 11 of them 8 MB, so a new 8 MB stack found no free place (as Super Monkey Ball Banana Rumble). With 2 GB the next 9 runs all passed.

## Open

- Only the start of the game was played (about 17 minutes in all): later days and the post-game were not reached.
- The run on the system driver was short (2.3 minutes).
- Other phones were not tried.
