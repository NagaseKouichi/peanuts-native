<!-- PEANUTS: new profile, provisional -->
# Prince of Persia: The Lost Crown (`0100210019428000`)

Update 1.4.2 (`v851968`) over the base game (`v0`), SDK 16.2.4. **Unity 2021.3.29f1** (IL2CPP) with Wwise and FMOD, rendering with **NVN**, 64-bit. Modules `main`, `subsdk0` (`NintendoSDK_movie`) and `sdk`. The three DLC (`0100210019429001` to `…9003`) each hold one marker file (`warrior.nmeta`, `immortal.nmeta`, `amulet.nmeta`) and no shaders.

## Status

**Provisional.** The profile started as `scripts/build_ipa_from_nsp.py`'s provisional one; the shader tables are this tree's `shader_split.py`. A development build of the app with this profile and a pack made on a PC ran the game on the phone at the branch's head (Tested on), stopped from the app, with no crash, no `[RED]` line, no shader `not in the shader library` and no `[gate]` line in its log.

- **The run (2026-12-11, the app at `d96b7cbd`, an empty pipeline cache, from a save in the early game):** 1,282 s. The preparing step made the shader parts of all 7,768 of the profile's programs in 33.0 s before the game started (0 without parts); the save loaded at 66 s, then 20.3 minutes of play with the game in front throughout, no cutscene among them. 0 of 435 graphics and 68 compute pipelines failed, and no draw was skipped waiting for a pipeline. In play: 244 readings of 5 s, median 59.1 fps (lowest 51.4, 4 below 55); frame time p50 16.91 ms and p95 19.51 ms (medians of 239 windows of 300 frames; the worst window's p95 24.08 ms); the slowest frame 328.5 ms. The 24 frames over 100 ms are the game unloading assets: the main thread with Unity's `AssetGarbageCollector` thread (or its render thread) busy, 0 new pipelines in each. Footprint up to 3,044 MiB, the alias region mapped up to 2.26 GB of the 3.21 GB `app_pool`, no low-memory kill. Audio: 3 underruns in the first 2,000 callbacks, during the boot; 0 in the 122,000 after.

`smoke.tsv` boots an empty save with no input and wants frame 1,800 by 60 s. Its reach came from two runs of an earlier build (frame 591 at 16.5 s, frame 3,830 at 69.8 s), which had no preparing step. On this head with the pipeline cache warm, a start from the app's save with no input (stopped from the app after 80 s) took its shader parts from the cache and presented frame 1 at 2.1 s, frame 1,800 at about 36 s and about frame 3,300 at 60 s. What the game shows at 60 s without input (its logos or its title) was not looked at; a route into the game needs recorded input (`DM_REC`).

## Tested on

- AYN Thor: Snapdragon 8 Gen 2 (Adreno 740), 16 GB, Android 13.
- Turnip: Mr_Purple's T30 build (`26.3.0-T30-1.4.359`), PurpleVK 26.3.0-devel (`git-62ac221a33`), Vulkan 1.4.359, driver ID 18, version `0x6802063`, through `DM_VK_DRIVER`.
- The app's default settings: frame rate cap 60, upscaler SGSR1, background pipelines on.
- The app at commit `d96b7cbd7a8c`, the test app built with the simulated pack engine (`-PnxPackEngine=fake`); the pack made on a PC (`pack_android.py`).
- That APK has no `assets/pack/tools.zip`, from whose `shader_pairs.tsv` and `pso_pairs.tsv` the launcher makes a game's program list (`ProfilePairs`), so it starts a game with `DM_PROFILE_PAIRS` empty: no shader parts are prepared, and each program met for the first time is compiled in the background with its draws skipped until then (a few frames with draws missing, at cutscene starts most). The run gave the list by hand: the bytes `ProfilePairs` makes from the two tables, through `DM_PROFILE_PAIRS` in `env-0100210019428000.txt`. An APK with the packer's tools gives it itself.

## Frame rate

Game owned. The host logs `present cap 60 fps not applied`: this `main` has neither a frame step nor an engine frame limit the host writes, so the game keeps its own present interval. It presents at 60 fps in play (Status) and sets present interval 2 for its video and in-engine cutscenes and 1 after them, as on the Switch. Before the save loads (the logos, the title, loading the save) the 5 s readings are 44 to 59 fps while the frame time p50 stays near 16.9 ms: the lower readings are the game's loading frames with the GPU idle, the longest 1.1 s as the game loads its 16 MB `nro0`. Game speed was not checked against a clock in the game, so no cap is offered.

## Builds

| Module | Build ID |
|---|---|
| `main` | `28adafae7fadc319c75e49e8d962e278` |
| `subsdk0` | `091bc184412bfb0ec5e395eafa4f7dd1` |
| `sdk` | `12f161039300861f1054371f0e36b8c9` |

The display version is 1.4.2, `v851968`; the profile's `build`, `package` and `shader_versions` rows all say `v851968`. Only 1.4.2 is supported: the other updates have another `main` and are not in `build`.

## Shaders

- `shader_split.py` over update 1.4.2 writes 15,603 rows into `shader_map.tsv` (7,765 vertex, 7,769 pixel, 68 compute, 1 geometry): 15,592 from the UnityFS bundles and the player's serialized files under `Data/` (`shader_groups /Data/=data /.nrr/=nrr /Plugins/=plugins`), 11 Unity GLSLC outputs in `main`; 7,768 variation pairs.
- `shader_files.tsv` from a full split with `DM_SPLIT_FILES`: 6 bundles under `Data/StreamingAssets/aa/Switch` and 5 serialized files under `Data`. A targeted split (`DM_SPLIT_TARGETED=1`) reads 11 of the 17,326 RomFS files and writes `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv` byte for byte as the full split does: on a PC 44 s full, 4 s targeted.
- The pack made on a PC holds 17,433 modules (115.5 MB), all passing `spirv-val --target-env vulkan1.3`.

## Found on this game

- **Memory.** `mem_reserve 0x498000000`, `mem_alias 0x400000000` (16 GB alias region), `mem_stack 0x80000000` (2 GB stack region) and `app_pool 0xCD500000` (3.21 GB): the run mapped up to 2.26 GB of the pool with no refusal and no low-memory kill (Status). A smaller layout was not tried. `sys_resource 0x1000000` is the NPDM's 16 MB of system resource.
- **Node area.** The `sdk` build `12f16103…`, shared with Brain Memory Training Academy, Pepper Grinder and Unicorn Overlord, takes the SDK-wide node-area cut of `dm/tools/sdk_patches.py` ([The SDK's address-region node area](../../../peanuts-docs/reference/memory.md#the-sdks-address-region-node-area)); its region-alignment cuts are blocked ([game-patches.md](../../../peanuts-docs/agents/game-patches.md)).
- **Movies.** The opening cinematic plays through the host's movie decoder (`NintendoSDK_movie`, 720p frames). As it starts, the movie module looks for the Switch's hardware decoder, which the host does not have: one `[RED] nvdrv: cannot open /dev/nvhost-ctrl`, and the cinematic plays.

## Open

- The Qualcomm system driver was not tried.
- Game speed was not checked against a clock in the game.
- Only the early game was played (20 minutes from a save): later, larger areas may need more of the memory pool.
- No cutscene was reached on this head. The draws a cutscene start skipped while its new programs compiled are gone with the program list (0 skipped in the run), but a cutscene with the list prepared was not watched on this build.
- The picture was not compared with a Switch.
