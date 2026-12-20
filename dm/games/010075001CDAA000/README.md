# Tools Up! Ultimate Edition

## Status

Party Mode loads timed House and Garden Party stages on Turnip. In one process the observed timed-stage windows totalled 30:21 across House 1, 5 and 10 and Garden Spring 1-3, excluding startup, menus, unobserved endings and time after input stopped. The windows include normal gaps between scripted inputs. The tested route reached 58% laying carpet in House 1 and 25% painting in House 5, and exercised gates, supply handling and the shovel in Spring. No level clear was recorded. The game's own 60 fps pacing needs no patch.

## Tested on

AYN Thor, isolated Peanuts co-op v8 test app on runtime base `24f42e1b109d`, Turnip 27.0.0-R2. House Level 5 at Game owned measured 669 SurfaceFlinger intervals at 16.668 ms median, 16.673 ms p99, and 16.676 ms maximum while moving and painting. Garden Spring Level 3 sampled 2,333,247 KiB PSS. This is a sample, not the peak.

Desktop full and targeted scans and Android targeted Prepare agree on 21,735 keys. The targeted scan reads 22 of 347 RomFS files. All 26,843 translated Vulkan modules validate for Vulkan 1.3.

A fresh pipeline-cache run on an empty test save opened House 1, moved inside and laid the first carpet patch. The fixed empty-save smoke route separately entered the room and moved past the door. It passed 5,787 game frames by 140.37 seconds from host start. No shader-library miss, Vulkan loss, or host crash was logged on these routes.

## Builds

- 1.0.1 (v65536), main `764a723194bd3e54f485f61ee597248c`.

## Open

- The long playtest was on a warm cache; the separate cold smoke was shorter. The APK includes the submitted game profile but is a combined test build, not the PR head.
- The initial campaign elevator route has not entered a playable stage yet. Opening a level from Party Mode works. No emulator cause for the campaign interaction has been established.
- No Qualcomm, multiplayer, Summer or Fall stage runs, or additional frame-rate presets were tested.
