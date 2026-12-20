# Ori and the Blind Forest: Definitive Edition (`010061D00DB74000`)

Moon Studios' *Ori and the Blind Forest: Definitive Edition* (Unity 2018.4.1f1 IL2CPP, FMOD; SDK `8.2.0`, NVN). `subsdk0` is the movie module.

## Status

Provisional (2026-12-03). Packed on the PC from update 1.0.2: all three modules rewritten with no rewriter stop, all 11,053 shaders translated and valid for `spirv-val`. The profile has no patches of its own: the rewriter's Unity 2018 stream buffer rule makes the 129 load-acquires a lost wake-up needs ([What it needs](#what-it-needs)).

Played at the game's own 60 fps (the log's `main` build `9c4f2a47916b6a5478548adc62a3a87c`):

- **Long sessions** (2026-12-07, a test app and a pack made from `dev` at `4c4940fd` with this profile, the 129 load-acquires then as its cut rows, each driver from an empty pipeline cache, no force-stop): Qualcomm's driver about 36 minutes (127,800 frames) and Turnip 27.0.0-R2 about 34 minutes (120,900 frames) of continuous play from a save. Frame time p50 16.57-16.78 ms on both; no stop, no crash, no Vulkan error or lost device, no audio underrun, no `[RED]` line besides the 13 "not yet on Android" counters. Slow frames came in the first 70 s (the cache being filled) and a few at area changes, where the log shows the game's main thread busy, no new pipelines, and a save written after.
- **Earlier runs** at `663e598b`:
  - With the cuts, Turnip T30 about 17.5 minutes (63,000 frames) and Qualcomm's driver about 17.3 minutes (62,400 frames), each after a force-stop and a load of the save: Sunken Glades, the Moon Grotto, the Spirit Wells, saves, the Ability Tree and a story scene. Frame time p50 16.58-16.77 ms (Turnip) and 16.48-17.37 ms (Qualcomm), p99 18-19 ms in play, no crash, no stop, no `[RED]` line besides the 13 "not yet on Android" counters.
  - Before the cuts, Qualcomm about 13 minutes (the title, a new game, the prologue, Sunken Glades to the first save) and Turnip about 7.5 and 8 minutes: the third run stopped after about 6 minutes of play (picture frozen, sound on), the stop the cuts are for.
- Saves: a save made on one driver loaded on the other after a force-stop, on every run.

## Tested on

- OnePlus CPH2691: Snapdragon 8 Gen 3 (Adreno 750), 12 GB, Android 15.
- Qualcomm's own driver (system): Vulkan 1.3.128, compiler E031.45.02.24, driver build de2cf4e254 of 03/28/25.
- Turnip 27.0.0-R2: Mesa 27.0.0-devel (git-2648b2059f), driver ID 18, conformance 1.4.6.1 (the long session and the smoke route).
- Turnip T30: PurpleVK 26.3.0-devel (git-62ac221a33), driver ID 18, Vulkan 1.4.359 (the earlier runs).
- The app's default settings: frame rate cap 60.

## What it needs

| Setting | Where | Why |
|---|---|---|
| ThreadedStreamBuffer load-acquires (129, `ldr` → `ldar`) | the rewriter's Unity 2018 rule (`dm/tools/patch_nso.py`, `unity_tsb_sites`), no profile row: on `main` 1.0.2 it changes exactly the 129 loads the profile listed as cut rows before the rule | without them the game stopped once in about 34 minutes of play: [Unity's stream buffer handshake loses a wake-up](../../../peanuts-docs/reference/threads.md#unitys-stream-buffer-handshake-loses-a-wake-up-on-apple-cores) |
| the profile's other keys | [`game.tsv`](game.tsv) | the provisional profile's guesses, unchanged |

The stop (Turnip T30, about 6 minutes into play): the main thread waiting after posting to UnityGfxDeviceWorker and the worker asleep beside the reader's check at `main+0x1fdcf74`; the mechanism is in [threads.md](../../../peanuts-docs/reference/threads.md#unitys-stream-buffer-handshake-loses-a-wake-up-on-apple-cores).

## Frame rate

The game runs at its own 60 fps (Game owned: the profile has no frame rate rows). A frame limit of 30 keeps the game on its loading screen at start, with `DM_PRESENT_INTERVAL=display` (9,182 frames, 5 minutes, still 4-5 draws a frame, where at 60 fps the first scene came at frame 1,400) and with `DM_FPS_LIMIT=30` alone (4,800 frames, 150 s, Qualcomm's driver): the start seems to wait for a count of frames or for time measured in frames. So no cap below 60 is offered, and the walk test at 30 could not run. The panel ran at 60.01 Hz, so caps above 60 were not tried.

## Builds

| Version | Display | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| `v131072` | `1.0.2` | `9c4f2a47916b6a5478548adc62a3a87c` | `8df876f80ce4ceee62360b31405c452f` | `3ae34e689d7a35f13cbf42bfd672af8b` |

The base game (`v0`) is not listed: the update is the package build. The jump tables of `main` build `228b944fcb08ae56180369be66727558` in [the rewriter reference](../../../peanuts-docs/reference/rewriter.md#loaded-method-pointer-tail-call-before-an-error-block) are from another build of this game; 1.0.2's `main` rewrote with the same rule and no stop.

## Shaders

11,053 stage shaders: Unity `Shader` and `ComputeShader` objects in `Data/data.unity3d` (one 1.62 GB UnityFS file), read by `unityfs.py`, plus 4 of the player's GLSLC outputs in `main`. By stage: 5,520 vertex, 5,489 pixel, 43 compute (among them the game's `SeinPostProcessingComputeRename` and `SeinWaterUpdateCompute`), 1 geometry. The vertex stages are paired by `unity_pass_pairs` (`pso_pairs.tsv`). The Vulkan library is 38.1 MB (120.4 MB of SPIR-V before compression). The pack's translation took about 5 minutes on the PC. `shader_files.tsv` lists the 2 RomFS files of 181 that hold shaders (`Data/data.unity3d` and `Data/Resources/unity default resources`); on the PC a full split took 57 s and the targeted split 54 s (one 1.62 GB file holds almost every shader, so little is skipped), and the targeted split's four tables matched the full split's byte for byte.

## Open

- Frame rates other than 60: a cap of 30 holds the start on the loading screen, with or without `DM_PRESENT_INTERVAL=display` (why is not known; a cap added later must pass the start); 90 and 120 not tried.
- Not tested: movie playback past the opening (`subsdk0`).
- Companion: none.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
