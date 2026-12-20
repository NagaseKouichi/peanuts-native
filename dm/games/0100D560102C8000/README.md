# BioShock Infinite: The Complete Edition (`0100D560102C8000`)

Update 1.0.1 (`v65536`) over the base game (`v0`). Nintendo SDK 9.3.1, Unreal Engine 3 (Irrational Games / Virtuos) on NVN, with Wwise audio (`audren`) and Bink 2 movies (`.bik`). Modules `main` and `sdk`.

## Status

Plays on Android with Turnip at 30 fps, which the game holds by itself (present interval 2; the launcher starts at 60), with clean 3D rendering, 3D menu signboards, bloom, rain, shadows, fonts, and synchronized audio across 12+ minutes of continuous active gameplay (title screen, menus, opening rowboat sequence, pier, lighthouse exterior stairs, front door interaction, and lighthouse interior rooms and spiral staircase). Zero per-game driver workarounds or environment overrides are required on Turnip. It needs #1737, #1738 and #1739 (What it needs), and 1 to 2 of 5 boots hang between the logos and the title (Open).

## Tested on

- **Samsung Galaxy S24 Ultra** (Snapdragon 8 Gen 3, Adreno 750, 10.8 GiB RAM, Android SDK 37), **Turnip Gen8 V39** (`driver_id=18`, Vulkan 1.4.367, default settings): 12+ minutes of continuous active gameplay through the rowboat arrival, dock, pier, lighthouse exterior, and lighthouse interior. Locked 30.0 fps (`33.3 ms` frame time, `14.7-22.0 ms` GPU busy even when thermally throttled to 231 MHz while charging). Game RAM stayed at 2.1-2.4 GiB with 0 evictions. Audio stayed in sync across 624,000 AAudio device callbacks (`audio #0` and `audio #1`, 0 underruns across 621/622 2,000-callback windows, tempo `0.996-1.000`, sound `-8..+3 ms` ahead of game time). Zero graphical glitches.
- **Samsung Galaxy S24 Ultra**, **on-device Prepare** (bundled CPython 3.14): `rewrite` (`main` and `sdk`) exited 0; direct `#UE3@` `split` scanned 451 of 15,938 RomFS files (14,032 containers, 34,367 shaders) in 21 s (`exit 0`, tables matched the profile byte for byte); on-device SPIR-V translation ran cleanly (~258 shaders/s active, 6,720/34,367 translated in 26 s before normal charging thermal pause).
- **Samsung Galaxy S24 Ultra**, **Qualcomm system driver** (`0x802fa001`, Build `bb11e2f361`, `DM_VK_DRIVER=system`): title scene OK at 30.0 fps, `SIGSEGV` at the transition into gameplay (see Open).

## Builds

- `v65536` (`1.0.1`): `main=48681f1d90704f6c802cb5a0afc25a34`, `sdk=ad3fdfbd62a5f4b082d385ffe420d440`.
- Combined base + update `.nup` holds the full 1.0.1 RomFS; `main.npdm` declares `0` system resource (`IsVirtualAddressMemoryEnabled = false`).

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x100000000`, `app_pool 0xCD500000`, `sys_resource 0x0`, `mem_used 0x8000000` | [`game.tsv`](game.tsv) | Matches `main.npdm` (`0` system resource) with 128 MiB reserved for rewritten modules |
| UE3 LZ4 / `DNBC` shader extractor | #2096 | Extracts 34,367 shaders from `GlobalShaderCache-NX.bin` and LZ4-compressed `CookedNX_FR/*.xxx` packages (whole-file compressed packages and 32 KiB zero-padded tails) |
| `nn::web::ShowOfflineHtmlPage` auto-accept | #1739 | Boot-time 2K Terms of Service and Privacy Policy offline HTML pages loop forever unless `ShowOfflineHtmlPage` returns `RES_OK` with `OfflineExitReason::CallbackUrlReached` (4) |
| Plain `copy_t2t` subresource extent clamp | #1737 | Game resolves 960x540 and 480x270 targets via `CopyTextureToTexture` with a 1920x1080 copy region; clamping prevents Adreno out-of-bounds image writes and font/bloom corruption |
| Cumulative `SAMPLES_PASSED` without `ResetCounter` | #1738 | UE3 computes `End - Start` across pairs of `ReportCounter(SAMPLES_PASSED)` without calling `ResetCounter`; starting the running count on the first report restores Columbia buildings, walls, and 3D menu signboards |

## Files and shaders

- RomFS contains `GlobalShaderCache-NX.bin` and `CookedNX_FR/*.xxx` packages (whole-file LZ4-compressed UE3 packages and `DNBC` shader containers).
- 34,367 unique shaders translated into 37,784 SPIR-V modules; all 37,784 modules pass `spirv-val`.
- [Targeted / direct shader split](../../../peanuts-docs/development/android/SHADERS.md#targeted-split) reads only the 451 RomFS files and 14,032 `#UE3@` containers recorded in `shader_map.tsv` (no `shader_files.tsv` needed because UE3 uses `separable_pairs`), matching the full scan's tables byte for byte in ~4.7 s on PC and avoiding redundant duplicate shader blobs in mobile RAM.

## Open

- **Qualcomm system driver (`0x802fa001`, Build `bb11e2f361`):** renders the full 3D Columbia title scene cleanly at 30.0 fps (`17.6 ms` GPU) after the `copy_t2t` clamp fix, then crashes with `SIGSEGV` (`SEGV_ACCERR`) in `vulkan.adreno.so+0x1f3278` on the `vk-enc` thread around frame 1308 when transitioning into gameplay. Turnip is required.
- **Intermittent boot hang (~1-2 of 5 boots):** occasionally during the transition from the 2K / Irrational logos to the title screen, the main thread (`0x1001`) blocks indefinitely in `FEvent::Wait` at `main+0x4fd814` (PhysX `PxScene::simulate` completion task). Relaunching boots cleanly; once past the title load, extended gameplay has not hung.
- **Minor UI prompt button icon:** on the bottom menu prompt bar (`SELECT` / `BACK`), the 32x32 button icon texture (`format 0x48`, BC3 sRGB) shows a noisy green/grey square instead of the Switch button glyph. In-game interaction prompts (`KNOCK ON THE DOOR`, `USE BASIN`, `USE SINK`) render cleanly.
- **Coverage:** later Columbia chapters and DLC campaigns (Clash in the Clouds, Burial at Sea Episodes 1 and 2) have not yet been played through.
- **Builds:** only update 1.0.1 (`v65536`) is registered.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK); device runs by the author, owner decision 2026-12-10. <!-- PEANUTS: on the 0.2.0 release list -->
