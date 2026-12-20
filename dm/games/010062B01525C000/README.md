# Persona 4 Golden (`010062B01525C000`)

Update 1.0.2 (`v131072`), SDK 14.3.0. Atlus's own engine with CRI middleware
(CRIWARE), on NVN. Modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`. No
game-specific rewriter cuts or host rules: `main` has 5 rewrite sites and the
standard rewriter covers them.

On the Mac: the opening movie with sound, the title screen and its menu, a new
game through the first in-game notices, and the Velvet Room dialogue scene, at
60 fps (frame time p50 16.66 ms), drawing 243 render passes a frame in the
busiest scene. No `[RED]` line during a run of 9,900 frames. Not tested on the
iPhone: no IPA was built, and the touch layout is untested.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `sys_resource 0x0` | [`game.tsv`](game.tsv) | the NPDM declares 0 MB of system resource: `IsVirtualAddressMemoryEnabled` is false, so `main` maps its own heap and no heap check runs |
| 3.5 GB layout: `mem_reserve 0xe0000000`, `mem_alias 0x10000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | the provisional layout, which holds through boot and the first scene: `main` carries about 471 MB of bss, counted by the big-module rule |
| `modules main subsdk0 sdk` | `game.tsv` | `main` imports from all three; `subsdk0` is NintendoSDK_movie |
| `shader_groups /sysdat.cpk/=sysdat` | `game.tsv` | every shader is a BNSH entry under `sysdat.cpk` |
| `romfs_marker data.cpk` | `game.tsv` | the RomFS is a root of CPKs |
| `pad_layout full` | `game.tsv` | the game uses the full controller; the touch layout is untested |

## Files

- RomFS: 12 files, 9.04 GB — eleven `.cpk` at the root (`data.cpk` 7.2 GB,
  `data_movie.cpk` 1.4 GB, one per language, and the small `sysdat.cpk` that
  holds the shaders) plus `data_cri/sound/adx2/common.acf`. The packer extracts
  it as a `DMROMFS1` image (`RomFS.img`, 9.7 GB), which the host mounts
  directly.
- `main` is 5.2 MB of text with 471 MB of bss; `subsdk0` supplies the movie
  player and `sdk` the system services.
- The CPKs are decoded by `cpk.py` (CRILAYLA), so the shader split reads them
  like a folder tree.

## Shaders

- 26 shaders in total, 8 vertex and 18 pixel, all BNSH entries under
  `sysdat.cpk/shaders` (`P4G/`, `system/`, `system/posteffect/hdr/`). All
  translate and compile for Mac.
- No shader pairs and no compute shaders, so `shader_pairs.tsv`,
  `pso_pairs.tsv` and `shader_facts.tsv` hold only their headers.
- `pso_manifest.tsv` covers boot, the opening movie, the title screen and a new
  game into the first Velvet Room scene.

## Memory

- Resident memory was 1370 MB with 1672 MB of Metal allocations at the end of a
  long run, after the game had loaded its opening scenes.

<!-- PEANUTS begin: Android results -->
## Android

- 2026-12-01, OnePlus 13R (`CPH2691`, Snapdragon 8 Gen 3 / `QTI SM8650`, Adreno 750, 11.0 GiB RAM, Android 16 / API 36), `peanuts-native-0.1.9-dev` (`d48407c4fc6c`, shader chain `f36b2a1bcf19` / `67daf7a35f16`); 1.0.2 (`v131072`, `main=66b2b6d53549a6364a43f69e282e3882`) prepared on-device in 47 s (`26/26` shaders valid for `spirv-val --target-env vulkan1.3`, `PASS` readiness). Real gameplay past level load on both drivers with no crashes, no failed pipelines, clean VP9 movie playback (`libvpx v1.17.0`, 4 threads), and only the Android `mtl_*` statistics stubs as `[RED]` lines.
- **Qualcomm system driver** (`512.762.41`, `0x802fa029`, Build `f6b5df5188`, `09/19/25`, Vulkan 1.3.128): 33.6 min / 121,040 frames at 60.10 fps median (frame time p50 16.67 ms, GPU p50 3.22 ms, 58 dropped frames); `DM_VK_PREWARM=0` and `DM_VK_VIN_DYN=0` auto-applied on Qualcomm `< 512.800` (48 async graphics pipelines, 2,321 skipped draws); process footprint 784 MiB median / 1,010 MiB max (1,216 MiB Vulkan total at end).
- **Turnip** (`Turnip Adreno Driver T30 (@Mr_Purple_666)`, `PurpleVK 26.3.0-devel (git-62ac221a33)`, `0x6802063`, Vulkan 1.4.359): 20.1 min / 72,300 frames at 60.00 fps median (frame time p50 16.67 ms, GPU p50 1.59 ms, 57 dropped frames); `DM_VK_VIN_DYN=1` (95% vertex input reuse) and GPL enabled (60 graphics pipelines, 19 linked in 0.4 ms, 1,163 skipped draws); process footprint 1,747 MiB median / 1,842 MiB max (1,231 MiB Vulkan total at end).
- Not checked: Turnip `27.0.0-R2`, Qualcomm drivers from `512.800` on, external SurfaceFlinger capture, a dual-screen handheld, and full playthrough to completion.
<!-- PEANUTS end -->

## Open

- The memory keys are the provisional ones; they hold through the tested route
  and were not measured further.
- Only the 1.0.2 build (`v131072`) is registered. The base 1.0.0 build and
  the 1.0.1 update are not.
- iPhone: not built, not installed, not tested.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
