<!-- PEANUTS: new profile (not in Banana Native), added 2026-12-14 -->
# Contra: Operation Galuga (`0100CF401A98E000`)

Update v131072 (the NACP's display version is 1.0.2); the base game was not brought up. Unity 2021.3.29f1 **IL2CPP**, **NVN**, FMOD, SDK 16.2.4. The ExeFS holds `main`, `subsdk0` and `sdk`, all three imported by `main`. The profile started from the NSP script's provisional one, whose survey ran on Linux, so the heap check did not run and the memory keys are still the survey's guess ([Memory](#memory)).

## Status

Started from the provisional profile, then split, packed and played on the phone. No engine change, no memory write, no rewriter patch: the game needs its profile and nothing else.

- **Plays on Android** (OPPO OPD2409, Adreno 830, Android 17, Turnip "Gen8 V39-patched" — `turnip Mesa driver (Mesa 27.0.0-devel (git-2648b2059f)), driver ID 18`; Qualcomm's driver not run; 2026-12-14): the title screen, the mission select, six missions of play with the second character unlocked, and the in-engine cutscenes between them. Build ID from the log: `PN_BUILD_ID=5ECFB8F85105FE3C156D0254F91DAE23…`. The firmware's shared font is read (Standard, 2.0 MB BFTTF). No crash, no `[RED]` line, no missing shader, about 8.5 minutes over two runs.
- **Frame rate**, display pacing with the cap taken from the launcher (`present_interval display`, `fps_limit 60`, `fps_limit_max 120`, `fps_limit_min 30`), every cap offered as experimental (`fps_limit_present 1`):
  - **120 cap:** frame time p50 **8.33 ms**, p95 8.36–8.44 ms in gameplay (`[nvn] timing up to frame N`), 118–120 fps in the in-game counter; the panel under it measured 143.98 Hz, so most frames are one refresh and the rest two. The session report of the 502-second run: **99.2 fps average, 1 % low 40.4 fps, 19 stutters, 13.4 W average, 1.83 Wh used, SoC peak 105 °C, footprint up to 2.41 GB**. The average sits below 120 because the run includes the title, the mission loads and the cutscenes ([Open](#open)).
  - **60 cap:** 60.0 fps steady, frame time p50 16.7 ms.
  - **The run behind those numbers** (`log_digest.py`, 523 s): 50,390 frames on screen, 8,166 dropped; frame time p50 8.33 / p95 8.35 in its best 300-frame windows and p50 up to 9.93 / p95 up to 31.96 ms in the cutscenes and mission loads; two frames the game's own threads held for 200 ms or more while the GPU was idle (a mission load); the phone reported heat-throttle steps three times, which the frame rate follows down at the end of the run.
  - **90 cap:** not run as a cap. 90.1 fps was seen while the phone's own frame-rate picker had moved the window to a 90 Hz display mode ([Open](#open)).
  - **30 cap:** not run.
  - **Game speed per cap was not measured** (no idle animation or clock compared across caps), which is why every cap is experimental.
- **Open: a cutscene fell to 90 fps on the phone.** Android's frame-rate picker moved the window from the 144 Hz mode the launcher's request had put it on to a 90 Hz one during cutscenes and left it there for 30 to 45 seconds at a time, and the 120 fps pace followed it to 90.1 fps. The session report records the display's rate beside the frame rate (`display_hz` 90.0 exactly where `fps` is 90.1). The game's own resolution is a 144 Hz mode, and 144 / 120 is not a whole number, so Android's 90 Hz is a seamless fit for it. The launcher side handles this (the window's rate is declared with `Surface.setFrameRate`, a mode of the cap's own rate is requested first, and the request is made again when the panel leaves it); that is an app change, not a profile one.
- Not done: Qualcomm's driver, the 30 cap, the prewarm seed, the smoke route, the memory keys' measurement ([Open](#open)).

## Tested on

| Device | Driver | Result |
|---|---|---|
| OPPO OPD2409 (Adreno 830), Android 17 | Turnip "Gen8 V39-patched", `Mesa 27.0.0-devel (git-2648b2059f)`, driver ID 18 | boots; title, mission select and missions played, 120 cap 118–120 fps, no crash, picture right |
| OPPO OPD2409 (Adreno 830), Android 17 | the same | 8 minutes, 120 cap, 99.2 fps average over the run, 1 % low 40.4, no crash, picture right; a cutscene held 90.1 fps while the panel was in its 90 Hz mode (open) |
| OPPO OPD2409 (Adreno 830), Android 17 | Qualcomm's driver | not run |

## Builds

| Build | Display version | `main` | `subsdk0` | `sdk` |
|---|---|---|---|---|
| v131072 (package) | 1.0.2 | `5ecfb8f8…` | `091bc184…` | `12f16103…` |

The base game alone (v0) is not listed: its build IDs were not surveyed.

## Files and shaders

- RomFS is 6.7 GB over 338 files under `Data/`: Unity asset bundles, a `resources.resource` stream and FMOD banks. The player's managed metadata is `Data/Managed/Metadata/global-metadata.dat`.
- The split reads the bundles and finds **2,544 stage shaders** (1,216 pixel, 1,212 vertex, 116 compute; 2,533 in `Data/`, 11 in `main`), with 1,215 vertex–pixel variation pairs and 116 compute answers. Every one translates for Vulkan (2,544 of 2,544, 3,139 modules) and the tested route draws with no missing shader.
- Fast Prepare: `shader_files.tsv` comes from one full split with `DM_SPLIT_FILES` — **5 of the 338 files** hold every shader. Full split **1 m 49 s**, targeted split **5.7 s**; the four tables are byte for byte the same (`targeted split: its tables are the profile's, byte for byte`).

## Memory

- The NPDM declares 16 MB of system resource, which selects virtual address memory, and a 39-bit address space. `main` sets a 5 GB block with a large alias region, so `mem_reserve 0x140000000` and `mem_alias 0x118000000` are the survey's guess and are **not measured**.
- The two phone runs mapped 2.10 GB and 2.44 GB at their heaviest (`[nvn] on-screen … footprint`; the second run's readings are 1183 / 2263 / 2444 MiB at their lowest, median and highest, GPU memory up to 1289 MiB) and neither ran out: no allocation failure, no low-memory kill. That says the guess is large enough for these runs, not that it is the game's own figure.

## Open

- **Qualcomm's driver** was not run: no second driver's log goes with this profile.
- **The 30 cap** was not run, and **game speed per cap** was not measured (a 3-second walk at 30 and at 60 has not been compared). Every cap is therefore experimental (`fps_limit_present 1`).
- **The cutscene's 90 fps** ([Status](#status)) needs the launcher change above; on a build without it the panel's 90 Hz mode holds the pace down for the length of the cutscene.
- **The memory keys** are the survey's guess (`mem_reserve`, `mem_alias`): the heap check has not run, and 2.41 GB is what the runs mapped, not what the game asks for.
- **The smoke route** is not written: the runs were not recorded with `DM_KEYS`, and their full logs go with this pull request for the maintainers to write `smoke.tsv` from (CONTRIBUTING.md, "The smoke route").
- **The prewarm seed** is not attached: no `.keys` file was pulled from the device.
