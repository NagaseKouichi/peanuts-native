# NBA 2K26 (`0100CBF022E18000`)

Updates 1.03 (`v196608`) and 1.10 (`v655360`) over the base game card (`v0`). Nintendo SDK 19.3.11, Visual Concepts engine on NVN with FMOD / `nn::audio` (`audren`). Modules `main`, `subsdk1` (`glslc.nss`, allocator hook only; no runtime `glslcCompile`), and `sdk` (`nnSdk`; `subsdk0` is `nnSdkEn`, identical `.text` and `.data` to `sdk`, left unloaded).

## Status

Playable on Android (Turnip 27.0.0-R2) at locked 30.0 fps (game-owned default) in both Docked and Handheld modes, and up to 60 fps (`DM_FPS_TARGET=60` / Frame rate cap 60) at 1.00x real-time game clock speed in both modes with synchronized audio and clean visuals.

Update 1.10 (`v655360`) is registered from a comparison of its `main` with 1.03's on a computer (its `subsdk1` and `sdk` are 1.03's): the frame-limit rows and the Offline MyCAREER words are ported to 1.10's addresses. It has not been run on a device yet.

## Tested on

AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 14.9 GiB RAM, Android 13 / SDK 33):

- **Turnip 27.0.0-R2 (`0x6863063`, Vulkan 1.4.367), Docked 30 fps (default)**: 13.5-minute active 5v5 Quick Play soak; median 30.0 fps (29.9-30.1 fps), 1 dropped frame in 24,600 (p99 33.33 ms), GPU busy median 17.3 ms, replay rec median 8.5 ms, peak RAM 3,121 MiB (`GAME 3.0G`), 0 audio underruns (`tempo 0.990-0.999`). Post-fix fast-skip cold launches verified 100% lit crowds, players, benches, and arena.
- **Turnip 27.0.0-R2, Handheld 30 fps (`DM_OPMODE=0`)**: ~4-minute active 5v5 Quick Play soak; locked 30.0 fps across 47 consecutive 5-second windows, 0 dropped frames in 7,200 (max p99 33.33 ms), GPU busy median 16.9 ms, replay rec median 9.3 ms, peak RAM 3,018 MiB (`GAME 2.9G`), 0 audio underruns, clean visuals across repeated cold launches.
- **Turnip 27.0.0-R2, Docked 60 fps (`DM_FPS_TARGET=60`, `DM_OPMODE=1`)**: median 54.6 fps (47.6-60.2 fps, mildly GPU-bound at 17.9 ms p50 GPU busy in 1080p Docked), replay rec median 12.6 ms, peak RAM 3,032 MiB, 0 audio underruns (`tempo 0.990-1.000`), 1.00x real-time game clock verified (13 s game clock in 12.90 s wall time), clean visuals.
- **Turnip 27.0.0-R2, Handheld 60 fps (`DM_FPS_TARGET=60`, `DM_OPMODE=0`)**: median 58.5 fps (up to 60.3 fps), GPU busy median 16.0 ms, replay rec median 10.8 ms, peak RAM 2,997 MiB, 0 audio underruns (`tempo 0.990-0.998`), clean visuals.
- **Qualcomm 676.0 system driver (`DM_VK_DRIVER=system`, driver ID 8, `0x802a4000`, Vulkan 1.3.128), Docked 30 fps**: boots and holds 30.0 fps in Quick Play (replay rec 14.4-16.4 ms, footprint 1,992 MiB) with lit crowds; scoreboard strip and GPU cost in Open.

## Builds

- `v655360` (`1.10`): `main=bfcffdc00177da09e0170798facab8f9`, `subsdk1=754d6d2a8e06f3244984af42e1cca6c9`, `sdk=df7a3960c74c3a4803f826c587153252` (only `main` differs from 1.03). Holds 60,735 unique NVN shaders (62 compute, 5 geometry, 57,928 pixel, 2,740 vertex; 344 in `main`, 60,391 in RomFS), 62 compute facts (identical to 1.03), and 2,740 pairs.
- `v196608` (`1.03`): `main=e7d2cd194bd65809aeca4fa9cef26fed`, `subsdk1=754d6d2a8e06f3244984af42e1cca6c9`, `sdk=df7a3960c74c3a4803f826c587153252`. Holds 59,667 unique NVN shaders (62 compute, 5 geometry, 56,866 pixel, 2,734 vertex; 344 in `main`, 59,323 in RomFS), 62 compute facts, and 2,734 pairs.
- Base XCI (`v0`) + Update NSP (`v196608`) loaded directly via NSP Direct (`0A`..`3P`, 55.46 GiB RomFS).
- Union shader tables (`shader_versions v196608 v655360`; `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv`, `shader_optional.tsv`, `shader_files.tsv`): 63,372 unique NVN shaders (62 compute, 5 geometry, 60,549 pixel, 2,756 vertex; 57,030 shared between 1.03 and 1.10, 2,637 only in 1.03, 3,705 only in 1.10 tagged `/v655360/`, 6,342 rows in `shader_optional.tsv`, 62 rows in `shader_facts.tsv`, 2,756 rows in `shader_pairs.tsv`, 120 entries in `shader_files.tsv`) extracted from Visual Concepts `.iff` ZIP archives indexed by `0A` (Oodle LZNA-compressed `.shader` blobs) and from the ZIP archives in `main`. Built on PC with `shader_split.py` and verified against the committed 1.03 tables byte for byte before running the union split; targeted splits (`DM_SPLIT_TARGETED=1`) match each version's full split byte for byte on PC (1.03 reads its recorded offsets, 1.10 scans its 69 shader-holding archives through `0A`). On 1.03, 59,662 of 59,667 shaders translated offline; 1.10 has not been prepared or translated on a device yet.

## Notes

- **Arena lighting**: the one-time arena light-probe bake samples bindless texture pool slots on their first frame; without `DM_VK_EAGER_TEX` they read empty black and players and crowd stay unlit. The profile offers it as an option and recommends it on every driver.
- The host and Vulkan changes the runs used are #1872, #1873 and #1874. The game owns its 30 fps (`fps_target 30`, `present_interval display`) while the Frame rate cap is unset.
- **Engine frame-limit rows** (`fps_lock`, 1.03 and 1.10): Visual Concepts' `g_FrameLockStruct` holds nine per-channel vsync locks (`main+0xbc9c5ac`, one `vsyncs_i32` row each) and the resolved lock (`main+0xbc9c5d4`), mirrored to `VCScreen`'s present interval at `[[main+0x9c745d8]+0]+0x8d1c`; all found by disassembly of `VCScreen_SetFrameLock`. On 1.10 the structure is at `main+0xbca47e8` (channels `main+0xbca480c`, lock `main+0xbca4834`) and the pointer at `main+0x9c7ca58`, with the same field offsets: `FrameLock_Request`, `FrameLock_GetFrameLock` and `VCScreen_SetFrameLock` are 1.03's code with other addresses. Without them a cap above 30 leaves the game at present interval 2 (30 fps); with them a cap of 60 runs at 1.00x game speed, and the game's own 30 comes back at the game-owned cap.
- **Offline MyCAREER** (option `DM_NBA_MYCAREER_OFFLINE`, off by default, 1.03 and 1.10): without a network the game stops MyCAREER at five places, and a loaded career goes to the City (`TK_WORLD`), whose gateway waits for the world server for good. The option's 23 code words (the comment above the rows in `game.tsv` names each place) keep the career on the game's own offline code: the main menu tile, the offline career save type, the build editor and the save load go through, and the chapter that would enter the City plays the career's next scheduled game instead (`MyCareer_PlayNextGame`, what Play Next Game calls). Found by disassembly and `DM_PROBE` runs; `TK_WORLD::Information()` is null offline, so one word adds the null check the draft screen's leaderboard read lacks. On 1.10 each of the eight patched functions is 1.03's code with other addresses (the same instructions once branch targets and global addresses are left aside), so the rows are the same words at the moved places; three words are encoded again for 1.10's addresses (the build editor's request global and the tail call to `MyCareer_PlayNextGame`).

## Open

- **Qualcomm 676.0 system Vulkan driver**: Renders a blocky corrupted strip on the bottom-right broadcast scoreboard bar and runs ~7-10 ms heavier on GPU (~24-27 ms vs ~17 ms on Turnip). Turnip is recommended automatically via `recommend driver.id=8 driver=18`.
- **Docked 60 fps GPU headroom**: Mildly GPU-bound on Adreno 740 at 1080p Docked (~54.6 fps median); Handheld 60 fps holds ~58.5-60 fps.
- **Online modes**: Require Nintendo / 2K servers; offline Play Now / Quick Play modes were validated. With Offline MyCAREER on, the City, MyCAREER's story scenes in it, VC purchases and online rewards stay unavailable; MyTEAM stays refused.
- **Update 1.10 not run yet**: import and Prepare of the base card with 1.10, play at 30 and 60 fps (the frame-limit rows) and Offline MyCAREER on and off are unchecked on a device. Other updates than 1.03 and 1.10 are not registered.
- **Untranslated shaders**: 5 of 59,667 shaders did not translate offline (none hit during Quick Play gameplay).

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK); device runs by the author, owner decision 2026-12-10. <!-- PEANUTS: on the 0.2.0 release list -->
