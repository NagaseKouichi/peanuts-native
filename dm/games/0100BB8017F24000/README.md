# Teenage Mutant Ninja Turtles: Shredder's Revenge (`0100BB8017F24000`)

Switch base cart v0, SDK 13.3.2, NVN. Modules `main`, `subsdk0` (NintendoSDK_movie), `subsdk1`, `sdk`. MonoGame for the Switch: the
game's C# compiled to C++ by Sickhead's BRUTE (`F:/TMNTV/Extern/MonoGame/Switch/Brute/...`) inside a `ParisEngine` C++ layer. RomFS
3499 files, 0.96 GB.

## Status

It boots on a phone, draws, plays its own sound and holds 60 fps at the 60 cap (frame time p50 16.67 ms over the first scene). Player
control past the first scene was not reached in the runs attached: the picture was black until the shader table grew (below), and the
run that confirms the picture is the one this pull request asks for. Memory is measured (the game aborted under the default 64 MB used
memory, see [Memory](#memory)). 30, 90 and 120 are offered but not measured, and are marked experimental (`fps_limit_present 1`).

## Tested on

- Device: a phone with an Adreno 830v1 (Snapdragon 8 Elite class), 3392x2400 panel at 143.98 Hz; RAM and Android version were not recorded.
- Driver: Turnip, "Gen8 V39-patched" as the overlay names it (`Turnip Gen8 V39-p...`), through the app's own driver loader.
- Build IDs: `main=cd04abd22479cf46f5e8d087f325ad28`, `subsdk0=a8cb97803f7f442a3b6cce1c7cd4ee4a`, `subsdk1`/`sdk=357efc198e728cb5d55265aff304f03c`.
- Runs: `0100BB8017F24000-20261215-055907` (aborted on the heap check, before `mem_used` was raised),
  `0100BB8017F24000-20261215-060343` (boots, 60 fps, sound, black picture: two programs missing from the library), and the
  `DM_NVN_SHDUMP` run that saved the 12 missing programs.

## Builds

Only the base cart, version 0, is registered (`build v0 1.0.0`). The dump has no control partition, so the NACP's display version
string was not read: `1.0.0` is the cartridge's version and is what the games table lists. `package` is `v0`.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_used 0xb000000` | [`game.tsv`](game.tsv) | measured: with the host's 64 MB the game asked for a `0xc8c00000` heap, and `SetHeapSize 0xc8c00000 + modules 0xa7d4000 > app pool 0xcd500000` failed the SDK's own check, so it aborted itself (`nn::diag abort`, `subsdk1+0x16ba48`). The rewritten modules take 167.7 MiB, so 176 MiB is reported |
| `sys_resource 0x0`, `address_space 39` | [`game.tsv`](game.tsv) | `main.npdm` META: 39-bit address space, 0 MB of system resource, so `IsVirtualAddressMemoryEnabled` is false as on Horizon |
| `modules main subsdk0 subsdk1 sdk` | [`game.tsv`](game.tsv) | `main` and the one live NRO import 0 of `subsdk2`'s 14 `glslc*` exports, so the GLSLC module is not loaded |
| `shader_groups /Content/=content` | [`game.tsv`](game.tsv) | the RomFS root that holds the game's assets |
| 17-row shader table | [`shader_map.tsv`](shader_map.tsv) | 5 built-in effects from `main`, 12 saved from the phone (see [Shaders](#shaders)) |
| `present_interval display`, `fps_limit 60`, `fps_limit_max 120`, `fps_limit_min 30`, `fps_limit_present 1` | [`game.tsv`](game.tsv) | the 60 cap is the one measured; the others stay opt-in until they are |

## Files

- RomFS: 3499 files, 0.96 GB. `Content/2d` (2707 files: the game's own `.zxnb`/`.zpbn` assets), `Content/Audio` 155 (Wwise-style
  `.pbn` packs and `.opus`), `Content/Shaders` 13 (`.zxnb` effects), `Content/Videos` 2 (`TMNT_GameIntro.mp4` and `.ogv`), `nro/` 4 NRO
  (1 live `EOSSDK-Switch-Shipping.nro` and 3 `*_old` backups), root `title.dat`, `ParisSerializers.dll`/`.pdb`.
- Two add-on contents ship a `dlc.txt` placeholder only; they are not part of the build this profile registers.

## Shaders

- **17 shaders now** (10 vertex, 7 pixel), all translated: 5 built-in effects read from `main`'s raw control sections (`raw_shaders`),
  and 12 the host saved with `DM_NVN_SHDUMP` on the phone, which the game binds at run time. The 12 include the two programs the black
  run named (`e5142a7732461fdc` vertex, `6911ae8a14e7429b` pixel).
- **Why the save was needed.** The game's own effect shaders are inside `Content/Shaders/*.zxnb` and the 1785 `.zpbn` assets, a packed
  container with no reader here yet (high-entropy headers, e.g. `ed 59 4d 6c 13 47 14 7e`). None of the 12 appears in the RomFS in plain
  form: a byte search for each one's code-area header over all 3499 files (1.03 GiB) finds none. Until that container is reversed the
  save is their only source, and a pack made on a phone that has no save in its `files/nvn_shdump` lacks them and stops at "shaders differ"
  (Try anyway still builds, and the picture stays black).
- **Fast Prepare.** `shader_files.tsv` has no rows: the split finds shaders in no RomFS file, only in `main` and in the save. A full split
  of this build takes 70 s; the targeted split of it takes 45 s and writes the same four tables byte for byte.
- **Not a run-time GLSLC game** (`subsdk2` is not imported) and **not a Vulkan/GL capture game** (no such import).

## Rendering

- Each frame clears a scene target and draws into it; the phone's run reports 3 draws per frame. The window is 3392x2400 on the test phone
  and the game's presentation is display-paced (`present tick 120 Hz` in the log).

## Memory

- Resident memory was not sampled per scene: the run that played has a black picture and no heap dump. The measured facts are the heap
  request above and the rewritten modules' 167.7 MiB.
- `mem_reserve 0x100000000` and `mem_alias 0x10000000` are still the survey's guesses (`# guess` lines in `game.tsv`): the game has not
  failed on them, and nothing measured them yet.

## Frame rate

- **Measured: 60.** The 60 cap holds (frame time p50 16.67 ms) with `present_interval display`, and the game's own loop paces itself.
- **Inferred, not measured: 30 / 90 / 120.** A BRUTE MonoGame build's framework default is `IsFixedTimeStep = true` with
  `TargetElapsedTime = 1/60 s`, so the logic steps on a fixed-time accumulator and a higher render rate should not change game speed. The
  binary carries no `IsFixedTimeStep`/`TargetElapsedTime` symbol and no 1/60 float, so whether the `ParisEngine` subclass overrides the fixed
  step is unconfirmed. The three caps are `fps_limit_present 1` (opt-in) until a timed check says.
- **If a cap changes game speed**, the first fix is `present_interval game` with `fps_limit 60` only; a timed check (10 game seconds in
  10 s) at each cap decides afterwards.

## Open

1. The run that shows the picture: with the 17-row table the two programs the black run named are in the library; a device run past the
   first scene (player control) is needed, with its log.
2. 30, 90 and 120: not measured. Each needs the timed speed check above before it stops being experimental.
3. The `.zxnb`/`.zpbn` container: reversing it would derive the 12 rows from the RomFS and drop the `DM_NVN_SHDUMP` dependency.
4. `mem_reserve` and `mem_alias`: still the survey's guesses; a heap check or a long run at the heavy spot should replace them.
5. SDK 13.3.2 NVN object sizes against [`peanuts-docs/reference/nvn-objects.md`](../../../peanuts-docs/reference/nvn-objects.md).
6. Movies: `subsdk0` is the movie module and `Content/Videos` holds two; decoding and audio were not checked.
7. Add-on content: the two DLC placeholders were not mounted in a run; `nn::aoc` is imported 3/3.
8. Online: EOS SDK and NEX-4.6 are linked; no `online_play` row is set and none was tried.
9. `smoke.tsv`: the route is drafted from the game's menu flow (title, Story, character select, stage 1) and has not been run by the
   regression harness yet.
10. `readiness.tsv`: not written; this profile is not on the release list.

## Device shader save (2026-12-15)

- 12 `<key>.ctl` / `<key>.code` pairs came back from the phone's `files/nvn_shdump`; `shader_split.py` with `DM_NVN_SHDUMP_DIR`
  returns 17 shaders, and the phone's own targeted split reports "its tables are the profile's, byte for byte".
- The packer hands that folder to the tools as `DM_NVN_SHDUMP_DIR` when it holds files (the `[shdump]` line in the build log), so a pack
  needs no env edits for it. That change is a host-side one and comes in its own pull request.