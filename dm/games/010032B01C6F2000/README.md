# Dreadout 2

## Status

The v393216 build (update 0.7 over the base game; base and update were combined when the pack was built on the PC) reached eight frame loops on a Samsung Galaxy S23 (SM-S911B, 8 GB RAM, Android 16) with the Qualcomm system driver and with Turnip 27.0.0-R2. I played the startup, the menu and the Act 2 hospital mission on earlier saves, and 10-minute fresh-save sessions on both drivers on 2026-12-07 at the launcher's 30 fps cap. The digests report readiness PASS, no unexpected `[RED]` groups other than the one movie line noted below, and end with `stopped by the user`.

## Tested on

- Device: Samsung Galaxy S23 (SM-S911B), Snapdragon 8 Gen 2 / Adreno 740, 8 GB RAM, Android 16 (SDK 36).
- Drivers: Qualcomm Adreno Vulkan Driver (system), Driver Build `3df4c357f0 / I515341007c`, Vulkan 1.3.128; Turnip (Mesa 27.0.0-devel `git-2648b2059f`), Vulkan 1.4.367, driver ID 18, through `DM_VK_DRIVER=Turnip_27.0.0-R2`; earlier runs also used PurpleVK 26.3.0-devel (`git-62ac221a33`) through `DM_VK_DRIVER`.
- App/host commit: `7fa6ddbf4ac6` for the 2026-12-05 runs, `513d1579f12d` for the 2026-12-07 runs; shader chain `f36b2a1bcf19`, profile `010032B01C6F2000`.
- Build ID from the logs: `PN_BUILD_ID=FEEA420683820CD5...`, matching the 32-hex survey ID `feea420683820cd533697f0caab4a0f1`; sdk `8618895246b420329b77746b960a66ab`, subsdk0 `368f01d5cb42f06cd125dc739d036719` from the survey.
- Runs: Qualcomm `010032B01C6F2000-20261205-144605`, `...151810` (fresh cache, cap 60), `...152326` (cap 60), `...152431` (30 fps), `010032B01C6F2000-20261207-135750` (fresh cache, fresh save, cap 30, about 10 min); Turnip `010032B01C6F2000-20261205-154613` (fresh cache, cap 60), `...155031` (cap 30), and `010032B01C6F2000-20261207-134111` (Turnip 27.0.0-R2, fresh cache, fresh save, cap 30, about 10 min); Qualcomm soak `010032B01C6F2000-20261207-203904` (fresh cache, cap 30, 30 min of play with PSS sampled every 3 min); Turnip soak `010032B01C6F2000-20261207-223920` (Turnip 27.0.0-R2, cap 30, 40 min of play with PSS sampled every 3 min).

## Builds

- v393216, display version 0.7 (the update used for the survey).
- Other builds: not tested.

## Frame rate

- The caps were launcher choices, not profile rows. At cap 60 the host rewrites Unreal's `rhi.SyncInterval` from 2 to 1 on both game and render threads; at 30 / Game owned it leaves the game's interval 2 alone.
- Qualcomm, cap 60 (fresh cache): game fps 12.9 / 47.1 / 60; frame time p50 16.67 / 20.14 / 24.56 ms, p95 17.77 / 26.49 / 100.42 ms, worst 2523.86 ms over 36 windows of 300 frames; long frames 1849.
- Turnip T30, cap 60 (fresh cache): game fps 8.8 / 58.5 / 60.9; p50 16.68 / 17.12 / 18.94 ms, p95 18.2 / 21.82 / 69.71 ms, worst 2065.63 ms over 23 windows; long frames 1043.
- Turnip T30, cap 30: game fps 11.9 / 30 / 30.4; p50 32.94 / 33.3 / 33.41 ms, p95 35.67 / 37.52 / 95.05 ms, worst 1894.48 ms over 20 windows; long frames 1131.
- Qualcomm, cap 30, fresh save (2026-12-07): game fps 11.5 / 29.7 / 31.2; p50 32.78 / 33.37 / 44.43 ms, p95 34.81 / 40.01 / 134.39 ms, worst 2392.9 ms over 59 windows; long frames 1817.
- Turnip 27.0.0-R2, cap 30, fresh save (2026-12-07): game fps 6 / 30 / 30.4; p50 33.11 / 33.33 / 33.55 ms, p95 35.52 / 38.4 / 70.4 ms, worst 797.64 ms over 61 windows; long frames 3137.
- Qualcomm soak, cap 30, 30 min (2026-12-07): game fps 3.8 / 29.9 / 31.1 over 119 readings; p50 32.99 / 33.32 / 33.43 ms, p95 34.68 / 36.41 / 119.81 ms, worst 2795.1 ms over 178 windows; long frames 4181; `[heat-throttle]` 42 times.`n- Turnip 27.0.0-R2 soak, cap 30, 40 min (2026-12-07): game fps 4.8 / 30 / 31.3 over 151 readings; p50 32.97 / 33.35 / 33.68 ms, p95 35.46 / 37.18 / 111.35 ms, worst 1921.88 ms over 226 windows; long frames 14,608; `[heat-throttle]` 48 times.
- Game speed: no numeric clock measurement; the number on the save/load screen is wall-clock time. A 3-second walk across the street was repeated at 60 and 30 fps; the character covered visibly less ground at 30 fps, so the game appears to count frames. No cap row is offered (method J).
- Memory peak: 1908 MiB (GPU 1433) at Qualcomm cap 60; 2488 MiB (GPU 1382) at Turnip T30 cap 60; 2190 MiB (GPU 1189) at Turnip 27.0.0-R2 cap 30; 1489 MiB (GPU 1314) at Qualcomm cap 30. Not Tier B evidence.

## Fast Prepare

- `shader_files.tsv` comes from a full split with `DM_SPLIT_FILES`, not by hand. It names `DreadOut2/Content/Paks/DreadOut2-Switch.pak`, the one RomFS file the split found shaders in; the shaders are inline in that pak, not in a separate Unreal shader code archive.
- Full split with `DM_SPLIT_FILES` and `J=1`: 294 s. Targeted split with `DM_SPLIT_TARGETED=1` and `J=1`: 66 s. `cmp` reports OK for all four tables.

## Found on this game

- The cap-60 digests report `[game-catchup-stall]` ([a fixed-step mode chosen by a frame limit catches up until the frame rate collapses](../../../peanuts-docs/reference/frame-rate.md#a-fixed-step-mode-chosen-by-a-frame-limit-catches-up-until-the-frame-rate-collapses-android)) and `[heat-throttle]` on both drivers. The cap did not hold in the object-heavy area, so it is not offered by the profile.
- The Qualcomm fresh-save run logged one `[RED]` movie line (`AVC picture reordered by 1, past the measured bound 0`); it did not stop play.
- Process PSS (`dumpsys meminfo` of the `:game` process) grew from 1,287 MiB at 20:40 to a peak of 4,047 MiB at 21:07 over the 30-minute soak; the host's own footprint reads 1,642 MiB peak. The two meters differ (PSS counts every mapped page), and the growth is not yet attributed to a scene or to a leak. On Turnip the same meter went from 1,381 MiB to a 4,181 MiB peak and then held around 3,650 to 3,720 MiB for the next 25 minutes.

## Open

- Game speed was not measured numerically; the 3-second walk gave only a qualitative result. The 60 fps cap is not known to be safe and is not offered; the launcher starts at 60 fps by default, so until a timing method is found players should pick 30 fps or Game owned.
- The doctor's-head graphics bug (Qualcomm, Act 2 after the hospital mission) is the known push-descriptor case: with `DM_VK_PUSH_DESC=0` (the `push_desc_qcom_old off` path) the head renders normally, and Turnip does not show it ([rendering.md](../../../peanuts-docs/reference/rendering.md#push-descriptors-corrupt-deferred-ubo-updates-inside-a-render-pass-on-qualcomms-driver-android)). The scene can be loaded again from the save (watching the autosave icon), so the bug can be reproduced from it.
- The only device available has 8 GB RAM, below the README's 12 GB recommendation; the 12 GB / 10-minute release-list run was not done.
- Other phones, other builds and companion state not checked.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
