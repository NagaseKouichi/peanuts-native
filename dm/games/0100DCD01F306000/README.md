# Mina the Hollower (`0100DCD01F306000`)

<!-- PEANUTS: Peanuts-only profile (Banana Native has none for this title) -->

Yacht Club Games' *Mina the Hollower* (Yacht Club's own engine, SDK `21.4.3`, NVN).

## Status

Provisional (2026-11-30). PC-split through the YCD reader and packed on the PC from the base game 1.0.0: both modules rewritten, all 110 shaders translated and valid for `spirv-val`. Played on the AYN Thor (Turnip 27.0.0-R2): title intro, profile select, the opening story, then the ship prologue in play (walking, dialog, the pause menu) at 59 fps; audio 48 kHz with 2 underruns at start only; a relaunch reads its pipeline cache warm. On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

## Frame rate

The game runs fixed steps of 1/60 s by real elapsed time, at most 2 a rendered frame. So game speed holds from 30 to 60 fps, 20 runs at about 2/3 speed, and above 60 it adds no steps. The profile paces the display and offers caps from 30 to 60 fps, 60 by default.

Measured on the AYN Thor (Snapdragon 8 Gen 2), Android 13, Turnip 27.0.0-R2, 2026-11-30, with the letter that scrolls by itself after a new profile. Rendered fps: 20.0 at 20, 29.9 at 30, 59.3 at 60; a 90 cap held 59.3 (the game paces 60). At 30 and 60 the letter was at the same place after 10 s and 20 s. At 20 it was a paragraph behind, so 20 is not offered (`fps_limit_min 30`). 40 and 45 were not run.

## Builds

| Version | Display | `main` | `sdk` |
|---|---|---|---|
| `v0` | `1.0.0` | `2661a8d303a1964c6596c7ade012cef0` | `cb82ed52216313df5626154efb64d45f` |

## Shaders

The RomFS is 107 files, all Yacht Club YCD containers (`.pak.yc`, `.sndbnk.yc`, `.cmap.yc`; uncompressed). The shaders are the 114 `shaders/*.vert.bin` / `*.frag.bin` members of `shaders.pak.yc` (2,726,368 bytes), each a control section and a code area with no BNSH or GLSLC wrapper; 4 are byte-identical copies, so 110 unique shaders: 93 pixel and 17 vertex. The game's `shaders/shader.db` member names 120 programs, which give the 120 variation pairs in `shader_pairs.tsv` (`shader_split.py` `ycd_shaders`, `dm/gfx/tools/ycd.py`; [reference](../../../peanuts-docs/reference/shaders.md#shader-members-of-yacht-club-games-ycd-containers)). No other file holds a shader. `main` imports only `nvnBootstrapLoader` from NVN (no `glslcCompile`), so the game does not compile at run time. The Vulkan library is 0.2 MB.

## Memory

The NPDM declares 32 MB of system resource and `main` never sets a heap: the game takes its memory as address regions. `nninitStartup` calls `StandardAllocator::Initialize(nullptr, 16 GB)` (`main+0x870288`), and in `nnMain` the game's own allocator takes two more regions of 4 GB with `nn::os::AllocateAddressRegion` (`main+0x6d8b8` → `main+0x108a00`). SDK 21 keeps the SDK's 1 GB node area, since the `sdk` node-area cut does not match this SDK ([An SDK 21 Switch 2 game with a 4.5 GB alias region](../../../peanuts-docs/reference/memory.md#an-sdk-21-switch-2-game-with-a-45-gb-alias-region)). The survey's 4.375 GB alias region therefore failed twice on the Thor. First, the host's cap of 4.06 GB (which assumes a 62 MB node area) left `CentralHeap::Init` no room, and the game aborted in `nninitStartup` at `sdk+0x141b9c`. With 20 GB, the game hit a null + 8 at `main+0xddc9c` when its 4 GB region failed. The profile now has a 32 GB alias region (`mem_alias 0x800000000`, `mem_reserve 0x828000000`). The regions end at +25.3 GB, the game gets its own 16 GB with no cap, and the application pool (3.21 GB) bounds what is mapped: 1.5 GB in the prologue.

## Open

- SDK 21: NVN object sizes and service layouts are newer than any profile checked here (closest: Rhythm Heaven Groove 21.4.0, Trails in the Sky 1st/2nd 21.4.4, Silver Pines 21.4.7).
- `imports nn::ro` with no NRO in the RomFS.
- Not tested: saves across a relaunch (`saveData.yc` is written), play past the ship prologue, Qualcomm's system driver, a 10-minute session.
