# Batman: Arkham City (`01003F00163CE000`)

Update v65536 over the base game; the base NSP is a 7.9 MB stub and the update holds the game (11.84 GB of RomFS), as with Batman: Arkham Knight. SDK 14.3.0, the same `sdk` build as Batman: Arkham Asylum's and Batman: Arkham Knight's (`2aef2cff…`). Rocksteady's Unreal Engine 3 on NVN, with Wwise for the sound and CRI Sofdec for the movies (`.usm`). Modules `main` and `sdk`.

## Status

Plays on a Retroid Pocket G2 on Turnip 27.0.0-R2 and on Qualcomm's driver: 30 minutes of play per driver at 30 fps from an empty pipeline cache (the campaign's first missions, the open world, fights and interiors), no crash, no shader missing ([Tested on](#tested-on)). Eight of its packages are compressed as whole files, which `shader_split.py` did not read (#2031): without their 347 shaders Batman, other characters and many buildings drew incomplete or black. #2096 reads them; with it the split finds all 20,570 shaders ([Files and shaders](#files-and-shaders)). The runs were on a build of this profile with #1773's `vertex_ab` change and the encoder ring change of #2259, both since on `dev` (#2371 and #2372). Without #2259 the game crashed inside Qualcomm's driver after 4 to 6 minutes, from the command encoder's ring, not this profile ([Qualcomm's driver](#qualcomms-driver)). `mem_used 0x4e00000` (78 MB) is `profile_guess.py`'s figure from the rewritten modules; the other memory keys are the survey's (`mem_stack` and `app_pool` are left at the defaults, which are their values); the NPDM declares 0 MB of system resource. Caps of 30 (the default), 40 and 60 fps, measured on Turnip 27.0.0-R2 ([Frame rate](#frame-rate)).

## Tested on

- 2026-12-05, Retroid Pocket G2 (Snapdragon G2 Gen 2, Adreno 735, Android 15, 8 GB), test app `dev.nxnative.android.peanutstest`, Turnip T30 (26.3.0-T30-1.4.359), build ID `e7e57340…` in the log: the title, the main menu and the open world, about 5 minutes. That APK also had replay performance changes that are not part of any pull request, and a library built with the eight packages decoded outside the repository, so it is not a run of this profile on `dev`.
- 2026-12-07, the same Retroid Pocket G2, test app `dev.nxnative.android.peanutscity` built from this branch on `dev` `d626de1b` (`d5f47e4d`, before #2096 took the whole-file packages: the same tables, byte for byte) with #1773's `vertex_ab` change (the library build stops at `0054506d72ab89e9` without it), its pack of 20,570 shaders and 22,314 modules made with the tools of `df7fcac6` (the app played the library's earlier version of the same ABI, as its log says), build ID `e7e57340…` in the log, 1920×1080, the game's 30 fps, a save past the opening in the open world:

  | Driver | Run | Frames / time | Frame time p50 / p95 (median of the 10 s windows) | Memory (the `:game` process, PSS) | Result |
  |---|---|---|---|---|---|
  | Turnip 27.0.0-R2 (Mesa 27.0.0-devel `2648b2059f`) | play, gliding, fights and the streets | 20,876 / 11.6 min (29.9 fps) | 33.33 / 35.73 ms (worst window 39.44) | — | no shader missing, none refused by the driver; 10 frames over 100 ms, loads and streaming (the longest 1.2 s, the first load) |
  | Turnip 27.0.0-R2 | soak, standing in the open world | 63,671 / 35.4 min | 33.33 ms, none dropped | 1,975 → 2,001 MB, flat after the first 5 minutes (graphics 1,022 → 1,023 MB) | no error |
  | Turnip 27.0.0-R2 | smoke route (`device_smoke.py`, AB with one APK) | 2,400 reached in 3 of 3 runs, 30.0 fps in the window | 33.34–33.36 / 34.64–35.77 ms | — | no `[RED]`, 0 shaders not in the library |
  | Qualcomm `ae801e1e7c` (01/03/25) | soak, standing | 3 min 43 s, then 5 min 41 s | 33.32 / 34.84 ms | 1,742 → 1,768 MB | `SIGSEGV` in `vulkan.adreno.so+0x1f2998` on the `vk-enc` thread, both times |
  | Qualcomm, with `DM_VK_ENC=0` (test only) | soak, standing | 60,783 / 34 min | 33.33 ms, none dropped | 1,738 → 1,769 MB, flat after the first minute (graphics 716 → 718 MB) | no error |
  | Qualcomm, with `DM_VK_ENC=0` (test only) | play | 18,533 / 11.3 min (27.2 fps) | 33.58 / 48.61 ms (worst window 99.95) | — | 17 to 26 fps while moving: the replay thread records 30 to 50 ms a frame at 1,300 to 1,700 draws, the GPU 18 to 25 ms |

  The smoke route does not run on Qualcomm's driver: the app's control door refuses Play with "Turnip recommended" where a custom driver can load, the dialog a player passes with "Play anyway".
- 2026-12-08, the same Retroid Pocket G2 and app, now built from this branch with #1773's `vertex_ab` change and the encoder ring change of #2259 (both since on `dev`, as #2371 and #2372), the same pack:

  | Driver | Run | Frames / time | Frame time p50 / p95 (median of the 10 s windows) | Result |
  |---|---|---|---|---|
  | Qualcomm `ae801e1e7c`, encoder on | soak, standing where it crashed | 73,499 / 41.5 min | 33.33 / 34.49 ms | no error; 482 of 488 5 s windows at 30.0 fps (the others a pause to reconnect adb); 1,775 → 1,784 MB |
  | Qualcomm `ae801e1e7c`, encoder on | play | 17,871 / 10 min (29.9 fps) | 33.34 / 35.57 ms | no error; 118 of 119 windows at 29.5 fps or more (the other the first load); recording 10.6 ms a frame, 15.6 at most, at up to 1,103 draws |
  | Turnip 27.0.0-R2 | smoke route, the APK without and with the ring change (ABBA) | 2,400 reached in 4 of 4 runs, 30.0 fps in the window | 33.34–33.42 / 34.73–35.67 ms | no `[RED]`, 0 shaders not in the library |
  | Turnip 27.0.0-R2, cap 40, 1920×1080 | play: gliding, fights, the streets | 12,129 / 5.2 min | 25.00 / 25.12 ms (worst window 32.20) | no error; 45 of 61 windows at 39.5 fps or more, the others 36.6 to 39.3; GPU busy p90 at most 17.6 ms |
  | Turnip 27.0.0-R2, cap 60, 1280×720 (SGSR 1 to the panel) | play: gliding, fights, the streets | 16,866 / 5.0 min | 16.67 / 17.01 ms (worst window 26.12) | no error; 32 of 61 windows at 59.5 fps or more, about 10 at 57 to 59.4 and about 16 at 50 to 56; GPU busy p90 at most 9.8 ms |
  | Turnip 27.0.0-R2, cap 30, 1920×1080 | **play soak** from an empty pipeline cache: the campaign's first missions, gliding over the open world, fights, interiors | 56,238 / 30.3 min at 30 | 33.33 / 33.39 ms (worst window 41.66) | no crash, no shader missing, no device-lost line; 348 of 366 windows at 29.5 fps or more; 99 to 1,433 draws a frame, 61 pipelines made, 640 MB read in the loads; PSS 2.71 → 2.93 GB while new areas came in, then flat (2.92 GB at the end, back in places already seen) |
  | Qualcomm `ae801e1e7c`, with #2259, cap 30, 1920×1080 | **play soak** from an empty pipeline cache: further missions, a Catwoman segment, the open world, interiors | 56,028 / 31.3 min | 33.33 / 33.40 ms (worst window 38.95) | no crash, no shader missing, no device-lost line; 348 of 373 windows at 29.5 fps or more; 4 to 1,451 draws a frame, 64 pipelines made, 1.4 GB read in the loads; PSS 1.85 → 2.32 GB, the log's footprint 1,581 MiB at most and 1,428 MiB at the end |

  The game opens two audio outputs: the 6-channel one it plays through had 0 underruns in both soaks; the second, stereo one it opens and never feeds (0 blocks queued at every callback), so every callback of that one counts as an underrun, in every run.

## Builds

| Version | Display | `main` build ID | `sdk` build ID |
|---|---|---|---|
| v65536 (update) | 1.0.1 | `e7e57340fb0313d12013749cf5f6770f` | `2aef2cffb104ee7c9e212fd2f4c731e9` |

## Files and shaders

- RomFS: 2,834 files, 11.84 GB: 2,622 cooked packages (`BmGame/CookedSwitch/*.xxx`), the texture caches (`*.tfc`), Wwise banks (`.bnk`), Sofdec movies (`.usm`) and the global shader cache (`GlobalShaderCache-Switch.bin`).
- The packages' chunks are Oodle, mostly Kraken (`8c 06`), some Leviathan (`8c 0c`), Mermaid (`8c 0a`) and Selkie (`8c 0e`).
- `shader_split.py` with #2096: 20,570 shaders (16,965 pixel, 3,604 vertex, 1 geometry). `shader_files.tsv`: the 1,284 files that hold them. Full split 61.0 s, targeted split 10.7 s (x86-64 Linux, WSL2, the ooz worker); the four tables of the two are the same, byte for byte, and the profile's.
- **Eight packages compressed as whole files** (`BmGame.xxx`, `Engine.xxx`, `Startup.xxx`, `Core.xxx`, `GFxUI.xxx`, `AkAudio.xxx`, `IpDrv.xxx`, `OnlineSubsystemSwitch.xxx`, each with a `.uncompressed_size` file beside it). Such a file is a run of compressed chunks from its first byte: the package tag, then the block size `0x20000` where a package has its file version, so `dev`'s `ue3_package` refuses it and it was scanned whole, finding nothing (#2031). #2096 takes that form (`ue3_package` accepts the block size there, `ue3_body` reads the first chunk at 0): 347 more shaders (474 records in `BmGame.xxx`, 139 in `Engine.xxx`, 12 in `Startup.xxx`), the other 20,223 the same. Its key set is the one of the library built from the same packages decoded outside the repository, which played on the device with no shader missing (before: `[RED] vk: shader … is not in the shader library`, 6 to 8 % of draws skipped). Banana Native's split reads these packages too (`ue3_chunk_start`): run on the same RomFS it found all 37 shaders the device saved with `DM_NVN_SHDUMP`, byte for byte.
- `shader_key_skip 0x770+0x78`: the control section's GLSLC compile information is hashed as zeros, so the keys of the shaders the game builds at run time match the split's.

## Frame rate

- 30 (the default, the game's own), 40 and 60. `UGameEngine::GetMaxTickRate` (`main+0x95e6f0`) returns the float at `GEngine` + `0x6f8` (`GEngine`: `main+0x2a880e0`), and `appUpdateTimeAndHandleMaxTickRate` (`main+0xff1240`) steps the game by the time that really passed, cut to `MaxDeltaTime` at `+0xa20`, as in Batman: Arkham Asylum (`+0x758`, `+0x760`). The host writes the frame limit's rate to the first (`fps_memory … target_f32`) and `4.4 / (fps + 60)` s to the second (49 ms at 30, 44 ms at 40, 37 ms at 60, above each cap's frame time), and presents a frame at each display tick (`present_interval display`: the game asks for interval 2).
- Measured on the Retroid Pocket G2 with Turnip 27.0.0-R2 ([Tested on](#tested-on)): at 40 (1080p) the cap holds with the GPU at 17.6 ms at most; at 60 (720p) the GPU stays under 10 ms, and the windows at 50 to 56 fps come while gliding fast over the city, with the game's own CPU work the limit. Since a step is the time that passed, a frame under the cap is shorter on screen, not slower in the game. A faster phone should hold 60 more often.

## Qualcomm's driver

Both crashes read the first byte past the command encoder's ring (`vka_enc.c`, `malloc(8 << 20)`, `RING`): the fault address is the page after the ring's 8 MB scudo mapping (`73889f1000-73891f2000 rw-p [anon:scudo:secondary]`, then `73891f2000 ---p`), with the driver's pointers in `x3`/`x4`/`x5` 32, 24 and 16 bytes before the end, called from `enc_main` (`vka_enc.c:475`). Qualcomm's driver reads past the end of a call's data that the encoder copied to the ring's last bytes; Turnip does not, and ran 35 minutes. With the encoder off (`DM_VK_ENC=0`) the same place ran 34 minutes, so the ring needs room past its end, for every game on Qualcomm's driver: a change of its own, not this profile's (#2259, on `dev` as #2372). Off, the replay thread makes the driver's calls itself, too slow there to hold 30 fps while moving. With #2259's room past the ring the encoder stays on, and the game ran 41.5 minutes standing and 10 minutes of play on Qualcomm's driver at 30 fps.

## Open

- The 40 and 60 caps on Qualcomm's driver (measured on Turnip only), and the game's speed at 40 and 60 timed against 30 on the device.
