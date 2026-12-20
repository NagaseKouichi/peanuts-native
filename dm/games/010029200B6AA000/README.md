# The Walking Dead: The Complete First Season (`010029200B6AA000`)

Update `1.0.1` (`v65536`), SDK `4.5.0` (`nnSdk-4_5_0-Release`). Telltale Tool on NVN.

## Shaders

70,466 shaders (69,566 pixel, 876 vertex, 24 compute) extracted from `WDG_nx_Shaders_mem.ttarch2` (`NCTT`/`4ATT` + `ZCTT` chunked Deflate `.t3fxpack`) via `ttarch2_jobs` / `ttarch2_shaders` in `dm/gfx/tools/shader_split.py`, with 24 compute facts in `shader_facts.tsv` and targeted file list `shader_files.tsv`.

- 24 compute shaders have no code-area magic; the reader takes them from the control section's thread-group size (`+0x748`).

## Status

Playable on Android (OnePlus Pad 2, Adreno 750, 12 GB RAM, Android 16) on both Turnip 27.0.0-R2 and the Qualcomm system driver. Normal 1x game speed verified at 30, 60, and 120 fps (`fps_limit_present 1`, `fps_limit_max 120`, default 60 fps).

## Tested on

- OnePlus Pad 2 (Adreno 750, 12 GB RAM, Android 16), commit `626c7b464662`:
  - Turnip 27.0.0-R2, 60 fps: 41.3 min, 60.0 fps median (59.7 avg), peak PSS 2.57 GiB (`2,631 MiB`).
  - Qualcomm stock system driver (`512.762.41`, Vulkan 1.3.128), 60 fps (default): 31.2 min, 60.0 fps median (59.6 avg), peak PSS 1.44 GiB (`1,472 MiB`).
  - Turnip 27.0.0-R2, 120 fps: 6.9 min, 119.8 fps median (117.8 avg), normal 1x speed.
  - Turnip 27.0.0-R2, 30 fps: 4.5 min, 30.0 fps median (29.8 avg), normal 1x speed.

## Builds

- `v65536` (`1.0.1`): `main=01fed56891df8d96fc7e3aafcc53324f`, `sdk=d95547528dcd684e2813ec83d338a472`

## Open

- `app_pool 0xCD500000` (3,285 MiB) is the untouched survey default (measured peak PSS is 2.57 GiB on Turnip R2 and 1.44 GiB on the Qualcomm system driver).
- Base game (`v0`) without update `v65536` (`1.0.1`) is untested.
- All runs are in Episode 1; Episodes 2 to 5 are untested.
- Not run on iOS or macOS (no macOS/iOS memory measurements or `pso_manifest.tsv` / `pso_pairs.tsv`).
