# Red Dead Redemption (`01007820196A6000`)

Update v458752, SDK 15.3.2 (`nnSdk-15_3_2`, `NintendoSDK_NVN-15_3_2`), NVN. Rockstar's RAGE with the Switch port's own layer. Modules `main` and `sdk`. The update package holds the whole game: its ExeFS and the complete RomFS (138 files, 11.24 GB), so the base game's files are not read.

## Status

Boots, plays the opening and reaches player control on Turnip and on Qualcomm's own driver (with push descriptors off there, below). Device results: see [Tested on](#tested-on).

## Tested on

- AYN Thor (Adreno 740), game 1.0.7 (base v0 + update v458752, imported from NSZ and prepared in the app), Docked, 1x, SGSR 1, frame cap 60, 2026-12-03.
  - Turnip 27.0.0-R2 (Vulkan 1.4.367): language screen, EULA, title, new game, the opening cutscenes, then about 11 minutes of play in Armadillo (walking, running,
    vaulting, the first mission). 30.0 fps (the game's cap) walking and running, longest frame 42.4 ms (SurfaceFlinger); peak resident memory 1.65 GB, total PSS
    2.07 GB. Sound: no underruns in play (a few during the boot logos), the sound's lead stayed within -25 to -103 ms of the frames.
  - Qualcomm's driver (512.676, build 69e13475cb), with `push_desc_qcom_old off`: the whole opening, then about 11 minutes of play in Armadillo (walking,
    running, the saloon objective, mounting and riding the horse). 30.0 fps walking and running, longest frame 42.4 ms (SurfaceFlinger); peak resident memory
    1.64 GB, total PSS 2.04 GB. Sound: no underruns in play, the sound's lead within -93 to +20 ms of the frames (mean -25 ms).
    With push descriptors on, the opening crashed at the station clock in 6 of 6 starts.

## Push descriptors on Qualcomm's driver before 512.800

`push_desc_qcom_old off` (game.tsv): with push descriptors the driver's `vkResetCommandBuffer` faults (`SIGSEGV` at `0x02000000000000f0`, scudo `deallocate`) at the
same shot of the opening (Armadillo station, the platform clock), about 3 minutes in. The pointer it frees comes from the driver's own per-command-buffer state
and is not a heap pointer, so that state was overwritten inside the driver. It does not depend on the host's recording: it crashed the same way with
`DM_VK_PUSH_DELTA=0` (whole pushes only), `DM_VK_ENC=0` (no encoder thread), `DM_VK_CHUNK=0 DM_VK_CHUNK_PASS=0` (one command buffer per submission), and under the
Khronos validation layer, which reported no lifetime, in-use or threading error. With `DM_VK_PUSH_DESC=0` or the profile key it plays past the shot and on.
Turnip runs the same shot with push descriptors. The key changes nothing on Turnip or on Qualcomm 512.800 and later (peanuts-docs/reference/rendering.md).

## Builds

| version | main build ID | sdk build ID |
|---|---|---|
| v458752 | `37531419da7654ec3f5b586693f7f331` | `8618895246b420329b77746b960a66ab` |

## Files and shaders

- RomFS: 134 RAGE `RPF6` archives (`.rpf`), two Bink movies (`.bk2`) and the `.pkdswitch` / `.pkiswitch` pair. An `RPF6` archive's table of contents and name table are encrypted; its members are plain zstd frames.
- Shaders are `rgxd` effect files: each program is a GLSLC output record `{0x19866891, code size, control size, code, control}`. `shaders.rpf` holds 131 effects with 3,413 programs (2,089 vertex, 1,324 pixel), all unique. `main` embeds 20 more effects with 168 programs (44 vertex, 124 pixel), which the existing `main` readers already take.
- `shader_split.py` reads `RPF6` archives by their zstd members whose first bytes are `rgxd` (`rpf6_shaders`), so no key is needed.
- `d11extra/langselect.pkdswitch` is the language screen shown before the boot, the game's first frame. It is a pack of 165 zlib members (fonts, texts) with a 12-byte header; its `.pkiswitch` indexes the same offsets. Two members are whole GLSLC outputs, a vertex and a pixel shader built by another GLSLC version than `shaders.rpf` (control +0x790 = 0x14, not 0x1f). `main` loads them as they are (no patching before `nvnProgramSetShaders`). `shader_split.py` reads them with `pkd_shaders`. Without them the first screen stays black: two `not in the shader library` lines at frame 1.
- 3,583 shaders in all (2,134 vertex, 1,449 pixel); no compute shaders.
- Vertex / pixel pairs: the effects' technique tables are not parsed, so `shader_pairs.tsv` holds only the 45 single-stage covers the split adds for `main`'s and the language screen's vertex shaders.

## Open

- Qualcomm's driver before 512.800 (512.676 tested) crashes in the opening with push descriptors on; the profile turns them off there (`push_desc_qcom_old off`, see [Push descriptors](#push-descriptors-on-qualcomms-driver-before-512800)).
- The game never resets its `SAMPLES_PASSED` counter, so without cumulative counting from the first report (#1738) hitched horses, people and props are culled while in view.
  The device runs in [Tested on](#tested-on) were made without it; with it (`dev` + #1738 + this profile, Thor, Turnip 27.0.0-R2 and Qualcomm 512.676) they are drawn.
- The host's sound lead drifted to about -100 ms late in the Turnip run (the automatic mode only slows the sound, so a negative lead is not taken back).
  Crackle not judged.
- The runs in Tested on predate conditional rendering becoming the default (`render_cond`, #1933): the host drew those draws anyway then, with nothing wrong seen. Not yet played with it on.
- Memory keys are the survey's guess (`mem_reserve 0xb0000000`, `app_pool 0xCD500000`, `sys_resource 0x0`): `main` has 1,207 MB of bss. They held for the 11 minutes played on each driver.
- The display version string is not in the dump (no control data); 1.0.7 in `game.tsv` is the one the app shows.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK); device runs by the author, owner decision 2026-12-10. <!-- PEANUTS: on the 0.2.0 release list -->
