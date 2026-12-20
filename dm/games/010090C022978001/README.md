# Kingdom Hearts Final Mix (`010090C022978001`)

Program 1 of *Kingdom Hearts HD 1.5+2.5 ReMIX* (`010090C022978000`), base v0 (1.0.0). The member's `main.npdm` identifies `010090C022978001`. The collection menu is program 0 and has another `main` build. Kingdom Hearts II Final Mix (`010090C022978003`) is program 3 and has a profile of its own. The SDK modules of the three programs match.

The game draws with Vulkan, not NVN: `main` imports `vkCreateShaderModule` and `vkCreateViSurfaceNN`, and its shaders are SPIR-V modules embedded in `main`. The profile uses the guest Vulkan presentation path (#996): `scripts/pack_android.py` verifies the `guest_spirv` row instead of translating NVN shaders, and the launcher routes the game's Vulkan imports to the Android loader.

## Status

**Reaches player control on both drivers, on `dev` with the presentation path (#996).** On an AYN Thor (2026-11-30), a new game each time (New Game, Beginner, Camera Auto, Rumble On), from a fresh `files/temp/010090C022978001`: the title, the opening movie (skipped part way), Dive to the Heart (Sora walked and jumped onto the pedestals, took the sword and gave up the staff), the Shadow fights with the Attack command, the hit and prize tutorials, and the next stained-glass platform. No crash and no device loss on either driver.

| Driver | Recorded | Play | fps (15 s windows) | Frames over 34 ms | Memory peak |
|---|---|---|---|---|---|
| Turnip 27.0.0-R2 | 22.9 min | about 16 min with control | median 58.7, lowest 29.7 (the opening movie, which is 30) | 0.06 % | 792,648 kB |
| Qualcomm system | 18.0 min | 12 min of fighting, then the next platform | median 58.6, lowest 30.0 (the movie) | 1.31 % | 829,204 kB |

The slowest frame on both drivers was 483.6 ms, at a load. The memory peak is the game process's VmHWM. GPU busy was 12 to 21 % on Turnip and 27 to 28 % on Qualcomm's driver. The profile has no frame rate rows: the game paces itself on the host's 60 Hz vsync event. With the event at 120 Hz (`DM_VSYNC_HZ=120`) the game drew 117.5 fps but ran at double speed (a one-second walk covered about four seconds of ground, the first pedestal scene ended in under 6 s instead of about 30 s), so the engine steps once per vsync and 120 is not offered.

**Game speed is full at the launcher's default.** On the same Thor (2026-12-01), Turnip 27.0.0-R2, a test app from `dev` `e8240252` with this profile and #997's, a fresh pack and pipeline cache, a new Beginner game, about 28 minutes under control in Dive to the Heart (the pedestals, the Shadow fights, and the chest, the crate and the door on the next platform): Sora's idle loop, timed in a screen recording against a reference frame, took 2.00012 s (plus or minus 0.00007) over 27 loops in 54 s, 120 frames at 60, so 10 game seconds take 10.00 s. The host counted 60.0 fps (1,800 frames in 65 of 81 windows of 30 s; frame time median 16.62 ms, p95 20.62 ms, slowest 1,178 ms at a load). SurfaceFlinger showed 58.1 fps on the panel at 120 Hz, 0.01 % of frames over 34 ms, the slowest 50.9 ms. Memory peak 761,200 kB. No crash.

The launcher's frame rate cap does not reach this game. At the start the host logs `present cap 60 fps not applied: this main has neither a frame step nor an engine frame limit the host writes that fixes the rate`, and after the first run the in-game panel shows Game owned with every cap greyed out ("This game picks its own frame rate"). A cap of 30 sent while the game ran was refused the same way, and the frame rate and the animation loop (2.00004 s) did not change. Before a game's first run the list still offers 60, 30, 20 and 15 (`FrameRateCaps.targetCaps`, no answer from the host yet; not seen on the device), and picking one has the same result: the game keeps its own pacing at every setting, so the profile offers no cap of its own.

The game folder needs program 0's `base/romfs` beside the member: without it the game stopped at `rom:/SwitchSetting/Menu/WIN` (a guest crash in `sdk`). The run used program 0's RomFS without `Switch/Mare/MOVIE` (the menu's movies, 13 GB), and nothing asked for them. The library shows the folder as program 0 (an unsupported `010090C022978000` card, `LibraryScanner` reads program 0's title ID), so the game was added with the launcher's `add_game` intent, after which its card was Ready (still labelled `010090C022978000`).

No `vk_pipelines.keys` was written on either driver, as expected: the guest's pipelines go to the driver directly (`vka_guest.c`), not through the NVN replay's pipeline cache (`vka_pso.c`).

Packing, on the PC at `b2427d87` and again from the test app's tree for the runs above: `python scripts/pack_android.py <dump> --program 1` wrote a full folder pack of 70.5 MiB without `--no-shaders`, placeholders or external shader files, and the rewritten bank matched the `guest_spirv` hash. `spirv-val --target-env vulkan1.0` accepted all 48 embedded modules (26 vertex, 22 fragment; 46 distinct).

## Tested on

| | |
|---|---|
| Device | AYN Thor, Snapdragon QCS8550 / Adreno 740, 12 GB, Android 13 |
| Drivers | Turnip 27.0.0-R2 (Mesa 27.0.0-devel `2648b2059f`, Vulkan 1.4.367); Qualcomm system driver (Vulkan 1.3.128, build `69e13475cb`, 12/27/23) |
| App | test app `peanuts-native-0.1.9-dev`, commit `af3519c2`: `dev` `1ad7039e` with #996 (as of 2026-11-30, with its `vka_init` fix) and this profile |
| Pack | desktop folder pack from the same tree (`pack_android.py --program 1`, 70.5 MiB, bank verified) |
| Game | 1.0.0 (v0), program 1, with program 0's RomFS |
| Played | New game to the second stained-glass platform of Dive to the Heart, on each driver |
| Game speed run | 2026-12-01: test app from `dev` `e8240252` with this profile and #997's (`1d442c4f`), a fresh pack (70.5 MiB, bank verified), Turnip 27.0.0-R2 |

## Builds

| Module | Build ID |
|---|---|
| `main` | `badf2faf580b712464365c4d529d92c9` |
| `subsdk1` | `99e21f98a397434b534c1459fc38a2b8` |
| `sdk` | `bc204aae7319bab274894f1cc3f5da92` |

The IDs were read from the member's own v0 ExeFS. The SPIR-V bank in `main`'s decompressed memory image (`guest_spirv`):

| Offset | Size (with padding) | SHA-256 |
|---|---|---|
| `0x30c838` | `0x31ce8` | `8c7e503ad269efa6bd85b18eb19ed9d580fc9bdf8fd7e372df80f9150f52ebf4` |

The pack needs a dump folder with program 0 (`base/exefs`, `base/romfs`) and program 1 (`base/program/1/{exefs,romfs}`). The member's RomFS holds 17 files (7,586,936,221 bytes), `kh1_first.pkg` among them. A `.nup` of program 0 alone holds neither the member's code nor its RomFS. On the phone, the runs above used one folder per member holding program 0's ExeFS and RomFS (without its movies), the member's ExeFS and RomFS and the pack; the library still lists it under program 0's title ID, so it is added with `add_game` (see Status). There is no `shader_files.tsv`: the shaders are in `main`, not in RomFS files, so there is no file for a targeted split.

`mem_used` is the rounded image charge of `main`, `subsdk1` and `sdk` (70 MiB). The other memory rows were not measured on a device.

## Open

- The campaign past Dive to the Heart: Destiny Islands and the first worlds.
- Game speed on Qualcomm's driver (measured on Turnip only), and a stored cap at the start (only a cap changed while the game ran was tried).
- The library: a member folder shows as program 0, unsupported, until it is added by hand (`LibraryScanner` reads program 0's title ID).
- Prepare in the app: `dev` now Prepares a guest Vulkan game on the phone (it skips the split and the shaders, #1388); not yet tried with this game. Only the desktop folder pack above was used.
- A campaign save and its reload.
- No `smoke.tsv` yet: a `reach` needs the log's `[nvn] frame <n>` lines, and the guest Vulkan path logs none (checked in the 2026-11-30 and 2026-12-01 logs).

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK); device runs by the author, owner decision 2026-12-10. <!-- PEANUTS: on the 0.2.0 release list -->
