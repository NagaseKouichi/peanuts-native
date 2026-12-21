# Sifu
<!-- games table row: build=0.1 (experimental) | sdk=13.3.2 | engine=Unreal Engine | comment=Peanuts-only profile -->

Experimental profile for the Switch build with SDK 13.3.2 and main build ID
`4a5d86da05a4e7bb7551ab8de5510177` (display version 0.1). `v393216` identifies the
matched build and shader package in this profile. This is the updated executable, not the base build. The update version is
393216; the optional Deluxe Cosmetic Pack is add-on `01007B5017A13001`
(index 1). Use the original base, update and optional DLC together in the
Peanuts importer. The APK does not include them. Other builds are not verified.

The Unreal alias region leaves 128 MiB for the initial heap after the other
reservations. The Android port's legacy runtime, shader binaries, Vulkan
workarounds and optional FPS changes are not imported into Banana Native.

The Peanuts splitter regenerated 28,368 shader keys (697 compute, 71 geometry,
21,762 pixel and 5,838 vertex) from the matching original input and locally
decoded Unreal archives. This was a targeted scan checked against the previous
profile tables, not a completed full RomFS scan. Keep archives and binary
outputs outside the repository. See [the new-game guide](../../../peanuts/docs/NEW-GAME.md)
for private pack and test app preparation.

## Android validation

On a KONKR Pocket FIT Elite, the tester built the game pack on-device in the
Peanuts test app and confirmed that Sifu `v393216` (display version `0.1`) runs.
In-game DLC access and a system-driver versus Turnip comparison were not
verified. The profile remains experimental and is not in the release list.
