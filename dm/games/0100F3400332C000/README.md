<!-- PEANUTS: Xenoblade Chronicles 2 (Japan), update 3.0.1 -->
# Xenoblade Chronicles 2 (Japan)

## Status

The base and update import as one `.nup`. Add-on content and later chapters remain untested.

### Native frame rate

This profile uses the shared host's bounded time-step and integer interval operations. Its Android thread tuning is enabled only for the reviewed Y700 Gen 5 model and matching main Build ID.

The Android game settings offer Game owned and the 30 and 60 FPS caps. These are the rates checked against the same in-game movement sample. The profile defaults to 30 FPS. The 60 FPS mode uses the same build-checked timing plan as Xenoblade Chronicles X. It adjusts simulation and UI time to the measured frame time and scales the camera, particles, renderer animation, hair and cloth. The host limits presents to 30 FPS when the game's event flag is set. Cloth movement is capped at the original 30 FPS step, including at 20 FPS. Damping interpolates between the exact retention values at 30, 60 and 120 FPS.

On the Y700 Gen 5 with Purple Turnip T30 and frame generation off, the 30 FPS setting held 30.0 FPS once the Chapter 1 Argentum save had loaded. With Use fast cores enabled, the 60 FPS setting reached 59.8 to 60.1 FPS in individual five-second windows. Other windows during movement and camera turns dropped to the high 40s and 50s. The same 2.1-second stick sweep from the same save changed the quest marker distance from 63 to 60 at both settings. The title and load sequence reached 30.0 FPS during the event cap with 60 FPS selected. The December 13 runs below cover the first battle and its following cutscene.

The Y700 test installation uses the docked picture at 1x scale and reports the whole graphics frame to Android ADPF using `DM_VK_ADPF_SPAN=100`. A warmed stationary sample with this setting held 59.3 to 60.0 FPS for four consecutive five-second windows. A second route with movement and camera turns had five-second samples down to 46.3 FPS. The tests at 0.75x scale and in handheld mode did not improve performance. The ADPF override is local to the test app.

### Y700 Gen 5 movement and camera performance

The first port sweep with per-frame tracing averaged 42.2 FPS over 25 seconds. Late frames spent a median 5.8 ms on the GPU, with a median 0.24 ms in NVN submit and present. The slowest frames were waiting on a game condition variable signalled by the guest main thread. Warm pipeline creation and display acquire waits were absent in the ordinary late samples.

Following [Taiko Risshiden V DX](../0100346017304000/README.md#frame-rate), the profile now zeros the engine's wait threshold while the active sync divisor is one, so Android's existing limiter owns the pacing at 60. A near-zero threshold prototype averaged 49.5 FPS on the same route. The 30 FPS mode and game-flagged events still use the previous engine threshold. Shorter job polling underperformed in a diagnostic run and was dropped.

On the Y700 Gen 5 (TB323FU), **Use fast cores** assigns the guest main thread and Vulkan replay one large core each when two large cores are available. The encoder and other guest workers keep their existing placement. In paired traced runs with the same reported CPU caps, the original thread placement averaged 42.3 FPS and separate cores averaged 51.1 FPS. Frame time p90 fell from 26.6 to 22.0 ms and GPU time remained about 5.8 ms at the median. During the session the device exposed CPU frequency ceilings of 1.997/2.880 GHz, below its earlier 3.513/4.512 GHz ceilings.

Before the handoff notification change, the test APK measured 59.6 FPS at rest and 47.9 to 52.8 FPS in the port movement and camera windows with per-frame tracing off. The logs confirmed frame generation was off and 30 FPS took over during startup with 60 FPS selected. The separate 30 FPS run measured 29.8 to 30.1 FPS during the short movement check after the initial port load.

#### Main-thread handoff

CPU sampling during the port route attributed about 41% of the sampled main-thread cycles to stacks containing `pthread_cond_signal`. An off-CPU sample in the port found the same-core handoff polling in stacks containing `nanosleep`. The guest scheduler must still wait for the higher-priority peer it made runnable. On the Y700 Gen 5, the reviewed profile now enables `DM_MAIN_HANDOFF_NOTIFY`, so the active peer directly notifies the blocked main thread when it leaves its handoff or exits. The waiter rechecks the original runnable and priority predicates under the same lock. A timed recheck covers state changes outside those notifications.

The native 60 FPS comparison used the same save, scripted route and 1.997/2.880 GHz CPU ceilings throughout, with Purple Turnip T30 and frame generation off. The order was polling, notification, notification, polling. Counting frames over complete one-second report intervals inside the approximately 25-second route gave:

| Main-thread handoff | First route average | Reverse-order route average |
| --- | ---: | ---: |
| 50 µs polling | 41.54 FPS | 42.43 FPS |
| Peer notification | 58.96 FPS | 59.96 FPS |

The notification runs had one-second samples of 53.7 to 61.0 and 59.0 to 61.0 FPS. The timing and synchronization tests also passed with notifications enabled, including stop/resume during a handoff. The installed APK with the profile default enabled repeated the same route at 60.00 FPS over 25.1 seconds, with all one-second windows at 59.0 to 61.0 FPS.

The patch sites and animation corrections were cross-checked against [xc2-recomp's 3.0.1 timing patches](https://github.com/AksharDP/xc2-recomp/blob/fbebec796097f730eb723e81030259179cbab4ef/recomp/patches-v301.txt). All 13 original timing-site fingerprints matched the Japanese 3.0.1 module. Peanuts validates the Build ID and the original words it replaces before it installs the plan. See [the xc2-recomp MIT license](LICENSE.xc2-recomp).

### Retest on dev

The 2026-12-01 test build (`fdd7ca242178`) combined the two PRs on `dev`. Frame generation was off (`DM_LSFG=0`). Each driver started with empty Vulkan pipeline and shader parts caches. At the first Chapter 1 Argentum checkpoint, a scripted route combined walking and camera turns for about 25 seconds. The system driver still stretched Rex's geometry. Turnip T30 showed no stretching on the route.

| Driver and cap | Native FPS in five-second windows | Median frame time | Slowest captured frame |
| --- | ---: | ---: | ---: |
| Turnip T30, 30 FPS | 29.8 to 30.2 | 33.34 ms | 33.83 ms |
| Turnip T30, 60 FPS | 59.8 to 60.0 | 16.67 ms | 21.54 ms |
| Qualcomm 842.31, 60 FPS | 54.7 to 57.7 | 16.66 ms | 73.02 ms |

Each row uses four 112-frame captures for frame times. A 2.1-second forward input on Turnip moved the objective marker from 63 to 48 at 60 FPS and from 62 to 49 at 30 FPS after returning to nearly the same spot. This checks local movement only. The [retest report](https://github.com/igawa6/peanuts-native/pull/967#issuecomment-7299255232) includes the Turnip log and both `vk_pipelines.keys` files (550 keys on Qualcomm and 444 on Turnip).

#### Game clock at 30 and 60 FPS

On Turnip T30 with frame generation off, Rex stood at the first Argentum checkpoint. The game's day/night clock was read from four rendered frames roughly ten real seconds apart at each cap.

| Cap | In-game clock at 0, 10, 20 and 30 s | Real elapsed time | Native frames per second |
| --- | --- | ---: | ---: |
| 30 FPS | 13:30, 13:40, 13:50, 14:00 | 29.997 s | 29.97 |
| 60 FPS | 15:36, 15:46, 15:56, 16:06 | 29.999 s | 60.10 |

The clock advanced one game minute per real second at both caps, within the game's one-minute display resolution. This covers the port's idle day/night clock. Later gameplay timing is still open.

#### Turnip 27.0.0-R2 on the Y700 Gen 5

On 2026-12-13, a test APK built from `dev` at `1dddd5214150` with this Japan 3.0.1 profile ran the same Argentum save at each cap. The driver was StevenMXZ's standard Turnip 27.0.0-R2 (Mesa `2648b2059f`). Frame generation was off and Use fast cores was on. The launch logs confirm the cap for each run. A live `fps 60` command in the 30 FPS run was refused, so the 60 FPS measurements use a separate launch.

| Cap | Game clock at 0, 10, 20 and 30 s | Elapsed | Native FPS | Frame time p50 / p95 / max |
| --- | --- | ---: | ---: | ---: |
| 30 FPS | 12:28, 12:38, 12:48, 12:58 | 30.003 s | 29.96 | 33.34 / 33.52 / 33.72 ms |
| 60 FPS | 12:33, 12:43, 12:53, 13:03 | 30.003 s | 59.89 | 16.67 / 16.97 / 20.26 ms |

Rex stood still at the first checkpoint. FPS uses the frame numbers of the first and last game screenshots and elapsed time between the midpoints of the two ADB requests. Frame times use three 112-frame captures per cap. Both runs advanced the day/night clock by 30 game minutes in 30 real seconds. See Open for the display issue on this driver.

## Tested on

Lenovo Legion Y700 Gen 5 (TB323FU, Snapdragon 8 Elite Gen 5, Adreno 840, 16 GB RAM, Android 16), 2026-11-27. Android reported 15,606,732 KiB usable RAM. The original gameplay measurements used an earlier development APK. The December 1 retest used the same tablet, now with the rebased profiles and host.

- **Qualcomm system driver 842.31:** Started a new game in Simplified Chinese on Normal, played through the King Crustip fight, reached Argentum in Chapter One, and created a manual save. Typical five-second log samples in the title and field were about 30 fps. Rex's model showed streaks before drawing his weapon and stretched across the screen in Argentum. The first run also saw three rejected pre-rasterization pipeline libraries and continued using whole pipelines.
- **MrPurple Turnip T30 (PurpleVK 26.3.0-devel, driver ID 18):** Restarted and loaded the Argentum save, then walked and rotated the camera in the same area. The observed character streaks were absent and recent five-second log samples were about 30 fps. The main Build ID in the Android log matches the profile.

### December 13, 2026: Chapter One at the 60 FPS setting

On the same Y700 Gen 5, each run started a new game on Normal, defeated King Crustip, played the following cutscene and reached the Argentum docks. Frame generation was off. The game profile sets a 30 FPS limit when the event flag is active. Both logs show eight consecutive five-second windows at that limit after the battle, then a return to the 60 FPS limit.

| Driver | Play time after difficulty selection | Battle FPS (17 windows each) | Cutscene frames at the 30 FPS limit | First report back at the 60 FPS limit | Peak total PSS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Turnip 27.0.0-R2 | 10 min 3 s | 59.7 to 60.2 | 13018 to 14071 | 14244 | 3,989,311 KiB |
| Qualcomm 842.31 | 10 min 12 s | 59.8 to 60.2 | 9671 to 10721 | 10870 | 3,434,084 KiB |

The median battle rate was 60.0 FPS on both drivers. The port routes differed. Turnip ran at 59.5 to 60.2 FPS from arrival through the market, with a drop to 23.0 FPS during fast travel. Qualcomm ran at 15.9 to 26.5 FPS at the docks, with a median of 21.5 FPS.

Android's `dumpsys meminfo` sampled total PSS for the game process about every five seconds. Turnip peaked after fast travel back to the docks and Qualcomm peaked beside the cargo sacks there. The profile's memory layout held both runs without an allocation failure or a crash. Total PSS includes host and driver memory and cannot be compared directly with the guest application pool.

## Builds

Base title ID `0100F3400332C000`, update title ID `0100F3400332C800`, update 3.0.1 (`v1048576`). The module Build IDs are in [game.tsv](game.tsv).

The survey found NVN in SDK 3.5.0, with `main`, `subsdk0` (NintendoSDK_movie) and `sdk`. The NPDM declares no system resource. The game uses the same memory profile and Monolith archive family as [the other regional release](../0100E95004038000/README.md). The SDK and movie module Build IDs match that release; the `main` Build ID is different.

### Shaders

The base and update split produced 12,738 keys: 4,089 vertex, 8,633 pixel, three geometry, and 13 compute. Six keys came from `main`. The split also found 9,512 vertex/pixel variation pairs. The tables were generated without add-on content.

Fast Prepare uses [shader_files.tsv](shader_files.tsv). On Windows, using the same local Japan 3.0.1 dump and eight split workers, the full split took 91.09 s and the targeted split took 56.67 s. The targeted scan read one of 28,181 RomFS files. The map, compute facts, shader pairs and pipeline pairs were byte-for-byte identical between the two splits and the committed profile.


## Open

- On Qualcomm 842.31, Rex's geometry stretched into streaks before drawing his weapon and at Argentum. The November run logged `[RED] vk: graphics pipeline library (pre-rasterization): -13; the whole pipeline is made instead` three times. On December 13 the streaks were already visible in the first battle (frame 3633). The same message appeared once, much later at the docks, between pace reports for frames 17214 and 17311. The cause remains unknown.
- On the Y700 Gen 5's Adreno 840, the standard Turnip 27.0.0-R2 package (labelled A7xx) showed dense stripes in the Android display capture while the host's pre-scaling screenshots were legible. The clock readings above come from the host screenshots. The Gen8 V39 package from the same release gave a clear Android capture at the port in a separate short check.
- Display pacing is marked experimental (`fps_limit_present 1`). The 20, 40, 45, 90 and 120 FPS caps are disabled in the cap menu until their frame times and game speed are verified.
- The final APK was retested at the port with notifications enabled and frame generation off. The 45 cap produced about 45 FPS and the 90 cap about 90 FPS. The 120 cap used the 120 Hz display mode and produced roughly 88 to 91 FPS before the reported CPU ceilings fell to 0.998/1.747 GHz. Subsequent samples were about 74 to 78 FPS. Returning to the 60 cap restored about 60 FPS at the lower ceilings.
- The 60 FPS checks cover the opening battle, its cutscene and Argentum. Later chapters and DLC remain untested.
