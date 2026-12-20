<!-- PEANUTS: new profile (not in Banana Native), provisional -->
# Melatonin (`010012301932A000`)

Update `v720896` (the NACP's display version is 231013_2), SDK 14.3.1. Half Asleep's rhythm game on **Unity 2021.3.8f1** (IL2CPP) with FMOD, rendering with **NVN**, 64-bit. Modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`. The update carries the whole game, so the `.nup` holds only the update's package. The closest profile is [Super Mario RPG](../0100BC0018138000/README.md) (Unity 2021.3.15f1, SDK 14.3.1, the same `sdk` and `subsdk0` builds).

## Status

**Provisional.** The profile is the NSP script's provisional one (survey on Linux, so the heap check did not run), with the display version, name and notes filled in by hand, and the alias region of [Memory](#memory).

- **Run 1 (2026-12-06, Turnip, with the survey's 4.375 GiB alias):** boots to the frame loop, the title and the tutorial level, about 3 minutes at 59 to 61 fps (frame time p50 16.9 ms), 0 audio underruns, 0.8 to 1.2 GB footprint; then the crash in [Found on this game](#found-on-this-game).
- **Run 2 (2026-12-06, Turnip, with the 7.375 GiB alias):** from a new game through the tutorial and level 1 to its end, about 6 minutes (376 s), no crash; stopped by hand. 58.8 to 63.4 fps over 25 readings (median 59.1, frame time p50 16.95 ms, p95 19.1 ms, worst 291.5 ms), 0 audio underruns in 188,000 callbacks, footprint 0.72 to 1.25 GB, GPU memory up to 0.94 GB, the phone at thermal status 2.
- **Run 3 (2026-12-06, Turnip, with the 7.375 GiB alias, from a fresh pipeline cache):** from a new game through several levels, 525.6 s, no crash; stopped from the app's sidebar (`[nxlaunch] stopped by the user`). 44.9 to 59.6 fps over 35 readings (median 59.1, frame time p50 16.95 ms, p95 19.3 ms, worst 267.7 ms), 0 audio underruns in 262,000 callbacks, footprint 0.73 to 1.32 GB, GPU memory up to 0.94 GB, thermal status 1 to 2. The beat stays with the picture and the picture has no errors, judged by the player over the whole run. Game speed: 262,000 callbacks of 96 frames at 48 kHz are 524 s of audio against 525.6 s of wall time, so the game runs at real time. The opening screens of the smoke route were recorded with `DM_REC` on this run.
- **System driver: does not run on this phone.** The Adreno 650's own driver is Vulkan 1.1.128 (`0x801f6000`): readiness FAIL (missing Vulkan 1.3, timeline semaphores, dynamic rendering and the texture-table features) and `[RED] vk: device Adreno (TM) 650 is Vulkan 1.1: the replay needs 1.3`, a black screen. A phone whose own driver has Vulkan 1.3 is needed for that run.

## Tested on

- Samsung Galaxy S20 FE: Snapdragon 865 (Adreno 650), 6 GB, Android 13.
- Turnip: PurpleVK 26.3.0-devel (`git-62ac221a33`, driver ID 18), through `DM_VK_DRIVER`. The system driver (Vulkan 1.1.128) is below the app's Vulkan 1.3 requirement, see Status.

## Builds

| Module | Build ID |
|---|---|
| `main` | `d98bd80670184d3c16d36e5862cf277a` |
| `subsdk0` | `75c83c09e25f9a4e60bd960815722e86` |
| `sdk` | `2587a39ac2547a780ec0e4b77e22afab` |

The display version is 231013_2, `v720896`; the profile's `build`, `package` and `shader_versions` rows all say `v720896`.

## Frame rate

Game owned. The host logs `present cap 60 fps not applied`: this `main` has neither a frame step nor an engine frame limit the host writes, so the game keeps its own present interval 1 and presents at 60 fps (run 2: 59.1 fps median, frame time p50 16.95 ms, p95 19.1 ms). The profile offers no cap, so no `fps_*` row. For a rhythm game the console's own 60 fps is the safe choice; run 3 kept the beat with the picture and the game at real time (see Status).

## Shaders

- `shader_split.py` on the PC, from the update's RomFS and `main`: `shaders: 3126 (compute 91, geometry 1, pixel 1519, vertex 1515); sources data 3115, main 11`, no red line. The Shader objects of Unity 2021.3.8f1 read with the existing type trees (`shader_groups /Data/=data`).
- `shader_files.tsv` from a full split with `DM_SPLIT_FILES` (3.0 s): 4 files (`Data/resources.assets`, `Data/sharedassets0.assets` and the two built-in resource files). A targeted split (`DM_SPLIT_TARGETED=1`) reads 4 of the 170 RomFS files in 0.8 s and writes `shader_map.tsv`, `shader_facts.tsv`, `shader_pairs.tsv` and `pso_pairs.tsv` byte for byte as the full split does.
- The Android library: 3,824 modules for the 3,126 shaders, every one valid for `spirv-val --target-env vulkan1.3`, 13.8 MB.

## Memory

- `sys_resource 0x1000000`: the NPDM's 16 MB of system resource. `app_pool 0xCD500000` and `mem_stack 0x10000000` are the survey's guess.
- `mem_reserve 0x200000000`, `mem_alias 0x1d8000000` (8 GiB block, 7.375 GiB alias region), as [STAR OCEAN THE SECOND STORY R](../010065301A2E0000/README.md): `nninitStartup` takes a 3.14 GB address region at alias +0.06 GB (returning to `main+0x61c440`), and Unity's 16 MB blocks fill the alias region above it. Run 2's high-water mark: +5.02 GB of 7.38 GB after 6 minutes, with at most 1.02 GB mapped; it was still climbing by 0.25 GB steps at the end. Run 3's: +6.01 GB after 9 minutes, with about 1.03 GB mapped, still climbing by the same steps. Per [An alias high-water mark near the top is not exhaustion](../../../peanuts-docs/reference/memory.md#an-alias-high-water-mark-near-the-top-is-not-exhaustion), new regions go above the highest one and the holes serve once the top is reached, so this is not yet a fault; a run past the top would show it.

## Found on this game

- **Resolved: a write at NULL + 0xffffe0 after the tutorial** (`SIGSEGV`, `main+0x20807c`, main thread, `ALLOC_DEFAULT_MAIN` in x19 and `x8 = 0x1000000`): Unity's allocator got an empty 16 MB region and wrote its header at its end. The `[mem]` high-water mark had reached +4.25 GB of the survey's 4.375 GiB alias region while 1.0 GB was mapped. The same as [Size-class alignment doubles Unity's regions](../../../peanuts-docs/reference/memory.md#size-class-alignment-doubles-unitys-regions) and STAR OCEAN THE SECOND STORY R; the larger alias region of [Memory](#memory) is the fix: run 2 played past the same point to the end of level 1.

## Open

- A longer run (15 minutes or more): the alias high-water mark reaching the top of 7.38 GB, and the game going on from the holes (with `DM_REGIONS`).
- A run on a Qualcomm system driver with Vulkan 1.3 (another phone).
- Memory beyond run 3 (footprint up to 1.32 GB in 9 minutes): `app_pool` and `mem_stack` are still the survey's guess.
- The smoke route (`smoke.tsv`) was written from run 3's recording and checked against the route rules, but not replayed with `scripts/regress.py` (the harness runs on a Mac).

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
