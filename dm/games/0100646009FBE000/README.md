# Dead Cells (`0100646009FBE000`)

Update 1.25.0 (v3014656; the title shows version 35, "The End Is Near") over the base game, SDK 13.3.5. Motion Twin's game on Heaps and HashLink, its Haxe code compiled to C (HL/C) in `main`, with its own NVN driver (`nx.nvn.NvnDriver`) on NVN 55.15. Modules `main`, `subsdk0` (GLSLC) and `sdk`. The five DLC NSPs are licences only. It runs on the Mac at 60 fps with sound and saves. An unsigned IPA has not been built; iOS is untested.

## What it needs

| Setting | Where | Why |
|---|---|---|
| Hardware pool in a 4 GB guest layout: `mem_reserve 0x100000000`, `mem_alias 0x10000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | [`game.tsv`](game.tsv) | the NPDM declares no system resource, so `IsVirtualAddressMemoryEnabled` is false and the game sets a heap: 3.06 GB in a 3.25 GB heap region |
| `shader_groups /=romfs` | `game.tsv` | all its shaders are in one file of the RomFS |

No code of the game is cut, and the profile needs no frame-rate key: the game asks for present interval 1.

## Shaders

All 1,262 unique shaders are in `res1.pak`'s `shaders.cache.nx`, as [GLSLC outputs in base64 in Heaps' shader cache](../../../peanuts-docs/reference/shaders.md#glslc-outputs-in-base64-in-heaps-shader-cache). The game logs `1291 shaders loaded` at boot and `Missing shader shader.Fallback`, a line of its own that had no visible effect. `main` imports `glslcCompile` and names `onMissingShader`, so it may compile a shader missing from the cache (read from its strings, not from its code), but a run with `DM_GLSLC_CAPTURE` from boot through the title and the first rooms compiled nothing, and no run asked for a shader outside the map, so nothing is captured.

## Tested on the Mac

Headless on the Apple M6, with `DM_KEYS`-style presses through `DM_CTL`:

- **Reached:** the title, the menus, the update pop-up, a new game, the first rooms of the Prisoners' Quarters, the first NPC's dialogue, picking up items, doors, double jumps and ledge grabs, attack swings, taking damage from a zombie and an archer, death, the return to the start and the prisoner-cell scene. A second boot offered `Continue (Normal Mode)` and loaded the saved run.
- **Numbers:** no `[RED]` line from the game or the host and no crash in four runs, the longest 28,200 frames (about 8 minutes); frames at 60 Hz (the median window's p99 is 18.6 ms, the worst 111 ms, at a load). A 326 s audio dump has sound in 317 of those seconds, and 101 of 103 reports of 2,000 callbacks show no underrun (the others 1 and 7).
- **Memory:** resident 2.2 GB at the first rooms, levelling at 2.6 to 2.7 GB, GPU allocated 1.6 to 1.7 GB. The longest idle stretch held it flat, so that part is not evidence about varied play.

<!-- PEANUTS begin: Android -->
## Tested on Android

On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row.

The test app with this profile only (`-PnxGames=0100646009FBE000`), the pack made on a Mac from the `.nup` of the base, the update and the five DLC; the build IDs are the `build` row's (`main` `6e35ee0a…`, `subsdk0` `c366dfa3…`, `sdk` `3644a676…`). The rewrite cuts nothing in `main`; `sdk` gets the SDK-wide function-matched cuts. All 1,262 shaders translate and pass `spirv-val` (Vulkan 1.3); the library is 7.9 MB. Of what a readiness row could ask for, it needs only shader draw parameters: all 85 vertex modules read them (`dm/tools/library_caps.py` on the v3014656 Android library, 1,262 modules: 85 vertex, 1,177 pixel).

| Device | Driver | Readiness | Result |
|---|---|---|---|
| Retroid Pocket Flip 2 (Snapdragon 865, Adreno 650, 7.5 GiB, Android 13) | Qualcomm (Vulkan 1.1.128; its build was not recorded, since the game was not started on it) | fails: Vulkan 1.3, placed maps, dynamic rendering and timeline semaphores missing | not started |
| Retroid Pocket Flip 2 | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; package 26.3.0-T30-1.4.359; driver version 0x6802063; Vulkan 1.4.359) | passes | a new save played by hand to the final boss: about 44 minutes, 60 fps median (p95 window 19 ms, 0.7 % of frames dropped), footprint 2.2 GB typical and 2.6 GB peak, GPU 1.1 GB peak, no thermal status above 0, no crash |
| AYN Odin 2 (Snapdragon 8 Gen 2, Adreno 740, 11.0 GiB, Android 13) | Qualcomm (Driver Build 1a285a84ae, I2991b7e11e, dated 06/04/23; compiler E031.41.03.36; driver version 0x802a4000; Vulkan 1.3.128) | passes: no placed maps, so guest memory goes through the exported-memory alias, which its probe found coherent both ways | a new save played by hand to the first boss: about 33 minutes, 60 fps median (p95 window 17.9 ms, 0.25 % of frames dropped), footprint 2.2 GB, GPU 0.9 GB peak, no crash |
| AYN Odin 2 | Turnip T30 (PurpleVK 26.3.0-devel, git-62ac221a33; package 26.3.0-T30-1.4.359; driver version 0x6802063; Vulkan 1.4.359) | passes | the test app's save played by hand through the Prisoners' Quarters, the Promenade of the Condemned and into the Ramparts, no deaths: about 20 minutes, 60 fps median (frame time p50 16.8 ms, p95 window 19.7 ms; slowest 449 ms at the first load, 232 ms after it), 0.55 % of frames dropped, footprint 2.2 GB, 2,253 MiB peak, no crash; a 3.7 s pause while Android's share sheet was open is left out |

Every run logs one `[RED] [nvn] shader-code pools: more than 1024 live` line with no visible effect (see Open). Sleep and wake and switching to other apps and back kept the picture, the sound and the save. On the first start, before the game has a save, it prints `FATAL : Could not read save file.` itself, and the launcher's log then stays over the picture for that whole run (from the second start on it does not; #1062 proposes a launcher fix).

**Frame rate.** The game asks for present interval 1 and paces itself at 60 fps; the profile offers no cap (the game's own pacing). Game speed at 60: 60 game seconds (the run timer, 8m 34s to 9m 34s) took 60.25 s of device time on the Odin 2 with Turnip T30, real time within the timer's one-second step (about 2 %); the host's own check over the same run (`game … of real time`, every 5 s) has a median of 0.996.

**Memory.** The peak footprint was 2.6 GB (GPU 1.1 GB) on the 7.5 GiB Flip 2 and 2.2 GB on the 11.0 GiB Odin 2.

**Fast Prepare.** [`shader_files.tsv`](shader_files.tsv) names `res1.pak`, the one RomFS file of three that holds shaders (all in its `shaders.cache.nx`). On a Mac, a full split of 1.25.0 (with `DM_SPLIT_FILES`) and a targeted one (`DM_SPLIT_TARGETED=1`) each took about 0.55 s, found the same 1,262 shaders, and wrote the same `shader_map.tsv` (1,263 rows), `shader_pairs.tsv` (1,222), `shader_facts.tsv` and `pso_pairs.tsv` (both empty), byte for byte; the targeted split's tables are also the profile's.

<!-- PEANUTS end -->

## Open

- <!-- PEANUTS --> **Resolved on Android: kills and later biomes.** A new save played by hand on the Flip 2 reached the final boss. (On the Mac: the attack animation plays and enemies hurt the player, but no run showed an enemy dying: between remote presses the character stands idle, and levels are generated per run, so a blind route does not repeat.)
- **Yellow-green glow on distant mobs.** Mobs out of the fight draw as soft bright silhouettes (the first zombie in reach had normal colours). `main` names a `switchMobGlow` and the options' `outlineMobs` is off, so it reads as the game's own effect, but it has not been compared with a Switch.
- **iOS.** Nothing has run on an iPhone. 2.7 GB resident is high for one, so memory is the first thing to watch there.
- **Prewarm list.** [`pso_manifest.tsv`](pso_manifest.tsv) covers only the route above.
- <!-- PEANUTS --> **Android, not checked.** A run killed by Android and resumed; a frame-rate cap other than the game's own 60; phones with less than 7.5 GiB `totalMem`; Qualcomm's own driver on the Flip 2 (it fails the readiness check, so the game was not started).
- <!-- PEANUTS --> **`[RED] [nvn] shader-code pools: more than 1024 live`.** One line in every Android run, with no visible effect; not looked into.

## Running it on the Mac

The work folder is `<NSP folder>/0100646009FBE000-work`, with its own `venv`. The NSP script with `--platform mac` builds everything and prints the run command. On the title press A, A (Play), A (the update pop-up, on a new save), A (Normal Mode). B jumps, B twice double jumps (leave about 0.1 s between the presses), Y attacks, R opens doors and picks up items, and holding B skips a dialogue. A tool call between presses leaves the character idle for about 10 s of game time, enough for an archer to kill it, so send a fight's presses as one burst.

## Found on this game

- [GLSLC outputs in base64 in Heaps' shader cache](../../../peanuts-docs/reference/shaders.md#glslc-outputs-in-base64-in-heaps-shader-cache).
