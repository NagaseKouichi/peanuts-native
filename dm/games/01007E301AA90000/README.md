# Professor Layton and the New World of Steam (`01007E301AA90000`)

Update 1.0.1 (v65536) over the base game (v0), SDK 21.4.2. LEVEL5, Unreal Engine 5.8.1 (`SDK MW+EpicGames+UnrealEngine-5_8_1` in `main`; project `L5LT_UE`, `SF_GLSL_SWITCH` shaders), NVN, CRIWARE movies. Modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`; five NROs loaded through `nn::ro`. No add-on content. The NPDM declares a 39-bit address space and 20 MB of system resource.

## Status

Plays on an AYN Thor from a new save: language and button setup, the logos and movies, the title (Ver. 1.0.1), New Game with a save name (the game's software keyboard goes to the launcher's input box), a save slot, the in-engine opening and Chapter 1's first auto-save; a relaunch keeps the setup and offers Continue. Not yet played past the opening. Input reaches the game from the controller (raw controller events; Android key events alone do not).

## Tested on

- AYN Thor (Snapdragon 8 Gen 2, Adreno 740, 16 GB, Android 13), Turnip 27.0.0-R2 (Mesa git-2648b2059f): first launch prepared 1,792 programs in 47.6 s, a later one read them from the cache; the opening at 59.1 to 59.3 fps (present interval 1), GPU busy p50 / p90 7.1 / 12.6 ms, p99 frame 20 ms, footprint 2.6 GB; audio at 48 kHz with no underrun; no crash in about ten minutes over two launches. Qualcomm's own driver not run.

What it took (each keyed on the game's code or data, none on its title):

- `nninitStartup` hands `nn::os::SetMemoryAllocatorForThreadLocal` a pair (`main+0x21c520` / `+0x21c550`) that calls FMallocBinned3's own allocate and free on the object whose constructor the rewriter cuts; the SDK calls it at once (it read the never-built pools: a null read at `main+0x92214`). The rewriter names that pair (`ue_malloc.py` `tls_pair`, fixups `UE_TLS_ALLOC` / `UE_TLS_FREE`) and the host gives the SDK its zone's pair for it alone (`hle_uemalloc.c`).
- Unreal Engine 5.8.1's FMallocBinned3 constructor is what sets `GMalloc` (`main+0x8ef70`) and its fixed-location pointer (`+0x8ef80`); with the call cut, `FMemory` found `GMalloc` null on the game thread (`main+0x1b2fb0`). The rewriter names both (`ue_malloc.py` `self_stores`, fixups `UE_MALLOC_SELF` / `UE_MALLOC_SELF_PTR`) and the host makes the stores at the allocator gate.
- `nn::fs::GetCacheStorageMax` is taken over (`hle_fs.c`) with the values of the game's control data the `.nup` carries (`nup_image.h` `nup_meta_record`): index max 1, 0x500000 bytes.
- Six other Unreal mains (RAIN CODE, No More Heroes 3, Europa, One Piece Odyssey, Captain Tsubasa: Rise of New Champions, OCTOPATH TRAVELER 0) get none of the three: their thread-local allocator pair passes through and their `GMalloc` comes from `GCreateMalloc`; on the Thor RAIN CODE and No More Heroes 3 log the pass-through and no `GMalloc` store, and Hollow Knight (Unity) the pass-through.
- Without the allocator cut (a local test build only), FMallocBinned3 builds its pools inside the 64 GB alias region the NPDM's 39-bit address space gives (33 to 34 GB mapped).

## Builds

| Version | `main` | `subsdk0` | `sdk` |
|---|---|---|---|
| 1.0.1 (v65536) | `cfeb7d84b13a6ab5c49ad4eb4ab2ce3a` | `070207ee2e345e1d67a6dcb30aacd4d9` | `a54aeb48bc09ad696a3eca7e7da37105` |

1.0.1 is the profile's package build. The base game alone is not listed.

## Files and shaders

- `L5LT_UE/Content/Paks/`: `L5LT_UE-Switch.utoc` / `.ucas` (9.2 GB) and `global.utoc` / `.ucas`, the IoStore containers; `L5LT_UE-Switch.pak` (1.1 GB, 2,714 files: configs, Lua, fonts, movies, `GlobalShaderCache-SP_GLSL_SWITCH.bin`) is a version 12 pak.
- 12,173 shaders (compute 2,839, geometry 2, pixel 7,540, vertex 1,792): 12,160 from the two IoStore shader libraries (9,019 and 3,279 entries, Oodle in 2,701 and its global groups) and 13 in the NROs; 1,792 variation pairs. The PC split decodes the Oodle groups with the unoodle worker (`pc_build.tsv`); not yet compared with the game's own decoder on a phone.
- Three Unreal Engine 5.8.1 layouts the tools did not read before, each now read by its layout (no title check): the pak's version 12 footer is version 11's, and its directory index stores file names in UTF-8 with no NUL (`uepak.py` `R.u8str`); the IoStore shader libraries keep 8-byte shader map and shader hashes where 5.6 keeps 20-byte ones (`uepak.py` `io_library_tables`, `IO_LIBRARY_HASH_WIDTHS`); each decoded shader is LSLG's body (code area, 0x880-byte control section) behind Unreal's parameter bindings, with no `LSLG` front (`uepak.py` `nvn_record`; the stage is the code's own, checked against the archive's frequency).
- Targeted split (`DM_SPLIT_TARGETED=1`, the PC builder's route): 2 of 24 RomFS files read. Fresh on the PC (x86-64 Linux, unoodle worker, each with its own empty decode folder): full split 16.6 s, targeted 4.6 s; both give the profile's four tables byte for byte and the same split package (6 files, by SHA-256). The IoStore reader reads only the library and shader group chunks, which is why the full split is already short.
- The pack: 18,489 Vulkan modules, every one valid for `spirv-val --target-env vulkan1.3`, a 231.7 MB library, 441.9 MiB in 182 s on the PC from nothing; 95 s again with the library kept.

## Memory

The survey's Unreal layout (`mem_reserve 0x1028000000`, `mem_alias 0x1000000000`), as FANTASY LIFE i's (LEVEL5, Unreal Engine) and Minecraft Dungeons II's (5.6.1), with the NPDM's `address_space 39`, which gives the Switch's 64 GB alias region. On the Thor the region was reserved (`[mem] address region 62.00 GB at alias +1.00 GB`); see Status for what runs on it.

## Frame rate

Time-based, so display pacing (method A, [FPS-METHODS.md](../../../peanuts-docs/development/FPS-METHODS.md)): `present_interval display`, a default cap of 30, 60 offered, `fps_limit_max 120`. `L5LT_UE/Config/DefaultEngine.ini` has `bUseFixedFrameRate=False`, and the Switch's device profile `t.MaxFPS=30` (the base Switch profile `rhi.syncinterval=2`): the Switch build runs at 30. On an AYN Thor (Turnip 27.0.0-R2) the same cutscene from the same save, at a 60 cap (59.2 fps) and a 30 cap (29.9 to 30.0 fps): its first cut came 29.8 s and 29.5 s after its fade-in, the game's own time at both. At 60, 7.7 minutes of the opening chapter: median 59.3 fps, GPU busy p50 / p90 11.1 / 19.6 ms, p99 frame 25.3 ms (worst 67.5 ms), 2,477 of 38,100 frames dropped, footprint peak 2.9 GB, and the CPU at 86 °C, where the run was stopped: 30 is the default for that reason. The panel shows 60 Hz, so 90 and 120 were not measured. FPSLocker Warehouse has no file for this title. Unreal Engine 5.8.1 passes a console variable's name to its constructor in `x2` (`x0` the object, `w1` the flags, `x3` the default, `x4` the help), where `dm/tools/ue_cvar.py` looked for `x1` only; with that form read, `t.MaxFPS` (a float) is at `main+0x9fd7ac0`, `rhi.SyncInterval` at `main+0xa021fb8` and `r.Streaming.PoolSize` at `main+0x9ffa1b0`, for a limiter by name (method C) if one is ever needed. OCTOPATH TRAVELER's `main` gives the same three objects with and without the change.

## Open

- `nvnWindowBuilderGetPresentInterval` is not implemented in the host (`[RED]` once a boot, not fatal).
- Ten minutes of play past the first scene (the run above stopped at 7.7 on heat, its second half on a tutorial page), a prewarm seed (124 pipeline keys from the first run: a cold start prepared 1,792 programs in 43.8 s and made the 124 ahead on four threads; not in the repository).

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK); the owner waived the ten-minute run (7.7 minutes observed, no crash). <!-- PEANUTS: on the 0.2.0 release list -->
