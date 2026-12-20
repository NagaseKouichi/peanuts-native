# Pokémon Shining Pearl (`010018E011D92000`)

Update 1.3.0 (v393216) over the base game. Unity 2019.4.27f1 IL2CPP, SDK 11.4.3, NVN. Pokémon Brilliant Diamond's twin ([0100000011D90000](../0100000011D90000/README.md)): the same engine and the same `subsdk0` (NintendoSDK_movie) and `sdk` builds; only `main` is a build of its own (`38f59cbd…`, Brilliant Diamond's is `94ceae32…`). Everything in Brilliant Diamond's note about the engine, its memory, files and shaders holds here; this note gives only what differs or was checked again. The profile is Brilliant Diamond's with Shining Pearl's title, name, build row, marker file and shader tables. Made on Linux for Android; not built for the Mac or iOS.

## What it needs

The same keys as Brilliant Diamond's profile, for the same reasons ([Brilliant Diamond, What it needs](../0100000011D90000/README.md#what-it-needs)). The SDK node area cut comes with the `sdk` build (`2d369d99…`, `dm/tools/sdk_patches.py`).

- `romfs_marker`: the ending movies are under `Movie/pea`, not `Movie/dia`.
- `fps_target 60`: Unity's `Application.targetFrameRate` is at the same place as in Brilliant Diamond's `main` (the setter at `main+0x5fa630` stores at `main+0x4afc868`, read from this build's code), so `dm/host/hle_fpslock.c` has a row for this build with the same offset.

No `patches.py`.

## Files and shaders

- Shaders: 14,441, the same content keys as Brilliant Diamond's. The 14,430 in the RomFS are at the same places; the 11 in `main` are at other offsets, so the map is this game's own (`shader_split.py` on this game's files). The facts and pairs tables come from the same run.

## Open

- Luminescent Platinum 2.2F SP: a build with it crashed on a loading screen (AYN Thor, 0.1.9: a null read at `sdk+0x39db4`) with this profile's 2 GB pool. Its build with mods now takes Brilliant Diamond's numbers for the same mod (`dm/peanuts/profile/mod_memory.tsv`: 3 GB pool, larger alias region and reservation); with them a build with the mod ran on an AYN Thor (Turnip, 0.1.9 test build) for about 900 frames with no crash before it was sent to the background (the contributor's log on the pull request); a longer run past the loading screen of the crash is not checked. The other code mods have not been tried on this build: a mod's hooks are keyed to `main`'s build.

## Android community FPS timing corrections

Android uses the corresponding reviewed Fl4sh9174 timing corrections for 1.3.0, with this game's own main build and separate hook/cave addresses. The method and bounded water phase are described in [Brilliant Diamond](../0100000011D90000/README.md#android-community-fps-timing-corrections).

WaterInteraction's type 4332, 26 fields, 0x120 allocation, last instance bool at 0x118 and spare word at 0x11c were independently checked against this build's metadata and registrations. Every patch word is exact-build and expected-byte checked. Choices are 30/40/45/60/90/120 plus Game owned, default 60; 20 is unavailable because the correction cannot sustain 30 Hz NPC/water activity below 30 rendered FPS. High rates remain experimental.

Both builds passed the 2,192-check actual ARM64 CPU fixture. A bounded Turnip town route reached about 118–119 FPS at the 120 target. Broader physics, water/snow interactions and later areas remain unvalidated.

Source: [Fl4sh9174 Switch emulator mods](https://github.com/Fl4sh9174/Switch-Emulator-Ultrawide-FPS-Mods), reviewed commit `5eed21701e8091389e2e746f073f694ea2ad4ec6`. These community timing patches are separate from FPSLocker Warehouse configs.

## Found on this game

- [Reviewed community FPS timing plans on Android](../../../peanuts-docs/reference/frame-rate.md#reviewed-community-fps-timing-plans-on-android): exact-build clock and activity corrections, including Game owned and supported target bounds.

<!-- PEANUTS begin: picture shapes -->
## Picture shapes (Android)

**Untested.** Game settings › Display offers **Fill the screen** on 1.3.0 through 1 `aspect_plan` row that nobody has seen on a device (the game is not in `peanuts/aspect-tested.tsv`, and the Fill choice says so). They are every place this build's main has the packed 1920x1080 sizes in code and the 16/9 float words, from a scan of the code on 2026-11-21 with each expected word read on the pack; no community patch stands behind them. With Fill the 3D view may follow the screen, the HUD and menus may not, or the game may draw wrongly or not start. Fit and Stretch are unchanged. Open: every screen, at any shape.

<!-- PEANUTS end -->

- <!-- PEANUTS --> The [targeted shader split](../../../peanuts-docs/development/android/SHADERS.md#targeted-split) uses [12 observed RomFS files](shader_files.tsv) out of 18,022 on 1.3.0. A full split took 12.9 s and the targeted one 2.6 s on a PC; the targeted tables match the full scan's and the profile's byte for byte.

## Engine frame-limit row (`fps_lock`)

`fps_lock 38f59cbda2eb9c44b72f94c4d25935a2 fps_i32 @0x4afc868` (1.3.0; until 2026-12 a row of `hle_fpslock.c`'s `k_locks`): Unity's `Application.targetFrameRate`, as in
Brilliant Diamond: the engine code is at the same place in this main (the setter at `main+0x5fa630` stores w0 at `main+0x4afc868`, the getter at `+0x5fa620` reads it; read from the build's
own code, 2026-11-15). As there, the reviewed `fps_memory` row goes first when the launcher passes it.
