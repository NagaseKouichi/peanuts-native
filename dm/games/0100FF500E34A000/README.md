# Xenoblade Chronicles: Definitive Edition (`0100FF500E34A000`)

Base title ID `0100FF500E34A000`, update 1.1.2 (`v196608`), SDK 9.3.1,
Monolith's engine, NVN. Modules: `main`, `subsdk0` (NintendoSDK_movie), `sdk`.

## Current status

Mac gameplay tested (2026-10-28, Apple M6): title, opening movies and real-time
events, the Sword Valley battle through its boss, targeting, movement, Monado
arts and Shulk / Reyn's first Colony 9 combat, with real audio. Frames during
the opening battle take about 33 ms. The unsigned 1.1.2 IPA builds successfully
(13.2 GiB), with all 15,129 shader libraries and a complete CRC check. Further
story progression, saving / reloading and iPhone validation remain open.

<!-- PEANUTS begin: Android -->
## Android (AYN Thor, Turnip v27.0.0-R1, 2026-11-25)

On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row; the Colony 9 roads stay open below.

New Game → Sword Valley prologue (Mechon M72, the M82 boss) → Colony 9: Shulk and Reyn's
first fights, the road into Colony 9 and the Commercial District, day to evening, save and load.

- **Colony 9 roads: fixed by `DM_VK_UBWC_RAWVIEW` (restart), on for every game since; it was this profile's `Road fix` option.**
  Four shaders (`48b8ea8fad25398d`, `fe993ca274dfde1c`, `5119ea2c4c0a2211`, `efa9a20a7f820920`)
  read the 1280x720 A2B10G10R10 targets (NVN format `0x3d`) as uint shader images: their raw
  32-bit words. The replay had no uint view of that packed format, so the images read as unbound
  (`[RED] ... has no view of shape 0x81 (storage)`) and the roads drew black. With the option on,
  `class_twin` (`vka_tex.c`) gives packed 4-byte formats R32_UINT / R32_SINT twins, and an image
  with a view of another texel layout is made uncompressed (`VK_IMAGE_COMPRESSION_DISABLED_EXT`),
  since Turnip on a7xx keeps UBWC for it whatever its view formats and the R32_UINT view alone drew
  the roads in black and grey blocks. The host does this for every game now, on every driver; with
  `DM_VK_UBWC_RAWVIEW=0` every image is made as before. On the AYN Thor (Turnip v27.0.0-R1) the
  roads drew right; `TU_DEBUG=noubwc` did too, `sysmem`, `nolrz`, `DM_VK_UBWC=0` and
  `DM_VK_ZSHARE=0` did not.
- **Frame pacing:** the game times its own 30 fps (33.23 ms a frame) and presents at interval 1,
  which beats against the Thor's 117.84 Hz panel (four refreshes are 33.94 ms): in SurfaceFlinger
  about one frame in seven stayed five refreshes. `fps_limit 30` makes the host's limiter tick in
  whole panel refreshes: 10,809 of 10,809 frames on screen for exactly four refreshes over six
  minutes of Colony 9 (SurfaceFlinger `--latency` present times).
- **Resolved: about one boot in four crashed 1–4 s into `nnMain`** on a corrupt heap: `memset`
  (`sdk+0xc9e24`) of a size read from a resource block's footer (`main+0x71e7b8` → `main+0x70a620`),
  null `+0x68` at `main+0x721d88`, wild pointers at `main+0x6f248c` (the heap's free-list walk, the
  same wild value `0x8082848b9197a1` in several boots) and `main+0x721728`. With or without a save
  (3 of 12 with an empty save folder). Not changed by `core_preempt on`, a barrier after file reads,
  `DM_SPIN=0`, `DM_AUDIO=0`, `DM_VK_WORKER=0`; one CPU (`taskset`): 6 of 12. `core_preempt lock`
  (`DM_CORE_PREEMPT=lock`, `hle_thread.c`): a core's threads take turns, a lock held in guest code and given
  up at SVCs, for the first 20 s (`DM_CORE_LOCK_SECS`). 0 of 60 boots crashed (24 with the lock for
  good, 36 with the boot window). Held for good it cost 2–3 hitches of 70–100 ms in 5 min of Colony 9
  (`resource_creater` ran 100 ms in guest code while the main thread waited for core 0); with the
  20 s window, 9,026 of 9,026 frames at four refreshes over the same 5 min route.
  The race is the game's own and crosses cores (AYN Thor, 2026-12-08): every crash is the `memset`
  above on thread `CPU(3)`, the only thread pinned to core 2 (mask 0x4), with the same wild size in
  different boots, while `main` and `resource_creater` are pinned to core 0 (mask 0x1) and
  `DevFileThread` to core 1 (mask 0x2). Horizon runs those cores at the same moment. Without a lock
  3 of 12 boots crashed; with a lock given up only where Horizon switches threads (`DM_CORE_PREEMPT=lock`,
  held for good) 1 of 25. The row's lock is a timing guard: it gives core 0 up at every SVC and so
  slows the boot's main thread. A cut of the read on core 2 would replace it.
- **Open: save thumbnails are black.** `bfsgame00.tmb` (240x180 RGBA) holds 12 non-zero bytes.
- **60 fps (Odin 2, 2026-12-03 and 2026-12-07):** 30 fps by default, 60 selectable (the reviewed 1.1.2 `fpslocker` rows in `game.tsv`). 60 fps is Turnip only on this device: on Turnip 27.0.0-R2 Colony 9 at the 60 cap holds 60 (median 60.0, p10 59.8 fps), while the Qualcomm system driver (676.0) holds about 48 (median 47.7, p10 39.5 fps; command recording bound, GPU busy 12 ms). The 30 cap is steady on both. Game speed is the same at both caps (minimap clock), audio had 0 underruns, PSS peaked at 3.83 GB.
- **60 fps, dialogue and event scenes (Odin 2, Turnip 27.0.0-R2, 2026-12-15):** at the 60 cap an event scene ran 14 % faster than at 30 (Event Theatre, Chapter One "Shulk and Reyn": cut 1 to cut 7 in 32.1 s against 37.5 s), because the waits between lines and shots are counted in frames. Two `flag_cap_u8` rows hold event scenes and NPC talks at 30 under the 60 cap: the event-scene byte `fw::RenderParam::setEventScene` keeps (main+0x597d0), and the talk count `ControlInfo::addFieldTalkCount` keeps (main+0x12d690). With them the same event presented at 33.3 ms (p50 of 6,581 present intervals) under the 60 cap. Field play, battle, Visions and menus leave both at 0, so they stay at 60.
- **60 fps, party follow (Odin 2, Turnip 27.0.0-R2, 2026-12-15):** a player reported that at 60 fps party members fall behind and warp. On the Odin, at 60, Reyn arrived 1.5 to 2 s later after a stop and stopped further from Shulk than at 30 (top-down sprint runs, same ground). The cause is `CharacterController::updateArriveImpl` (main+0x4b38b8): near its spot a follower's speed may drop to 0.9 of the last frame's each frame, so at 60 fps it settles at half the speed. A `patches.tsv` stub uses 1 - 3*dt (0.9 at 30, as shipped; 0.95 at 60). Not yet run on a device: the fix itself, and a warp (the game's warp timers count frames: 1,198 frames behind or 300 frames without 15 m of progress, so at 60 they come after half the time).
- **GPU hang on the Adreno 840 (Turnip Gen8 V39-patched, driverVersion 0x06863063, 2026-12-12):** in the Colony 9 field
  the GPU stops in a late part of a normal frame (`GPU stall: ... 7 of 9 parts have a result; the first without one is part 8`,
  then `the present's submission returned -4 (the device is lost)`) and the game closes with "the GPU driver stopped
  responding". Two phones with that GPU and driver: a player's at 60 fps after about 8 min, a Galaxy Z Fold 8 at 60 fps after
  36 min and at 30 fps after about 2 min of play. No heat, no new pipeline and no GPU time climb before it on the Fold;
  1,300-1,700 draws, as every frame there. With `TU_DEBUG=flushall` (`DM_VK_TU_FLUSHALL`) the Fold played the same save
  for 44 min at 30 fps without a hang, at the same GPU time. The option is recommended on that GPU and driver build only;
  the cause in the driver is not found.
<!-- PEANUTS end -->

## Memory

The NPDM declares no system resource. The 4 GB guest reservation,
with 256 MB each for alias memory and stacks, holds the game's 3.14 GB heap.
The application memory pool remains `0xCD500000`. No game-specific cuts are used;
the SDK takes the existing function-matched address-region adaptations.

**Resolved, streamed texture lifetime:** the first opening-battle run grew to
4.8 GB resident / 5.2 GB GPU while pool and serial counts stayed nearly flat.
A descriptor census found 3,227 finalized textures' cached views retaining
1.1 GB of Switch texture storage. With the general
[descriptor-view retirement fix](../../../peanuts-docs/reference/nvn-objects.md#finalized-textures-kept-by-registered-descriptor-views),
28,643 retired descriptors held zero cached views; the battle stayed near
2.1 GB resident / 2.5 GB GPU through frame 18,600. Late command replay and
compatible views are covered by the Metal texture tests.
At the first Colony 9 tutorial the final run stayed at 2,230 MB resident /
2,512 MB GPU through frame 53,700, then exited cleanly.

## Files and shaders

The merged RomFS contains 18,539 files (13.61 GiB). Its shaders are loose HCPS
programs, XBC1-compressed effect/map files and DRSM model streams containing
XBC1 resources. There is no ARH/ARD archive.

**Resolved, extraction:** the original split found only the six boot stages in
`main`, at `main+0x11ac820`. Dispatching the loose containers through the existing
[Monolith decoder](../../../peanuts-docs/reference/shaders.md#monolith-arh1-xbc1-and-hcpsslct-shader-containers)
finds 15,129 keys: 5,147 vertex, 9,966 pixel, three geometry and 13 compute,
with 10,681 variation pairs. Sources contribute 8,109 map keys, 3,506 character
keys, 2,732 shared shader keys, 776 effect keys and six from `main`.
All 199 shader keys absent during the first title run match this inventory.

**Targeted split (#2644):** without `shader_files.tsv` the targeted scan of the 850
files the map names lacked 14 of the 10,681 pairs, which come from files no map row
names, so every Prepare fell back to the full scan of all 18,539 files. That scan
also reads 18 `.wimdo` files (17 under `/chr/obj/`, plus
`/monolib/shader/mirror_ball.wimdo`) whose standalone SLCTs stop with "HCPS: shader
exceeds program range"; they hold none of the profile's shaders. `shader_files.tsv`
is a full split's `DM_SPLIT_FILES` output (3,456 files) for 1.1.2. With it the
targeted scan's four tables are the profile's byte for byte and none of the 18 is read
(PC split of a 1.1.2 dump, 2026-12-12).

## Rendering

- **Resolved: scenery darkened during the first Colony 9 bridge reply by Shulk** ([PR #365](https://github.com/seedds/nxnative/pull/365)). In version 1.1.2 on the Mac, the depth-of-field initialization draw takes a Float3 position through a uint4 shader declaration. Its missing `w` caused the draw to be clipped, leaving a black depth-of-field buffer that a later composite blended over textured scenery. The general fix and synthetic regression are linked below.

## Running on the Mac

Build with `scripts/build_ipa_from_nsp.py <dump folder> --platform mac`;
it prints the run command. The tested interactive runs used `DM_PRESENT_LINK=0`
for direct presentation. With the default display link, a background window
stopped presenting; no profile override is retained. `Plus`, then `A`, skips an
opening event. In battle, close tutorial pages with `A`, target with `R`, start
with `A`, and approach with the left stick. Select arts with the directional
buttons and confirm with `A`. Each opening event needs its own skip.

## Checks

The full Metal graphics suite passes, including 56 CPU-texture / descriptor
lifetime checks. The Monolith decoder's 12 synthetic tests and the graphics,
tool and documentation suites pass (the Mac-packaging subset was rerun on the
external drive after the internal-disk free-space guard stopped its first run).
Mac and iOS full shader builds both report 15,129 of 15,129 successful shaders;
the Mac pipeline prebuild built all 10,681 pairs with zero failures.

The full five-game `regress.py check --baseline HEAD` report is
`0100FF500E34A000-work/regress-harness/reports/20261028-145620-check/report.md`
in the NSP folder. Xenoblade 2 and 3 cover the shared Monolith decoder; Wonder
and Dread cover other NVN engines; Three Houses covers frequent descriptor
registrations. All five have unchanged MSL and zero new shader or interface
failures. Wonder's gameplay route passes. Dread, Three Houses and Xenoblade 3
have no smoke route and receive static checks only. Xenoblade 2's timed route
reports different screenshots and 2,032 → 2,348 MB peak memory, with no new RED
lines. Inspection shows the baseline still in the cloud movie and the candidate
already at the King Crustip tutorial: screenshots and memory compare different
scenes. The earlier tool-only comparison also captured different loading
stages. This result is inconclusive; further gameplay testing was stopped at
the user's request.

## Found on this game

- [Float32 vertex padding through integer inputs](../../../peanuts-docs/reference/rendering.md#float32-vertex-padding-through-integer-inputs).
- [Monolith ARH1, XBC1 and HCPS/SLCT shader containers](../../../peanuts-docs/reference/shaders.md#monolith-arh1-xbc1-and-hcpsslct-shader-containers): loose programs, effects and model/map streams.
- [Finalized textures kept by registered descriptor views](../../../peanuts-docs/reference/nvn-objects.md#finalized-textures-kept-by-registered-descriptor-views).

## Open

- iPhone device testing, further story progression and saving / reloading.
- 60 fps dialogue rows on a device: an NPC conversation (the talk count row) should present at 30 under the 60 cap, and field play and battle should stay at 60 with both rows. Only the Event Theatre event above ran with the rows.
- 60 fps party follow: the `updateArriveImpl` stub on a device (Reyn's arrival after a stop at 60 against 30), and whether members still warp early at 60 (the frame-counted warp timers in `PcAiOperator::checkEmergencyWarp`, main+0x4b9b70, are not changed).
- Qualcomm system driver at 60 fps: about 48 fps on the Odin 2 (above), so 60 is offered as a Turnip result. Launch-1 shader parts are skipped on that driver (`Driver Build: 1a285a84ae`: no fast-linking graphics pipeline library, `V.gpl=0`, and `< 512.800` disables `DM_VK_PREWARM`), so pipelines compile during play.
- Qualcomm system driver: the title screen draws wrong (the Monado and the wreck beside it show as scattered green and red patches; whole on Turnip). Characters, the field and battles draw right. Not yet bisected against dev alone (dev, dev with #1535, dev with #1536).
- A first-boot crash, 1 of 3 boots on Turnip with a fresh cache: `SIGSEGV` at the end of a guest heap mapping (`addr=0x40f9400000 pc=sdk+0xc9e24 lr=main+0x70a6cc`, thread `CPU(3)`) about 3 s after the first frame; the next start ran. Not yet bisected against dev alone (dev, dev with #1535, dev with #1536).
- Repeat the Xenoblade 2 comparison with a deterministic route when requested.
