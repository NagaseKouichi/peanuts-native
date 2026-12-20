# Disco Elysium - The Final Cut (`01006C5015E84000`)

ZA/UM's role-playing game, on Unity 2020.3.12f1 (IL2CPP) for the Switch, SDK 11. 64-bit; modules `main`, `subsdk0` (NintendoSDK_movie) and `sdk`, and one NRO plugin it loads at run time (`Plugins/AmplifyTextureNative.nro`, Amplify Texture's virtual texturing).

Not run on our own devices yet: the runs below are reported runs on an AYN Odin 3, with no log in our hands.

## Status

**Plays on Android** (reported runs, 2026-12-04): a new game from character creation into the game world at 60 fps. Audio and a long play session are not checked yet.

## Tested on

Reported runs on an AYN Odin 3 (Snapdragon 8 Elite, Adreno 830), the update v851968 build below, built on the phone from the base and the update (1 min 45 s):

- Turnip: a new game from character creation into the game world, 60 fps, about 7.5 ms of GPU a frame in the first room, 2.8 GB.
- Qualcomm's driver: the main menu at the game's own 30 fps, 2.5 GB, 2,390 graphics pipelines and none failed.

Not run on our own devices yet, and no log from these runs is in our hands (below tier A until a run with its log is attached).

## Builds

| Version | Module | Build ID |
|---|---|---|
| update v851968 | `main` | `7c463c12553bab2d98dd6d579d60af07` |
| update v851968 | `subsdk0` | `cc5159d2f4b4d255a387f1411abb5807` |
| update v851968 | `sdk` | `5bb30f7980902b19b8babdc891061ef2` |

The base game alone (v0) is not in the profile.

## Files and shaders

- RomFS (update v851968, merged): 2,132 files, 6.67 GiB; Unity's `Data/` (bundles, `data.unity3d`, `sharedassets*`), Amplify Texture's `.vtc2_nx` tiles, and `Plugins/`.
- A split found 6,183 shaders: 3,061 vertex, 3,065 pixel, 56 compute and 1 geometry, from Unity's Shader objects (6,172) and `main` (11, Unity's player), with no `[RED]` line. 3 vertex shaders are paired with a cover of 2 pixel shaders.
- An Android pack: 6,608 SPIR-V modules, every one valid for Vulkan 1.3; the shader library is 25.1 MB.

## Frame rate

The game presents at interval 2 (30 fps). With display pacing and the guest's vsync event at the display's rate (what the launcher does for a profile with `fps_limit_max 120`), its main menu rendered at 120 fps in reported runs (8.3 ms frames) on an AYN Odin 3, 60 at a 60 cap. The profile's default is 60, with every cap from 20 to 120. Unity steps by `Time.deltaTime`; the speed at 120 in play is not measured yet.

## Memory

The game reserves a 3.14 GB address region at alias +0.06 GB (returning to `main+0x385c70`) and places its other blocks after it: the main menu maps up to +4.50 GB.
The first profile's alias region was 4.38 GB (`mem_alias 0x118000000`), sized for an iPhone. Entering the game after character creation ran out of address space there:
a 16 MB block came back null, and the game wrote its footer at null + 16 MB - 32 (`CRASH sig=11 addr=0xffffe0 pc=main+0x8903c8`), with only 2.26 GB of the 3.21 GB
application pool mapped. With a 64 GB alias region (`DM_ALIAS_SIZE=0x1000000000` for a test) it plays on; on Android the region is address space only. The profile gets that size from `address_space 39` (the Switch's own alias region for a 39-bit layout, `dm/host/guest_layout.h`), inferred from this layout, not read from the NPDM.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `address_space 39` | `game.tsv` | the Switch's 64 GB alias region (see Memory); `mem_reserve` / `mem_alias` stay the survey's provisional values |
| `mem_stack 0x10000000`, `app_pool 0xCD500000`, `sys_resource 0x1000000` | `game.tsv` | the survey's guess |
| `modules main subsdk0 sdk` | `game.tsv` | `main` imports from NintendoSDK_movie |
| `shader_groups /Data/=data /Plugins/=plugins /.nrr/=nrr` | `game.tsv` | Unity's data and bundles, and the plugin's NRO |

## Open

- Audio, and memory over a long session.
- Game speed and a 120 fps cap.
- The base game v0.
