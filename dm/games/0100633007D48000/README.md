# Hollow Knight (`0100633007D48000`)

Update 1.5.12620 (v589824) over the base game, SDK 20.5.21. Unity 6000.0.61f1 IL2CPP with FMOD (one AudioOut) on NVN. Modules `main`, `subsdk0` (the SDK's movie library, for the MP4 cinematics) and `sdk`. Plays on the Mac: the title, a new game, the prologue text and opening cinematic, then King's Pass: walking, jumping, nail attacks, breaking its walls, killing crawlids, geo, damage, death, the shade, respawning, and a save loaded after a restart. No game-specific rewriter cut and no host change of its own. iPhone and iPad validation remains open.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `sys_resource 0x1000000` | [`game.tsv`](game.tsv) | the NPDM's 16 MB of system resource: virtual address memory |
| 5 GB guest layout with the hardware pool: `mem_reserve 0x140000000`, `mem_alias 0x118000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | the block of the other Unity games with virtual address memory; see [Memory](#memory) |
| `depth_mode zero` | `game.tsv` | the game sets near = 0 at startup (log: `depth mode near=0`), so the pipeline bases made before it runs take the `main0_z` vertex entries; with the default `gl`, the prebuild's bases are for the wrong entry and go unused |
| `shader_groups /Data/=data` | `game.tsv` | everything is under `Data/`: the player's serialized files and the `StreamingAssets` bundles |
| No `pad_layout` (the 2D default) | `game.tsv` | B jumps, Y attacks, A confirms in menus |

## Frame rate

- 60 fps, as the game asks. While the opening cinematic plays it asks for present interval 2 (30 fps, frame time p50 33.3 ms).
- With a window, on the title: frame time p50 16.67 ms, p95 16.70 ms, max about 16.9 ms, with one 189 ms frame early in the title's load.
- Windowless, the fixed 60 Hz timer shows p95 up to 20 ms on the title and after a respawn, against 16.77 ms in other stretches of the same run. The window's numbers show that this does not reach the screen, so compare frame times only between runs of the same kind.

## Memory

- As in [Hollow Knight: Silksong](../010013C00E930000/README.md#memory): `main` never sets a heap and the log shows no StandardAllocator; Unity maps its memory itself in the alias region. See [Unity 6 takes its memory with no StandardAllocator and no heap](../../../peanuts-docs/reference/memory.md#unity-6-takes-its-memory-with-no-standardallocator-and-no-heap).
- The node area takes the SDK-wide function-matched cut on `sdk+0x145d0c` / `+0x145d78` (`dm/tools/sdk_patches.py` `MATCH_CUTS`).
- Measured on the Mac in King's Pass over an 8-minute run with a death and respawn: the alias region's high-water mark +1.75 GB of 4.38 GB, 1.25 GB mapped; resident about 1.5 to 1.56 GB and 0.83 to 0.86 GB of GPU memory in play. A run from a loaded save stayed in the same range (+1.51 GB, resident 1.55 GB, 0.9 GB of GPU memory). Later areas are not measured.

## Files and shaders

- The merged RomFS has 1,641 files, 3.46 GB: serialized assets, 228 FMOD banks and 16 MP4 movies.
- 1,812 shaders from the `Shader` objects of `data.unity3d` and the UnityFS bundles, read by `unityfs.py`; `main` also holds 11 GLSLC outputs of Unity's player.
- The prebuild makes 858 pipeline bases from 873 shader pairs on the Mac: none fail, 15 are left to the draws.
- `pso_manifest.tsv` has 110 lines, recorded along the route below and through a save load.

## Mac routes

- Build with `scripts/build_ipa_from_nsp.py <dump folder> --platform mac` and use its printed command.
- From a fresh save, the title is up by about 25 s. A on Start Game, A on the first slot, then the prologue text and the opening cinematic (about two minutes; skipping was not tried) lead to King's Pass.
- In King's Pass, hold right. Walls of vines block the way until struck with Y (five strikes were always enough). Then there are a pit (B to jump out) and crawlids.
- A save written there loads with A, A from the title and returns to King's Pass.

<!-- PEANUTS begin: Android -->
## Tested on Android

The test app with this profile only (`-PnxGames=0100633007D48000`), the pack made on a Mac from the `.nup` of the base and the update; the build IDs are the `build` row's (`main` `d1ceb177…`, `subsdk0` `a870a783…`, `sdk` `c668ae02…`). The rewrite cuts nothing in `main` or `subsdk0`; `sdk` gets the SDK-wide function-matched cuts. All 1,812 shaders translate and pass `spirv-val` (Vulkan 1.3); the library is 4.5 MB. Of what a readiness row could ask for, it needs shader draw parameters (all 870 vertex modules), the geometry shader feature (1 module) and storage image writes without format (1 module) (`dm/tools/library_caps.py` on the v589824 Android library, 1,812 modules: 870 vertex, 874 pixel, 67 compute, 1 geometry); 8 modules use subgroup ballot, shuffle and vote, and none uses more than Vulkan's minimum shared memory.

| Device | Driver | Readiness | Result |
|---|---|---|---|
| Retroid Pocket Flip 2 (Snapdragon 865, Adreno 650, 7.5 GiB, Android 13) | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; package 26.3.0-T30-1.4.359; driver version 0x6802063; Vulkan 1.4.359) | passes | a new save played by hand: the opening cinematic, a few enemies and healing; about 4 minutes, 60 fps median (frame time p50 16.7 ms, p95 window 18.9 ms; slowest 596 ms and 444 ms at loads), 0.08 % of frames dropped, footprint 1.37 GB peak, no crash |
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000; Vulkan 1.3.128) | passes: no placed maps, so guest memory goes through the exported-memory alias | a new save played by hand: about 7 minutes, 60 fps median (frame time p50 16.7 ms, p95 window 20.9 ms; slowest 406 ms at a load), 0.02 % of frames dropped, footprint 1.15 GB peak, no crash and no `[RED]` line |
| AYN Odin 2 | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; package 26.3.0-T30-1.4.359; driver version 0x6802063; Vulkan 1.4.359) | passes | a new save played by hand for about 20 minutes, unplugged, with the built-in controls: fighting enemies, resting at benches, buying and using a map, talking to NPCs, a death, a long pause, and sleep and wake; 62 minutes logged, 60 fps median (frame time p50 16.67 ms, p95 window 18.0 ms; slowest 445 ms at a load), 0.02 % of frames dropped, footprint 1.6 GB typical and 1.72 GB peak, thermal status 0, no crash and no `[RED]` line; the 8.7 s frame of the sleep is left out |

Sound played correctly on the Odin 2 (heard by the tester). Input was the Odin 2's built-in controls with the default mapping; the touchscreen was not used. Sleep and wake kept the picture, the sound and the game.

**Frame rate.** The game asks for 60 fps and held it on both devices and all three runs; the profile offers no cap. The game has no on-screen timer and the host has no game-speed line for it, so game speed is not measured (see Open).

On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

**Frame rate on an AYN Thor** (Turnip 27.0.0-R2, 120 Hz panel, 2026-11-30): the profile offers caps 30 to 120 (`present_interval display`, `fps_limit 60`, `fps_limit_max 120`, `fps_limit_min 30`). Each cap a new game from the prologue to King's Pass: 30 ran 29.9 fps (p50 33.4 ms), 60 ran 59.3 (16.9 ms), 120 ran 118.5 (8.4 ms); through the app, Game owned keeps the game's own interval and held 60 fps (the launcher passes `DM_PRESENT_INTERVAL=game`; an earlier 118.5 fps reading came from a test override, not the app). Game speed: the slot-to-King's-Pass time was the same at 30, 60 and 120 (105 to 107 s) and a timed walk covered the same distance, so the game keeps its speed; at 20 the opening cinematic took 23 % longer, so caps start at 30. <!-- PEANUTS -->

**Memory.** The peak footprint was 1.37 GB on the 7.5 GiB Flip 2 and 1.72 GB on the 11.0 GiB Odin 2, in line with the Mac's King's Pass figures (resident about 1.5 GB).

**Fast Prepare.** [`shader_files.tsv`](shader_files.tsv) names the 12 of 1,641 RomFS files that hold shaders. On a Mac, a full split of 1.5.12620 (with `DM_SPLIT_FILES`) took 6.0 s and a targeted one (`DM_SPLIT_TARGETED=1`) 1.5 s; both found the same 1,812 shaders and wrote the same `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv`, byte for byte, and the targeted split's tables are the profile's.

<!-- PEANUTS end -->

## Found on this game

- [The prepare step inside the shader map's once](../../../peanuts-docs/reference/shaders.md#the-prepare-step-inside-the-shader-maps-once): the crash at the first program with a window, already found and fixed on other games; this port added the kept prefetch items and the test.
- Existing [Unity 6 Shader objects](../../../peanuts-docs/reference/shaders.md#unity-6-shader-objects) and the node area's [function-matched cut](../../../peanuts-docs/reference/memory.md#the-sdks-address-region-node-area) work without another change.

## Open

- iPhone and iPad runtime validation; no IPA has been built.
- Sound is checked only in the log (one AudioOut, no underruns): nobody has listened to it. Input has gone only through `DM_CTL`, not a controller or the keyboard. <!-- PEANUTS --> On Android both were checked by hand on the Odin 2 (see Tested on Android).
- Dirtmouth and everything past King's Pass. Precise platforming through `DM_CTL` was impractical, so no door between rooms has been crossed here, and memory in later areas is not measured.
- <!-- PEANUTS --> **Android, not checked.** Game speed (the game shows no timer and the host has no speed line for it); a run killed by Android and resumed; the touchscreen and remapped controls; Qualcomm's own driver on the Flip 2; phones with less than 7.5 GiB `totalMem`; areas past the first hours of a new save.
- The base game alone (v0) was not played or registered; packing it takes a derived profile.
