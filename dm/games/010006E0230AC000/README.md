# Tales of Eternia Remastered (`010006E0230AC000`)

Update v131072 over the base game, SDK 21.4.4. Unity 6000.0.66f2 IL2CPP with CRIWARE (ADX sound banks, Sofdec VP9 movies) on NVN. Modules `main`, `subsdk0` (the SDK's movie library) and `sdk`, plus the game's own plugin `Plugins/GameNative.nro`, which `main` loads with `nn::ro`.

## Status

Plays on Android: base game and update imported and prepared by the app on the device, a new game through the opening, the forest, Rasheans and the world map with field battles, at a steady 60 fps on Turnip and on the device's own Qualcomm driver. On the Qualcomm driver the profile turns push descriptors off (below); a new game on it then had about 26 minutes of control. In-game version string: Ver. 2.1.0. No game-specific patch and no shared-code change. iPhone, iPad and Mac are not checked.

## Tested on

The test app with this profile only (`-PnxGames=010006E0230AC000`, generic host). The base `.nsz` and the v131072 update `.nsz` were put in the game folder as players have them; the app imported them into a `.nup` and prepared them itself (import, rewrite 1,000 of 1,000, targeted split 6 of 6 files, 15,983 of 15,983 shaders, pack 208 MiB) in 4 min 23 s. The rewrite also found and rewrote `GameNative.nro` (2.7 s).

| Device | Driver | Result |
|---|---|---|
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 14.9 GiB, Android 13) | Turnip 27.0.0-R2 | With `push_desc_qcom_old off` in the profile: no `DM_VK_PUSH_DESC` line, push descriptors stay on, and the "Huh?" scene of a new game draws Reid right. Before the key: new game: both opening movies (VP9 1080p, libvpx, 3.8 to 4.6 ms a frame), the opening scenes, the forest with field battles (two Night Raids won, a Beast Bear lost twice), the crash-site events, the story battle in Rasheans, the village, the world map and a battle against bandits and zombies, a camp skit with voices; about 16 minutes of control (30 minutes logged, dialogue and menus left out). 60 fps: two 10-minute SurfaceFlinger windows of 36,030 and 36,070 presents, 59.98 fps, frame interval median and p99 16.67 ms, slowest 50 ms and 66.7 ms, one interval over 50 ms in 20 minutes. Footprint 2.1 GB peak (PSS 2.77 GB, of which 1.6 GB graphics); thermal status 0. No crash. |
| AYN Odin 2 | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, 06/04/23; driver version 0x802a4000; Vulkan 1.3.128) | With `push_desc_qcom_old off` (log: `[auto] DM_VK_PUSH_DESC=0 ... the profile's push_desc_qcom_old off`): a new game through the "Huh?" scene (Reid drawn right), the forest with three field battles, the crash-site events, the story battle in Rasheans, Farah's house, the village, the world map with four more battles and the bridge event; about 26 minutes of control (about 8 of them getting past a collision edge on the stairs in Farah's house), no misdrawn sprite seen. Two 10-minute SurfaceFlinger windows: 39,416 presents in 660.5 s (59.68 fps, six intervals of 83 to 1,017 ms, all in the 15 s cut from the elder's house to the story battle) and 36,025 presents in 600.4 s (60.00 fps, slowest 33.3 ms); median and p99 16.67 ms in both. Footprint 1.34 GB peak. No crash. |

**Sound.** The game opens one 6-channel AudioOut; it plays through a 48 kHz stereo AAudio stream. The Turnip run logged 40 underruns in about 920,000 device callbacks (159 ms of zero padding in 30 minutes), the first Qualcomm run 3, the second (with the key) 17 in about 974,000 (132 ms). Recordings of a field battle and of a voiced skit on both drivers (screen and device audio together) show continuous audio with no gap over 50 ms, no drift between the audio and video clocks over 60 s, and each voice line starting within 0.1 s of its subtitle (one line 0.45 s ahead of its subtitle on both drivers, so the game's own timing). No `sound ... ms ahead` or tempo lines: the host keeps no such count for this game. Nobody listened on the device: crackle by ear is not checked.

**Push descriptors on Qualcomm's driver before 512.800.** On the Odin 2's Qualcomm driver (512.676), with push descriptors on, a new game draws Reid's field sprite in the second forest road scene of the opening (where he says "Huh?") with tiles of the font atlas and the UI icon atlas, in place of the sprite and at its size, for the whole scene. The scene before it and the one after it draw him right, and Turnip 27.0.0-R2 draws the same scene right. Same scene, same driver, same presses, only the switch changed:

| Switches | Reid's sprite |
|---|---|
| defaults (push descriptors on, `DM_VK_PUSH_DELTA=1` from the driver rule) | font and UI atlas tiles, twice (the second time with the game's pipeline cache deleted first) |
| `DM_VK_PUSH_DELTA=0` | font and UI atlas tiles |
| `DM_VK_PUSH_DESC=0` | drawn right |

So the image a sprite draw samples goes wrong when its descriptors are pushed on that driver, whether or not the push is partial. The profile asks for `push_desc_qcom_old off` (draw and compute layouts without push descriptors on Qualcomm before 512.800 only), as [Hollow Knight: Silksong](../010013C00E930000/README.md), [Sea of Stars](../01008C0016544000/README.md) and [TRIANGLE STRATEGY](../0100CC80140F8000/README.md) do for their own artefacts on that driver. Turnip and Qualcomm 512.800 and later keep push descriptors.

## Builds

- Update v131072: `main=b52625611ef77737706f69c3187a5df3`, `subsdk0=fc537f0b21c880e89d6f247d22a150ca`, `sdk=148394139d9d26ca8afd5c9ba5d30601`. The update's RomFS is the whole patched tree (33,666 files, 5.25 GB).

## Files and shaders

- 33,552 UnityFS bundles (Addressables, `Data/StreamingAssets/aa/Switch`), 68 CRI UTF files (`.acb` / `.acf`), 4 `.awb` banks, 18 CRI USM movies (`Data/StreamingAssets/Movie/vp9switch/*.pmf.dat`, 1.06 GB) and one 0.9 GB `Data/StreamingAssets/Archive/DATA.zarc`.
- 15,983 shaders (7,955 vertex, 7,959 pixel, 68 compute, 1 geometry): 15,972 from `Data/` and the player's 11 GLSLC outputs in `main`. They are in 6 of the 33,666 RomFS files (`shader_files.tsv`).
- Full split on a PC: 2 min 2 s. Targeted split (`DM_SPLIT_TARGETED=1`): 9.4 s, its tables byte for byte the full split's.

## Open

- Combat by hand: battles went through scripted presses, which cannot dodge or guard in time, so harder fights were lost. Nothing points at the port.
- Playing with the device's own controls and listening by ear (crackle).
- Other devices (Flip 2, Thor), a run past Rasheans and the world map near it, memory in later areas, a run Android kills and resumes.
- iPhone, iPad and Mac.
- The base game alone (v0) was not played; packing it takes a derived profile.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK); device runs by the author, owner decision 2026-12-10. <!-- PEANUTS: on the 0.2.0 release list -->
