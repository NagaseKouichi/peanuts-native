# Captain Tsubasa: Rise of New Champions (`0100EAE010560000`)

<!-- PEANUTS: Peanuts-only profile (Banana Native has none for this title) -->

*Captain Tsubasa: Rise of New Champions* (Tamsoft / Bandai Namco; Tamsoft's in-house engine: `tam_sys`, `.tmd2` models, `.cat` containers, `.tshd` shaders; SDK `9.3.0`, NVN, CRIWARE, Pia / NEX online). It loads only `main` and `sdk`. The sequel [Captain Tsubasa 2: World Fighters](../01009720213B0000/README.md) is Unreal and shares nothing with this profile.

## Status

Provisional (2026-11-30). Packed on the PC from update `v1048576` with its 27 add-ons: both modules rewritten, all 523 shaders translated and valid for `spirv-val`. On the AYN Thor (Turnip) it boots, runs at 59 fps with CRIWARE audio and reports all 27 add-ons. Since the host fix for programs with no vertex shader (below) it draws: the title screen (it shows version 1.46), the EULA, the story opening cutscene and the tutorial match are played with input: 59 fps in the menus; the tutorial match runs the game's own 30 fps mode (it asks for present interval 2), measured at 29.6 fps (GPU about 17.5 ms), footprint about 1.8 GB, audio with 2 underruns at the start only, no crash. A relaunch reads the pipeline cache and makes no pipeline on the frame path. The profile offers frame rate caps up to 60 fps (see [Frame rate](#frame-rate)). On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

## Frame rate

The game steps by the measured time between presents, in 60ths of a second, at least its own mode's step (1, 2 or 3 for its 60, 30 and 20 fps modes) and at most 5. So a cap from 20 to 60 should keep game speed, and above 60 it runs fast. The profile offers caps up to 60 fps (`fps_limit 60`, 60 by default) and never paces presents on the display's tick: in its 30 fps mode the game asks for interval 2, and presenting every tick there would double its speed (the code plan below takes that mode away instead). <!-- PEANUTS -->

The matches pick the 30 fps mode themselves (the mode setter `main+0xd00430`, called with 1 through `main+0x356330` when a match starts; one scene asks for the 20 fps mode at `main+0x15e27c`). The mode is read in two places only: the present, which asks for interval mode + 1 (`main+0xd00334`; the game's only source of the interval 2 the host logs at `main+0xf9abe4`), and the step's floor (`main+0xd003c0`). Every other caller of the mode getter `main+0xd00420` saves it to restore it through the same setter, and no code reads the field inline (all 190 callers of the system getter `main+0xd00470` checked). So at any cap other than Game owned the profile's reviewed code plan (`fps_plan`, one word, expected-word checked at load) makes the setter store 0, the 60 fps mode, which is also the mode the game starts in (`main+0xcfffe0`): matches present at interval 1, the floor is 1 and the game steps by the measured time, as its menus and cutscenes do and as the PC version's matches do at 60. The host's frame limit holds the chosen cap (20 to 60); at 30 the measured step is 2, the same as the game's own 30 fps mode. Game owned starts the game's own code and modes. Original finding (no community patch exists); the Thor check of match speed at 60 and 30 is pending. <!-- PEANUTS -->

Measured on the AYN Thor (Snapdragon 8 Gen 2), Android 13, Turnip 27.0.0-R2, 2026-11-30, through the story opening to a short dribble in the tutorial match. At 60: 48-51 fps in the cutscenes and 29.6 in the match, which runs the game's own 30 fps mode at every cap. A 90 cap and Game owned gave the same as 60, and the dribble ended at the same spot. At 20 and 30 the rendered rate held (19.8 and 29.9 fps), but a stick choice in a cutscene did not take the scripted input, so the runs never reached play: game speed at 20 and 30 is not measured. 40 and 45 were not run.

## Builds

| Version | Display | `main` | `sdk` |
|---|---|---|---|
| `v1048576` | `?` | `f3c08d1ae79b7bd60357a2e8038f280d` | `230994acc1eb0f13878dd155361beff3` |

The display version was not read: the `.nup` keeps no control data and the NSPs were deleted after the import. The base game (`v0`) is not listed: the update is the package build.

## Shaders

The RomFS is 18,270 loose files (13.93 GB, 5.26 GB of them CRI USM movies). The shaders are plain NVN `BNSH` inside `tam_sys/Shader/*.cat` and `tam_sys/Shader/fxed.tshd`, uncompressed, plus two in `movie/shader.mas`. The split reads them directly: 523 unique stage shaders, 256 vertex and 267 pixel, no compute and no variation pairs. The Vulkan library is 1.8 MB (5.7 MB of SPIR-V before compression).

## Rewrite census

From the `v1048576` pack:

- `main`: 3,674 slot references, 14 spin gates; no allocator cut (not an Unreal game).
- `sdk`: the AddressRegionManager node-area cut (1 GB to 62 MB) and the 2 MB region alignment matched.

## Memory

The NPDM declares no system resource, so the game runs without virtual address memory and sets its own heap of the pool less the used memory (`mem_reserve 0x100000000`, `mem_alias 0x10000000`, `app_pool 0xCD500000`). The rewritten modules take 72 MB, so with the default 64 MB of used memory `SetHeapSize(pool − 64 MB)` failed, the game ran on a 0.03 GB heap, its 40 MB GPU memory pool had no storage and it crashed at `main+0xf94fa4` (Thor, first boot). `mem_used 0x5000000` (80 MB) fixes it, as for Cuphead ([Heap sized from the application pool less used memory](../../../peanuts-docs/reference/memory.md#heap-sized-from-the-application-pool-less-used-memory)).

## Add-on content

27 add-ons, `0100EAE010561001` to `0100EAE010561021` (uniforms, missions and players). Each one holds only a 16 to 45 byte `romfs/data.dat`, so they are entitlements; the content is in the base game and update. The pack lists all 27 as add-on content.

## Open

- Fixed (2026-11-30): black screen on Android, every draw skipped with `[RED] vk: draw with no vertex shader bound`. Each BNSH holds a vertex-only or a pixel-only program made without separation, which nn::gfx binds with all graphics stage bits (0x1f); the replay gave the vertex stage to the pixel program. A program with no vertex shader now leaves the vertex stage bound, as on Maxwell ([A program with no vertex shader leaves the vertex stage bound](../../../peanuts-docs/reference/rendering.md#a-program-with-no-vertex-shader-leaves-the-vertex-stage-bound)). The build row's display version stays `?` (1.46 on the title screen; the row is in the rewrite key).
- SDK 9.3.0: NVN object sizes per peanuts-docs/reference/nvn-objects.md.
- Online (Pia / NEX) is untested and out of scope.
- Not tested: saves across a relaunch, play past the tutorial match, Qualcomm's system driver, a 10-minute session.
- Game speed at the 20 and 30 fps caps (see [Frame rate](#frame-rate)).
- Companion: none.
