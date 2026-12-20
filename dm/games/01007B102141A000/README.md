<!-- PEANUTS: new profile, not on the release list -->
# The Legend of Heroes: Trails beyond the Horizon (`01007B102141A000`)

Nihon Falcom's engine (the one of Trails through Daybreak II), rendering with NVN. Update 1.0.6 (v131072) over the base 1.0.0 (v0), SDK 20.5.21. Modules `main`, `subsdk0` (NintendoSDK_movie, imported by `main`) and `sdk`. The NPDM declares 16 MiB of system resource.

## Status

**Plays on a test app, on Turnip, from the opening through the first battle into the ruins' field. Not on the release list.** The shaders are in a PH3 archive (`asset_shader.p3a`) that the split reads only with the P3A reader (#1000, on `dev` as feeefe0d); without it the split finds the 18 shaders in `main` and nothing else.

One session ran on an AYN Odin 2 on Turnip 27.0.0-R2 ([Tested on](#tested-on)). The test app imported the base and the update into one `.nup` and prepared the pack on the phone: 10,320 of 10,320 shaders translated, 27,588 modules, every one valid for spirv-val (Vulkan 1.3). A fresh English New Game on Normal played the opening with no skips (the Zeku Space Base rocket launch, Marduk, the ruins) into the Elder Wyvern Command Battle. Attack with Van hit for 545 (4,873 to 4,328), the SCLM help appeared and the next party member became active.

- No frame had a large flat colour block in the first 120 s of the opening (3,593 frames of a screen recording; the worst was 0.08 % of the frame). The rocket-launch scene had no overlapping glyphs and no black lower image, and the log had no unregistered texture IDs.
- At the battle command menu, idle, about 32 s of SurfaceFlinger: 30.0 fps, median 33.3 ms, slowest 33.3 ms, no gap over 50 ms. The host digest of the whole session (26.2 min, mostly the opening's scenes): 14,388 frames on screen, 6 dropped, the slowest 305 ms at frame 3,535 (a scene load at 121.7 s). Memory 1.4 to 2.2 GiB, GPU memory 0.5 to 1.4 GiB.
- No crash, no GPU hang. One `[RED]` line besides the usual stubs: `NVN unimplemented function called: nvnDeviceGenerateDebugDomainId`, once at start.

Frame rate: the game holds itself to 30 fps (present interval 2) through a frame-rate target in its data, `[main+0x9fbea0]+0x34`. The profile writes it with FPSLocker Warehouse's config for 1.0.6 (`fpslocker`, `target_i32`), so the launcher offers 30 (the default, the game's own rate) and 60. On the AYN Thor (Turnip 27.0.0-R2) at 60 the game asked for interval 1 and ran 58.9 to 59.1 fps on the 59.5 Hz panel (log: `reviewed FPS memory writes applied at 60 fps`). The game steps by elapsed time: from the same autosave, a two-second walk ends at the same place at 30 and at 60 (screenshots of the end positions differ by a mean of 3.8 grey levels, the walk itself by 39).

Fast Prepare, on a PC (dev `393a90a4` with the P3A reader, the `.nup` of base 1.0.0 and update 1.0.6 read in place): the full split took 32.8 s and the targeted split (`DM_SPLIT_TARGETED=1`, a separate output folder) 13.2 s. The targeted split read 1 of the 35 RomFS files, and its `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv` match the full split's byte for byte. The full split's tables and its `shader_files.tsv` are this profile's, byte for byte.

## Tested on

| Phone | Chip, RAM | Android | Driver | App build | Played |
|---|---|---|---|---|---|
| AYN Odin 2 | Snapdragon 8 Gen 2 (Adreno 740), 16 GB (14.9 GiB reported) | 13 (SDK 33) | Turnip 27.0.0-R2 (Mesa 27.0.0-devel git-2648b2059f, driver ID 18) | `peanuts-native-0.1.8-dev`, commit `2f4a2121948e`: `main` 0.1.8 (`0766fc9c`) with the descriptor-pool fix (#785) and this profile with the P3A reader; pack made by the app | New Game on Normal, the opening, the first Command Battle (one Attack, one party turn change). 2026-11-26 |
| AYN Thor | QCS8550 (Adreno 740), 12 GB | 13 | Turnip 27.0.0-R2 | test app of `dev` `d4b89232` with this profile (`dbeaf04a`), pack prepared on the phone | fresh pipeline cache; New Game on Normal through the opening, the Elder Wyvern Command Battle and the ruins' field to the autosave at 14:34 of play time, played by hand; 30.0 fps (median of 340 five-second windows, lowest 28.7), no graphical issue seen |
| AYN Thor | as above | 13 | Qualcomm system driver (512.676, build 69e13475cb) | test app of `dev` `f738f616` with this profile (`b76c99dd`), pack prepared on the phone | fresh pipeline cache; the autosave loaded, about 7 minutes walking the ruins' field at the 60 cap (58.9 fps median); no device loss, but square dark shadows on the floor (see [Open](#open)) |

The log reported `PN_BUILD_ID=11D7F970861DFA66722E6E5C4725F4F7...`, the 1.0.6 `main` below.

Earlier runs, on trees before the descriptor-pool fix (kept for the symptom):

- AYN Thor, Turnip v27.0.0-R1, this profile and the P3A reader only: New Game reached the Elder Wyvern Command Battle, but readable frames alternated with large red, yellow and white rectangles. `ui_basic_p.nvn` (`b1d413be3527ef40`) read unregistered texture IDs 310 and 311 at bindings 257 and 259. The descriptor-pool fix (#785) removed them ([The descriptor pools](../0100F6701FED4000/README.md#the-descriptor-pools), the same engine).
- AYN Odin 2, Turnip v27.0.0-R1, an earlier version of this profile with a 2.625 GiB alias region: the game stopped before presenting (`0x1803` from `AllocateAddressRegion`, see [Memory](#memory)).

## Builds

| Version | Module | Build ID |
|---|---|---|
| 1.0.6 (v131072) | `main` | `11d7f970861dfa66722e6e5c4725f4f7` |
| 1.0.6 (v131072) | `subsdk0` | `a870a783a09f57256d3630b73485398e` |
| 1.0.6 (v131072) | `sdk` | `c668ae02ea221e429677aa61d3dab7c6` |

The patch CNMT `01007B102141A800` names application `01007B102141A000`; the display version comes from its `control.nacp`. The base's `main` (`b008189564487bf4e18dfa587286f6c1`) has no build row, so a build needs the update.

## Shaders

The update's patch carries the whole updated ExeFS but none of the bytes of `asset_shader.p3a`: its BKTR mapping points back to a single extent of the base's RomFS, so the split reads the merged view (base plus update). `z_patch.p3a` holds model and voice overrides, not shaders.

`asset_shader.p3a` is a 456,902,689-byte [PH3 archive](https://github.com/ph3at/p3a-format), version 1200, of 37,619 LZ4 members named `asset/nx/shader/*.nvn`. The P3A reader decodes only the `.nvn` members, and reads the member index of the game's other P3A files without inflating their models, textures or voices.

The split over the merged RomFS (35 files: 16 `.p3a`, 17 movies, 2 fonts) and the 1.0.6 `main` finds 10,320 shaders: 8,796 pixel, 1,488 vertex and 36 compute; 10,302 come from the archive and 18 from `main`. `shader_files.tsv` names only `asset_shader.p3a`.

The 1,488 rows of `shader_pairs.tsv` are the splitter's single-stage input cover, not pairs seen in play. No prewarm seed is recorded.

To repeat, from the repository root with `OUT` a work folder, `KEYS` the keys and `BASE` / `PATCH` the two NSPs:

```sh
nximport_cli --keys "$KEYS" nup "$OUT/horizon.nup" 01007b102141a000 "$BASE" "$PATCH"
export DM_GAME=01007B102141A000
root="$OUT/horizon.nup:update/131072"
DM_SPLIT_FILES="$OUT/shader_files.tsv" python dm/gfx/tools/shader_split.py \
    "$root/romfs" "$root/exefs/main" "$OUT/pkg" "$OUT/shader_map.tsv" \
    "$OUT/shader_facts.tsv" "$OUT/shader_pairs.tsv" "$OUT/pso_pairs.tsv"
DMSH_VK_REQUIRE_ALL=1 python scripts/pack_android.py "$OUT/horizon.nup" --version 131072 \
    --out "$OUT/pack" --shader-pkg "$OUT/pkg" --shader-cache "$OUT/shader-cache"
```

## Memory

`nninitStartup` (`main+0x80ec40`) subtracts used from total memory, rounds down to 2 MiB, subtracts `0x53400000`, then calls `SetMemoryHeapSize`. With the host's 3,285 MiB pool and the default 64 MiB used floor this asks for at most 1,888 MiB. The profile leaves 1,920 MiB for the heap, following the packer's 128 MiB rounding. This comes from the executable, not a measured peak.

The heap is not the game's virtual arena. `main+0xa2db8` loads a `0x53400000` budget; `main+0xa2e98` through `+0xa2ec0` multiply it by ten, round up to 2 MiB, and request `0x340800000` bytes (13.01 GiB) with `nn::os::AllocateAddressRegion`. A 2.625 GiB alias region can never fit that request: the Odin 2 log reported `0x1803` and kept the requested byte count in `x26`.

The profile gives the alias region 16 GiB without changing the heap capacity, pool, stack or system resource. Replaying the update SDK's range search with its rewritten 62 MiB node area and the Odin 2's address base placed the arena at `[0x4014000000, 0x4354800000)`, inside the alias range `[0x4010000000, 0x4410000000)` and below the stack. This is a virtual reservation; it does not commit 13 GiB of physical memory.

## Open

- The Qualcomm system driver (AYN Thor, 512.676) draws the floor's tree shadows as dark squares that move from frame to frame; Turnip draws them right. The shadow map (1024x1024 D16, depth-only passes) starts with the shadow-cache stitch (pixel `e356305a9fe7e4de`, the key of Trails in the Sky 1st Chapter's stitch). Splitting the pass after it on this driver did not help, nor did classic render passes; it looks like the driver's wrong pixel shader inputs for draws that write no colour (peanuts-docs/reference/rendering.md, "Effects in 32x32 cells on Qualcomm's driver"), which `DM_VK_DEPTH_ONLY_BLEND` cannot reach without a colour target. Not fixed. On the same phone and runtime, Trails through Daybreak II (the same engine) lost the device on this driver before its title screen ([its Known limits](../0100F6701FED4000/README.md#known-limits)); this game does not.
- Frame rate: only 30 and 60 are offered and timed (the walk at both). Battle and cutscene speed at 60 were not timed separately; 40 / 45 are not offered.
- Not played: save and load, play past the ruins, a fight on the Qualcomm driver, and 10 minutes on it. No memory peak at a heavy spot.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). Use Turnip: on Qualcomm's own driver tree shadows draw as squares. <!-- PEANUTS: on the 0.2.0 release list -->
