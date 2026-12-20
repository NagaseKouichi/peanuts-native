# MotoGP 25

<!-- PEANUTS: profile from Android device runs; the BC alias fix is in #824. -->

## Status

On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. The 12 GB run that Open asks for is still welcome. <!-- PEANUTS: on the 0.1.10 release list -->

Played on Android with the Vulkan host; wearpack and bike numbers render normally in customization, Grand Prix (factory team and custom rider), career and on track. A 16.6-minute run reached frame 28,846 with 28,246 frames presented, no crash, and was left running in the background. Career reached Moto 2. The original wearpack noise was gone after the host fix in #824.

## Tested on

- Samsung Galaxy S23 (SM-S911B), Snapdragon 8 Gen 2 / Adreno 740, **8 GB RAM**, Android 16 (SDK 36). This is below the README's 12 GB recommendation; the runs still reached the frame loop and played normally.
- PurpleVK 26.3.0-devel (`git-62ac221a33`), Vulkan 1.4.359, custom driver selected through `DM_VK_DRIVER` (`Turnip_Adreno_Driver_T30_Mr_Purple_666_`). No run on Qualcomm's system driver was made, so whether the game needs this driver on 8 GB is open.
- App `0.1-bringup`, host commit `1cc826d` (the fix in #824), profile `01006C7021024000`, shader chain `f36b2a1bcf19`.
- Named runs: `wearpack-review-20261126-212148` (pre-review host), `motogp25-pr824-verify-20261127-005555` (reworked host), `01006C7021024000-20261127-163901` (16.6 minutes). Their logs and digests are attached to #841 and reported in #824.

## Builds

- Base game `v262144`, version 1.0.4, main build ID `499A85D046C70186`; SDK nnSdk 18.3.1.
- The profile lists only this build; no update or DLC build was tested.

<!-- PEANUTS begin: Android -->
## Frame rate

The 16.6-minute run used the launcher's 30 fps setting; the profile has no frame-rate cap row, so the game keeps its own pacing. That run held a median 30 fps (minimum 6.5, maximum 32), frame time p50 33.26 ms, p95 34.89 ms, worst 829.6 ms, with 2,160 frames over 100 ms. The shorter reworked-host run had a median 29.9 fps and p50 33.36 ms. Game speed was not measured against a wall clock (10 game seconds should take 10 s), so no game-speed number is claimed and no other cap is offered. Memory peaked at 2,639 MiB (GPU 2,071 MiB), but that run was on 8 GB and is not Tier B evidence.

<!-- PEANUTS: the measurements above are from the named runs in Tested on; nothing here is a release-list claim. -->

## Fast Prepare

`shader_files.tsv` has only its header: every shader source in `shader_map.tsv` is a decoded Unreal archive under `/ue_shaders/`, which the split reads on every run, so no RomFS file holds a shader to list. The file is generated, not hand-written. A full split with `DM_SPLIT_FILES` (J=1, all 95 RomFS files read) took 196 s; a targeted split with `DM_SPLIT_TARGETED=1` took 14 s and produced the four tables byte for byte (`shader_map.tsv` differs only in its header). The earlier 73 s figure came from an incomplete run (J=8, five large paks failed with `Cannot allocate memory`) and is not the full-split time.

<!-- PEANUTS end -->

## Found on this game

On Android with the Vulkan host, the player's wearpack showed noisy pixels in customization and gameplay. After the host's block-compressed alias ordering was corrected, the same modes rendered normally. Fixed by the general [BC alias writes visible to later draws (Android)](../../../peanuts-docs/reference/rendering.md#bc-alias-writes-visible-to-later-draws-android) (#824).

## Open

- One phone and one custom driver only; the system driver, a phone with 12 GB or more, other builds and other games on this branch were not checked.
- Whether the game requires this driver on 8 GB is unknown; no system-driver run was made.
- Tier B evidence (a 12 GB+ run) is not recorded yet; the game is on the release list from 0.1.10. Tier B needs an Adreno phone with 12 GB or more, 10 minutes on a named Turnip build with its log, game speed at each cap, and the memory peak. This run had a log and memory peak but only 8 GB, and game speed was not measured. <!-- PEANUTS: on the 0.1.10 release list -->
