# DOOM Eternal (0100B1A00D8CE000)

id Tech 7, SDK 12.3.1, NVN, Havok, Wwise. Shaders are NVN GLSLC outputs stored in Oodle Kraken-compressed `renderProgResource` entries inside `IDCL` v12 `.resources` archives (`base/gameresources.resources`, `base/gameresources_patch1.resources`, `base/gameresources_patch2.resources`; read by `dm/gfx/tools/shader_split.py`).

## Status

Plays on Turnip 27.0.0-R2 only (Odin 2 and Thor, Level 1, 21 minutes each): 60 fps in corridors and menus, 11.5 to 28 fps at the heaviest cathedral angles. The Qualcomm system driver does not play, and a run on `dev` with only #1371 to #1373 showed blank UI text and a CPU stall in open areas (Open).

## Tested on

- **AYN Odin 2** (Snapdragon 8 Gen 2, Adreno 740, 14.9 GiB RAM, Android 13, Turnip 27.0.0-R2 / Vulkan 1.4.367):
  - 3D Main Menu and lighter corridors: 59.8-60.2 fps locked (16.7 ms, 0 dropped frames).
  - Level 1 ("Hell on Earth") active gameplay: p50 59.4 fps across 217 gameplay pace windows (11.5-27.5 fps in heavy 2,000-6,518-draw cathedral angles, up to 60.2 fps in corridors); 21.0 continuous minutes (66,104+ frames), no crash or deadlock; steady Vulkan memory p50 880 MiB (max 923 MiB), completely flat `VmHWM` (3,447,276 kB from minute 2.5 through minute 21.0).
  - All 5 DLCs (`0100B1A00D8CF001`..`005`) mounted and detected.
  - On `dev` `9b0dfea13` with this PR and #1371, #1372 only (2026-12-12): the smoke route (`smoke.tsv`) reaches the street at frame 6,010, 121 s after start; the street spawn view runs 7 to 9 fps (GPU 93 ms, 8,100 draws), interiors 28 to 60 fps; 10.5 minutes played (walking, two deaths and respawns), no crash, no `[RED]` kinds beyond the two the earlier builds print. Menu and HUD text draw blank (see Open). Under the default `audio_clock frames` the clock line reads fps / 60 in the heavy views and sound drifts up to about 370 ms ahead there.
- **AYN Thor** (Snapdragon 8 Gen 2, Adreno 740, 12 GiB RAM, Android 13, Turnip 27.0.0-R2 / Vulkan 1.4.367):
  - 3D Main Menu and lighter corridors: 58.9-59.0 fps locked (16.96 ms, 0 dropped frames).
  - Level 1 ("Hell on Earth") active gameplay: 18.5-28.0 fps in heavy 4,500-draw cathedral angles (GPU busy 34.7-51.6 ms, replay CPU 21.5-40.2 ms), up to 59.0 fps in corridors; 21.0 continuous minutes (70,400+ frames), zero crashes, zero graphical glitches, steady Vulkan memory 877-908 MiB (placed pools 430 MiB, images 352 MiB, scratch 96-112 MiB), process footprint ~2,485 MiB.
  - All 5 DLCs (`0100B1A00D8CF001`..`005`) mounted and detected.


## Dynamic resolution and game clock <!-- PEANUTS -->

- **Dynamic resolution (`DM_NVN_REPORT_VALUE_TS`, recommended on every phone).** The renderer times its GPU work with two `nvnCommandBufferReportValue` reports 16 bytes apart, at the start and end of a command list (main 1.15: issued at `0x3289658` and `0x328cd04`, summed at `0x3288c4c`), and subtracts the 64-bit words at +8. A value report wrote only its 32-bit value, so the scaler (`0x3274308`; `+set rs_showResolutionChanges 2` prints `GPU msec` and `resolutionScale`) read `GPU msec: 0.0` and kept the full 1280x720. With the option the value report also records the GPU time at +8: the game reads 12.8 ms on the title screen and 31 to 33 ms in heavy gameplay, and lowers the resolution to its floor (0.49, 896x504) when the GPU falls behind. AYN Odin 2, Turnip 27.0.0-R2, the same Level 1 combat area: about 22 fps without, 26 to 33 fps with.
- **Game clock (`audio_clock own`).** The game steps by measured time: its adaptive tick (`com_adaptiveTick`, immediate mode, `0xd3a4a4`) sets the game rate from the last frame's duration read with `nn::os::GetSystemTickOrdered`, clamped between the frame cap (`com_adaptiveTickMaxHz`, written by the `target_i32` row) and 15 Hz. Counted by frames, the audio follower took the game for slowed below the cap (16 fps at a 30 cap read as half speed) and the sound ran up to 382 ms ahead. With `audio_clock own` it reads 0.98 to 1.01 of real time and the sound stays within 37 ms (10.5 minutes, Odin 2).

## Adreno 740 (Snapdragon 8 Gen 2): 30 fps by default <!-- PEANUTS -->

On the Snapdragon 8 Gen 2 the frame rate cap defaults to 30 (`recommend ... fps_cap=30`); 60 stays selectable. Occlusion queries are off and shader preambles are off on Turnip there. AYN Odin 2, Turnip 27.0.0-R2, GPU at 680 MHz, each pair at the same spot:

| Change | Off | On |
|---|---|---|
| `DM_VK_NO_OCCLUSION` (spawn hall, Level 1; "off" here had `DM_VK_OQ_SYSMEM=1`, not the default) | 16.0 fps, GPU 60.4 ms | 17.7 fps |
| `DM_VK_IR3_NOPREAMBLE` (same spot, occlusion off) | 17.7 fps | 21.8 fps, GPU 44.3 ms |
| `DM_NVN_REPORT_VALUE_TS` (off: a view past the 171 m marker; on: combat views, not the same spot) | 22.1 fps, scale 1.0 | 26 to 33 fps, scale 0.49 |

Not measured yet: occlusion counted with the default `DM_VK_OQ_SYSMEM=0` at that spot, so how much of the first row's gain is the queries and how much is `DM_VK_OQ_SYSMEM=1` is open. The recommended pair (occlusion off, no preambles) is the configuration every run below used.

Why not more than 30 on this chip: the heavy views are bound by the number of draws, not by pixels.

- Forcing the resolution at one view (`rs_forceResolution`): 22.1 fps at 1280x720, 25.3 at 913x513, 27.7 at 704x396. A third of the pixels gains a quarter of the frame rate.
- At the scaler's floor (896x504), the Level 1 street with all three changes still takes 61.7 ms of GPU a frame (15.7 fps) for 10,702 draws: the depth pre-pass 25.7 ms, the G-buffer 14.4 ms.
- Cutting the game's own detail with console variables (`r_skipShadows 1`, a larger Umbra culling threshold, shorter light and decal fade distances, no particles, scattering or contact shadows) brings the same view to 39.8 ms and 23.1 fps (5,973 draws).

So the heaviest views stay under 30 whatever the resolution or detail, and the lighter ones (corridors, menus) hold 30 with room to spare. A 60 cap there gives uneven pacing (16 to 60 fps from view to view) for no gain in the views that matter. The system driver is not covered (Open).

## Builds

- `v983040` (1.15): `main=3aaa4d3e5a1a0f88aebdb473568ed36d`, `sdk=2217a4a3c1f3c883278de72f8b008224`.

## Open

- **Qualcomm system driver (`driverID 8`, Thor): not playable.** It boots to the 3D main menu (~47.5 fps) and enters Level 1 at ~9.5 fps. 5 `GMEM_MAP` compute pipelines fail to compile (`VkResult -13`), and volumetric fog shader `8feae373769d84fc` bindings 7/8 log `no view of shape 0x82 (storage)` on `80x45x48` `format 0x3f` (`B10G11R11`) 3D textures.
- **Heavy depth-prepass draw count on Turnip:** opening Level 1 angles submit ~3,000 depth-prepass draws (`507d6f7ae05c20f2`) with ~2,400 occlusion queries per frame (~29 ms GPU in sysmem mode), limiting those heavy angles to ~19-28 fps while lighter corridors and menus lock at 59-60 fps.
- **UI text and an open-area CPU stall:** on `dev` `95eabf40` with only #1371 to #1373, menu and HUD text drew blank and an open area ran at 4.3 fps, CPU-bound (reported on this PR, 2026-12-02). The runs above were made on a local build with changes that are not in this PR, on an older runtime.
