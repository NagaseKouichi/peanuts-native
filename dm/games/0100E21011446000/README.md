# Monster Hunter Stories 2: Wings of Ruin (`0100E21011446000`)

Update 1.5.2 (v589824) and 1.6.1 (v786432) over base v0, SDK 9.6.0, Capcom MT Framework (ARC archives + SPK shader package), NVN. Modules `main`, `subsdk0` (`NintendoSDK_movie`) and `sdk`.

## Status

Playable on Android past initial level load on both Turnip `27.0.0-R2` and Qualcomm system driver `512.762.49` (Qualcomm command-encoder ring wrap fixed for every game in #2372) with zero crashes, working atomic saves, passing `device_smoke.py` (`baseline 1`), and normal 1x game speed across `30 / 40 / 45 / 60` fps (`fps_limit 30`, `fps_limit_min 30`; `30` fps default matches the native Switch frame rate and keeps open-field thermals low). Requires `mem_used 0x5000000` (modules take 68 MB, above the 64 MB default), `depth_mode zero`, and `ikb_appear_delay 25` (#2383) for inline keyboard character naming.

Visuals show black briefly only on first visit while pipelines compile on a cold cache; warm-cache visits render immediately.

## Tested on

- **OnePlus 13R** (`OnePlus CPH2691`, Snapdragon 8 Gen 3 / SM8650, Adreno 750, 12 GB / 11.0 GiB usable RAM, Android 17 / SDK 37), `peanuts-native-0.1.11-dev` (`bc2e33f6820f`, launcher defaults: 30 fps cap, `sgsr1`, background pipelines on, `PN_AUDIO_FOLLOW=1`, no Extra environment overrides, cold pipeline cache, 31 DLCs mounted):
  - **Turnip `27.0.0-R2`** (`Mesa 27.0.0-devel (git-2648b2059f)`, driver ID 18, `0x6863063`, Vulkan 1.4.367): 33.9 min soak (59,272 frames, `2,031.83 s`, 57 atomic saves), median 30.0 fps (`p50 33.33–33.40 ms`, `p95 33.38–56.07 ms`, 105 dropped across 197 windows), steady-state GPU `8.6/8.9 ms` and replay `5.9 ms` (`984` draws), total PSS (`dumpsys meminfo`) `1,848` → peak `3,496 MiB` at +33m (steady `3,458–3,496 MiB` from +21m to +33m; host footprint `1,874 / 2,217 / 2,651 MiB`, GPU memory `518 / 1,284 / 1,495 MiB`), 2,251 pipelines built (`0` failed, `4,540` prewarm keys), `0` `[RED]` lines, `thermal status 0`.
  - **Qualcomm system driver** (`512.762.49`, `0x802fa031`, Build `fbaa41a131`, `Ib9ac275061`, `07/31/26`, compiler `E031.45.02.43`, driver ID 8, Vulkan 1.3.128, no `vk_enc_qcom_old` override): 36+ min soak (65,412 frames, 37 PSS samples), median 30.0 fps (`p50 33.33–33.88 ms`, `p95 33.39–56.37 ms`, 123 dropped across 218 windows), steady-state GPU `9.3/9.8 ms` at 100 % KGSL clock floor and replay `12.9 ms` (`1,111` draws), total PSS `1,247` → peak `2,394` → `2,284 MiB` at +36m (flat after +11m; host footprint `780 / 1,407 / 1,595 MiB`, GPU memory `518 / 1,207 / 1,474 MiB`), 2,289 pipelines built (`0` failed, `2,289` prewarm keys), `thermal status 0`, zero crashes or hangs.
  - **Automated smoke (`device_smoke.py`, Turnip `27.0.0-R2`, `bc2e33f6820f`):** ABBA, 80.0 s per run — **PASS** (`2/2 → 2/2` reached, `29.975 → 30` fps, `p95 33.46 → 33.415 ms`, zero new `[RED]` kinds, `[gate]` same, `0 → 0` shaders not in library).
  - **Inline keyboard minimal-set check (post-#2383):** `ikb_appear_delay 25` alone named and confirmed character `Raider` cleanly into gameplay (`52e5d37165b5`); `ikb_word_guard on` alone (`DM_SWKBD_INLINE_DELAY=1`, `f1e60b0ca069`) failed (stuck on empty box, name stayed `Leo`).
  - **Per-cap check (Pona Grasslands open field, Qualcomm `512.762.49`):** 30 fps (`33.3–33.4 ms`, `68–76 °C`, `7.2–8.5 W`), 40 fps (`24.0–25.1 ms`, `75–79 °C`, `8.4–9.1 W`), 45 fps (`22.2–22.3 ms` with `26–28 ms` dips, `82–95 °C`, `9.6–11.4 W`), 60 fps (`17.0–21.0 ms` / ~48–59 fps, `89–95 °C`, `10.4–11.6 W`). Earlier 19.7 min multi-cap session held 1x game speed across 30 / 40 / 45 / 60 fps (`30.00 / 40.00 / 45.00 / 60.10` fps medians).
- **Retroid Pocket 6** (Snapdragon 8 Gen 2, Adreno 740, 12 GB RAM, Android 13, tested by Veierae on `v786432` / 1.6.1 with `sgsr1`, 30 fps cap, Handheld mode, 31 DLCs mounted): 89 min across 3 sessions (34 min prologue + 21 min imported save with all 31 DLCs + 34 min Alcala Valley overworld/town traversal) using Turnip `27.0.0-R2` and `Turnip-Peanuts-A6xx-A7xx-27.0.0-devel-2648b2059f`, 30.0 fps median (48–57 °C), zero crashes or visual glitches.
- **AYN Thor** (Adreno 740, 14.9 GiB RAM, Android 13 / SDK 33, tested by Mr Bare Bones), `peanuts-native-0.1.10-dev` (`sgsr1`, `DM_VK_PSO_ASYNC=2`, Turnip Mr. Purple T30 `PurpleVK 26.3.0-devel`): 23.5 min run (63,649 frames, 2,362 pipelines, 34 atomic saves, 4 boot underruns then 0), 1x game speed at 30 / 45 / 60 fps (`30.00 / 45.00 / 60.00` fps medians).

## Builds

- `v786432` (1.6.1): `main=c91d98a546e55d5cd59bdd25c190220c`, `subsdk0=3ab92c3444d4ece2f52417b5d8ee86eb`, `sdk=95832210b36121e88b4f9b7b66239dad` — reuses the `v589824` shader tables (`shader_versions v589824 v786432`; full split verified row-for-row identical across all 36,366 shaders).
- `v589824` (1.5.2): `main=e0ccc6bb309ebb8d80976a2b5d419a00`, `subsdk0=3ab92c3444d4ece2f52417b5d8ee86eb`, `sdk=95832210b36121e88b4f9b7b66239dad` — `.nup` built on-device via import/Prepare from base + 1.5.2 dumps; 36,366 shaders (37,558 SPIR-V modules, 157.7 MB), `shader_files.tsv` (2 of 18,485 RomFS files; full split 5m 10.2s vs. targeted 33.0s, byte-for-byte identical tables).

## Open

- **Default audio pacing (`PN_AUDIO_FOLLOW=1`):** Under the default 1 % audio-follow resampler, audio runs ahead during cutscenes and slows after frame drops (in an earlier 34.3 min Turnip `27.0.0-R2` soak, `the sound follows the game's pace` fired 407 times, up to `307 ms` ahead at `tempo 0.990`). Setting `PN_AUDIO_FOLLOW=0` fixes it on both OnePlus 13R and AYN Thor; a per-game `audio_follow` profile key is planned as a separate follow-up PR.
- **Retire `ikb_appear_delay 25`:** remove once the host models the inline keyboard's appear states by default (#2440) and Monster Hunter Stories 2 names a character without it.
- Not tested on Qualcomm `512.800+` drivers or builds other than `v589824` (`1.5.2`) and `v786432` (`1.6.1`).

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
