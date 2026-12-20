# Kingdom Hearts II Final Mix (`010090C022978003`)

Program 3 of *Kingdom Hearts HD 1.5+2.5 ReMIX* (`010090C022978000`), base v0 (1.0.0). The member's `main.npdm` identifies `010090C022978003`. The collection menu is program 0 and has another `main` build. Kingdom Hearts Final Mix (`010090C022978001`) is program 1 and has a profile of its own. The SDK modules of the three programs match.

The game draws with Vulkan, not NVN: `main` imports `vkCreateShaderModule` and `vkCreateViSurfaceNN`, and its shaders are SPIR-V modules embedded in `main`. The profile uses the guest Vulkan presentation path (#996): `scripts/pack_android.py` verifies the `guest_spirv` row instead of translating NVN shaders, and the launcher routes the game's Vulkan imports to the Android loader.

## Status

**Reaches player control on both drivers, on `dev` with the presentation path (#996).** On an AYN Thor (2026-11-30), a new Beginner game each time (Rumble On), from a fresh `files/temp/010090C022978003`: the title, the opening movie (skipped part way), Roxas's room and the Usual Spot scenes (skipped), then Twilight Town on day 1. As Roxas the player walked the market and the back alleys, climbed onto the rooftops, jumped, and talked to the shops and townspeople with the Talk reaction command (the investigation of the stolen things). No crash and no device loss on either driver.

| Driver | Recorded | Play | fps (15 s windows) | Frames over 34 ms | Memory peak |
|---|---|---|---|---|---|
| Turnip 27.0.0-R2 | 16.6 min | 12 min in the field (walking, jumps, talks) after the start | median 57.9; the windows under 50 are the opening movie (30) and the skip's load (19.6), two at 33 to 34 fall on gaps in the sampling | 0.04 % | 739,096 kB |
| Qualcomm system | 35.7 min | about 15 min played, the rest in the field without input | median 59.4, lowest 29.3 (the movie) | 0.46 % | 780,392 kB |

The game's own frame counter (`[vk] fps`, every 15 s) read 60.0 in the field on both drivers; its only lines under 55 are the movie's (29.9 to 30.0). The slowest frame was 483.6 ms on Turnip and 466.6 ms on Qualcomm's driver, at loads. The memory peak is the game process's VmHWM. GPU busy was up to 51 % on Turnip and up to 78 % on Qualcomm's driver. The profile has no frame rate rows: the game paces itself on the host's 60 Hz vsync event (Kingdom Hearts Final Mix, the same engine, runs at double speed with the event at 120 Hz, so 120 is not offered; not tried on this game).

**Game speed is full at the launcher's default.** On the same Thor (2026-12-01), Turnip 27.0.0-R2, a test app from `dev` `e8240252` with this profile and #226's, a fresh pack and pipeline cache, a new Beginner game, about 12 minutes under control in Twilight Town on day 1 (the market, the back alleys, running, jumping and Talk): Roxas has no idle animation, so his run cycle, running in place against a railing and timed in a screen recording, took 0.65001 s (plus or minus 0.00004) over 36 loops in 23.4 s, 39 frames at 60, so 10 game seconds take 10.00 s. The host counted 60.0 fps (1,800 frames in 40 of 44 windows of 30 s; frame time median 16.62 ms, p95 19.88 ms, slowest 1,001 ms at the scene skip's load). SurfaceFlinger showed 60.0 fps, no frame over 34 ms, the slowest 33.9 ms. Memory peak 675,204 kB. No crash.

The launcher's frame rate cap does not reach this game. At the start the host logs `present cap 60 fps not applied: this main has neither a frame step nor an engine frame limit the host writes that fixes the rate`, and after the first run the in-game panel shows Game owned with every cap greyed out ("This game picks its own frame rate"). A cap of 30 sent while the game ran was refused the same way, and the frame rate and the animation loop (0.65016 s) did not change. Before a game's first run the list still offers 60, 30, 20 and 15 (`FrameRateCaps.targetCaps`, no answer from the host yet; not seen on the device), and picking one has the same result: the game keeps its own pacing at every setting, so the profile offers no cap of its own.

The game folder held program 0's `base/romfs` without `Switch/Mare/MOVIE` (the menu's movies, 13 GB), as for Kingdom Hearts Final Mix, which stops without program 0's RomFS; nothing asked for the movies. The library lists the folder under program 0's title ID, so the game was added with the launcher's `add_game` intent, after which its card read Kingdom Hearts II Final Mix and Ready.

No `vk_pipelines.keys` was written on either driver, as expected: the guest's pipelines go to the driver directly (`vka_guest.c`), not through the NVN replay's pipeline cache (`vka_pso.c`).

An earlier run, on commit `b2427d87` of the combined pull request (#226) before 0.1.7, on Qualcomm's driver, went further: the armor and accessory shops, the missing cat, the Struggle weapon choice, the Sandlot fight with Seifer, and the woods.

Packing, on the PC at `b2427d87` and again from the test app's tree for the runs above: `python scripts/pack_android.py <dump> --program 3` wrote a full folder pack of 66.0 MiB without `--no-shaders`, placeholders or external shader files, and the rewritten bank matched the `guest_spirv` hash. `spirv-val --target-env vulkan1.0` accepted all 48 embedded modules (26 vertex, 22 fragment; 46 distinct).

## Tested on

| | |
|---|---|
| Device | AYN Thor, Snapdragon QCS8550 / Adreno 740, 12 GB, Android 13 |
| Drivers | Turnip 27.0.0-R2 (Mesa 27.0.0-devel `2648b2059f`, Vulkan 1.4.367); Qualcomm system driver (Vulkan 1.3.128, build `69e13475cb`, 12/27/23) |
| App | test app `peanuts-native-0.1.9-dev`, commit `af3519c2`: `dev` `1ad7039e` with #996 (as of 2026-11-30, with its `vka_init` fix) and this profile |
| Pack | desktop folder pack from the same tree (`pack_android.py --program 3`, 66.0 MiB, bank verified) |
| Game | 1.0.0 (v0), program 3, with program 0's RomFS |
| Played | New game to Twilight Town day 1 on foot, on each driver |
| Game speed run | 2026-12-01: test app from `dev` `e8240252` with this profile and #226's (`1d442c4f`), a fresh pack (66.0 MiB, bank verified), Turnip 27.0.0-R2 |

## Builds

| Module | Build ID |
|---|---|
| `main` | `e1bced80ffd14436980f7490b1d3c3e7` |
| `subsdk1` | `99e21f98a397434b534c1459fc38a2b8` |
| `sdk` | `bc204aae7319bab274894f1cc3f5da92` |

The IDs were read from the member's own v0 ExeFS. The SPIR-V bank in `main`'s decompressed memory image (`guest_spirv`):

| Offset | Size (with padding) | SHA-256 |
|---|---|---|
| `0x41b79c` | `0x31e14` | `cf241a21f5a3f005976ac4ad6f08e65bac776adca22d0905802109b4bd7c5677` |

The pack needs a dump folder with program 0 (`base/exefs`, `base/romfs`) and program 3 (`base/program/3/{exefs,romfs}`). The member's RomFS holds 26 files (11,020,290,317 bytes), `kh2_first.pkg` among them. A `.nup` of program 0 alone holds neither the member's code nor its RomFS. On the phone, the runs above used one folder per member holding program 0's ExeFS and RomFS (without its movies), the member's ExeFS and RomFS and the pack; the library lists it under program 0's title ID, so it is added with `add_game` (see Status). There is no `shader_files.tsv`: the shaders are in `main`, not in RomFS files, so there is no file for a targeted split.

`mem_used` is the rounded image charge of `main`, `subsdk1` and `sdk` (66 MiB). The other memory rows were not measured on a device.

## Open

- The campaign past day 1 on `dev`: the shops' errand, the Struggle weapon choice and the Sandlot fight were reached only on the earlier tree.
- Game speed on Qualcomm's driver (measured on Turnip only), and a stored cap at the start (only a cap changed while the game ran was tried).
- The library: a member folder is listed under program 0's title ID until it is added by hand (`LibraryScanner` reads program 0's title ID).
- Prepare in the app: `dev` now Prepares a guest Vulkan game on the phone (it skips the split and the shaders, #1388); not yet tried with this game. Only the desktop folder pack above was used.
- A manual save and its reload.
- No `smoke.tsv` yet: a `reach` needs the log's `[nvn] frame <n>` lines, and the guest Vulkan path logs none (checked in the 2026-11-30 and 2026-12-01 logs).

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK); device runs by the author, owner decision 2026-12-10. <!-- PEANUTS: on the 0.2.0 release list -->
