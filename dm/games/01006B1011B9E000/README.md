# 80's OVERDRIVE (`01006B1011B9E000`)

Insane Code's retro racing game. Update 1.1.0 (v65536) over the base game. SDK 9.4.1, MonoGame for the Switch (Microsoft.Xna.Framework over NVN), sound through `nn::audio` (XNB sound effects, Opus music). 64-bit; modules `main` and `sdk`.

Not run on our own devices yet: the runs below are reported runs on an AYN Odin 3, with no log in our hands.

## Status

**Plays on Android** in reported runs. On an AYN Odin 3 it boots, passes the profile select and the menus, and plays Career races (one won to the finish) and Time Attack to the high scores screen, at 60 fps on Qualcomm's driver and on Turnip, with the firmware's shared fonts. The pause and race results screens run at 60 fps with the audio renderer change under Found on this game (#1917). Not run on our own devices yet, and no log from these runs is in our hands (below tier A until a run with its log is attached).

## Tested on

Reported runs on an AYN Odin 3: Snapdragon 8 Elite (Adreno 830), 16 GB, Android 15, its 120 Hz panel mode. The update 1.1.0 build below in all runs.

| Driver | What was played | Frame time, 300-frame windows (median of the windows' p50 / p95, slowest frame) | Memory peak |
|---|---|---|---|
| Qualcomm 800.72 (Driver Build 3967b80d3b) | menus, a Career race to the finish, pause (about 265 s) | 16.47 / 16.54 ms, 394.5 ms (a scene load) | 1052 MiB |
| Qualcomm 800.72 | menus, a Time Attack race to the time limit, pause, high scores (about 200 s) | 16.46 / 16.54 ms, 388.3 ms (a scene load) | 1061 MiB |
| Turnip Gen8 V39 (Mesa 27.0.0-devel, driver ID 18) | menus and a race (about 125 s) | 16.47 / 16.56 ms, 382.7 ms (a scene load) | 1019 MiB |

The memory peak is the log's `footprint` figure. The slowest frames are the loads of a race (the game's own threads, about 300 to 390 ms) and of the results screen (first uploads of about 135 MB of textures); racing itself holds 60.7 fps (the 120 Hz panel at every second refresh). The second Qualcomm run and the Turnip run had the audio renderer change of the Open section below; the first did not.

## Builds

| Version | Module | Build ID |
|---|---|---|
| 1.1.0 (v65536) | `main` | `f1abf814bd6c2ef0df4abf688e3f8520` |
| 1.1.0 (v65536) | `sdk` | `290c9a04234847a176aa1c375c16af99` |

The base game alone (v0) is not in the profile: the update's RomFS is the whole tree, and only the update was run.

## What it needs

The profile started as the survey's provisional one ([`game.tsv`](game.tsv)):

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x100000000`, `mem_alias 0x10000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | the survey's guess, as Celeste's; not measured for this game |
| `sys_resource 0x0` | `game.tsv` | the NPDM declares no system resource: `IsVirtualAddressMemoryEnabled` is false, as on Horizon |
| `mem_used 0x6400000` | `game.tsv` | `main` (54 MB with its bss) and `sdk` (19 MB) are larger than the default 64 MB of used memory, as Celeste's |
| `shader_groups /Content/=content` | `game.tsv` | the effects outside `main` are in `Content/Shaders.Switch` |

No frame rate rows: the game runs at its own 60 fps, which display pacing holds on a 120 Hz panel. With neither an engine frame limit nor a frame step in `main`, the launcher's cap of 60 is not applied (the log says `present cap 60 fps not applied`).

## Files and shaders

- RomFS (the update's): 1,101 files, 0.15 GB.
- `shader_split.py` finds 66 shaders, all MonoGame effects (MGFX): 64 in `main` (SpriteBatch's built-in effects) and `GreyscaleEffect` in `Content/Shaders.Switch`; 23 pixel and 43 vertex, 43 variation pairs, no `[RED]` line. `Content/Shaders.Switch/SpriteEffect.xnb` as shipped is a text hex dump, not an XNB: the game draws with `main`'s built-in sprite effect.
- `shader_files.tsv` lists the one RomFS file that holds shaders. A full split (`DM_SPLIT_FILES`) took 2.4 s, a targeted split (`DM_SPLIT_TARGETED=1`) 1.2 s, reading 1 of 1,101 files, and its four tables match the full split's byte for byte.

## Rewrite census

From the survey, before any rewrite:

- `main`: 7,949,594 instructions, 38 undecodable, 3,832 `x18` uses.
- `sdk`: 1,378,343 instructions, 273 undecodable, 11,300 `x18` uses.

## Found on this game

- **Pause and race results screens at 9 to 17 fps.** MonoGame updates the audio renderer many times a frame on those screens, from its `SoundEffectStream` thread and the main thread, each update under one game lock (the main thread's backtrace is in `nn::audio::RequestUpdateAudioRenderer`). The host holds an update that comes before a new frame was rendered for up to 15 ms (`DM_AUDREN_WAIT`), so every update waited for the next 5 ms frame. The renderer has 0 effects and 0 splitters. The host change of #1917 passes the updates of a renderer without effects straight through: both screens at 60 fps on both drivers, 0 catch-up renders ([peanuts-docs/reference/audio.md](../../../peanuts-docs/reference/audio.md)).

## Open

- Game speed at 60 fps not measured against a clock.
- 120 fps not tried: the game has no frame limit or frame step that was found, and whether it steps by elapsed time is not known.
- Memory layout: the survey's guess, not measured.
- No 10-minute run yet; the Career mode was played on Qualcomm's driver only.
- The base game without the update (v0) not run.
