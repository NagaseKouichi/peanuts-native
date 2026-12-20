# NSP direct: a game read from its dumps

Stage 1 and Stage 2 are implemented. The launcher, on-device packer, and host can prepare and play a game straight from the player's uncompressed NSP or XCI dumps (with optional updates and add-on DLCs) without creating a multi-GB `.nup` copy. Only ExeFS (tens of megabytes) and `control.nacp` are extracted once into `<game home>/direct/` alongside `nsp-direct.tsv`; zero RomFS bytes are copied to disk, and RomFS data is decrypted, patched (BKTR), and decompressed (LZ4) on the fly.

Compressed dumps (`.nsz` / `.xcz`, or an `.nsp`/`.xci` holding `.ncz` entries) fall back to `.nup` import automatically. In 0.1.10, **Settings › Library › Space › Load NSP / XCI directly** is **off by default** so players opt in knowing that direct builds require the original NSP/XCI files to stay in place and `prod.keys` to stay in the app at every start.

## Architecture (Stage 1 + Stage 2)

### Native C layer (`dm/peanuts/import/` + `dm/peanuts/peanuts_nsp.c`)
- **`nximport_extract_exefs()` (`dm/peanuts/import/nx_direct.c`, JNI `Native.extractExefs`, CLI `nximport_cli exefs`):**
  Validates keys, rejects NSZ/XCZ (`.ncz`), personalized tickets, AES-XTS sections, missing BKTR base dumps, sparse bases without updates, and forbidden path characters (`|`, tab, newline). Verifies ExeFS hash layers (`nx_sec_verify`), verifies the RomFS tree and every add-on DLC RomFS tree open cleanly, extracts only `base/exefs/` or `updates/<version>/exefs/` plus optional `control/control.nacp` into `<folder>/.staging/` first, and only once that is complete replaces the earlier version's `base/` and `updates/` with it and atomically writes `nsp-direct.tsv` (a failed or stopped extract leaves the earlier version as it was). Where the system refuses to rename the staged folder into place (a Galaxy Tab S9+ on Android 16, GitHub issue #2524: "Operation not permitted"), `nx_move_tree` makes the folder there and moves its files one by one, copying one that will not move.
- **Direct RomFS reader (`nximport_romfs_*` in `nx_direct.c`, JNI `Native.readRomfsFile`):**
  Opens `nsp:<base>[|<update>]` or `nsp:<dlc>|aoc/<index>` using hardware-accelerated AES-CTR (`aesni` on x86-64, ARMv8 Crypto Extensions on arm64-v8a) and `nx_sec_share` for lock-free concurrent reads across threads. Exposes a flat sorted BFS entry table, binary-search lookup, range reads, and a one-shot `read_file` for `RomfsCheck`.
- **Host + companion shared live image (`dm/peanuts/peanuts_nsp.c`, `dm/host/romfs_image.h`):**
  Refcounted live image cache (`g_shared`) keyed on `(spec, keys_path, title_id, main_build)` after key validation. When the host (`hle_fs.c`) and the companion (`peanuts_nup.c`) mount the same `nsp:` spec in one process, they share one `romfs_img`, one entry index, one set of open FDs, and one set of BKTR/LZ4 tables. `romfs_image_close` invokes the image's refcount callback (`fd == -2 && aux_free`) without altering the `romfs_img` layout.
- **LZ4 cache (`dm/peanuts/import/nx_nca.c`):**
  Compressed NCA sections share an 8-shard 16 MiB LRU cache (`NX_SHCACHE_BYTES`). Reads that cover a full LZ4 entry decode directly into the caller's buffer and bypass the cache.

### Direct manifest (`nsp-direct.tsv`)
Written atomically by `nximport_extract_exefs` inside `<game home>/direct/`:

```tsv
format	1
title_id	01006AE02236C000
version	65536
base	/path/to/game_base.nsp
update	/path/to/game_update.nsp
aoc	1	01006AE02236D001	/path/to/game_dlc1.nsp
```

### Python packer and splitter (`dm/peanuts/nsp_romfs.py`, `dm/tools/romfs.py`, `scripts/pack_dump.py`)
- `dm/peanuts/nsp_romfs.py` (bundled in `tools.zip` via `android/app/build.gradle`) wraps `libnximport` via `ctypes` (`DM_NXIMPORT_LIB`, `DM_NX_KEYS`), parses `nsp-direct.tsv`, and resolves `<dir>/nsp-direct.tsv:romfs[/<subpath>]` and `<dir>/nsp-direct.tsv:aoc/<index>[/<subpath>]` into the `dm/tools/romfs.py` view protocol (`find`, `entry`, `children`, `open_raw`, `stat`, `os.walk`, `scandir`).
- `_NspFile.fileno()` spills to an unlinked `TemporaryFile` lazily only when a caller invokes `romfs.mmap.mmap(f.fileno(), ...)`, and cleans it up on `close()`.
- `scripts/pack_dump.py` recognizes direct folders (`is_direct`, `is_dump`, `version_part`, `scan`, `dlc_required_version`), returning `nsp-direct.tsv:romfs` and `nsp-direct.tsv:aoc/<index>` so `scripts/pack_android.py` and `dm/gfx/tools/shader_split.py` work without further changes.

### Android launcher, Prepare, and runtime launch
- **`dev.peanuts.build.NspDirect`:** Pure-Java manifest reader, input eligibility check (`canDirect`), staleness check (`upToDate`), missing-file diagnostics, `Free up space` path protection (`referencedFiles`), and `RomfsCheck` bridge (`readRomfsFile`).
- **`BuildService`:** When **Load NSP / XCI directly** is on and all selected inputs are uncompressed NSP/XCI files, extracts ExeFS into `<game home>/direct/` (~1-2 s, ~50-90 MB) instead of writing a `.nup`, then hands `<game home>/direct/` to on-device Prepare. If an `.nsp`/`.xci` actually contains `.ncz` entries (such as a renamed NSZ/XCZ), `NspDirect.canDirect` and `BuildService` fall back cleanly to the `.nup` import. Rebuilding an existing direct title refreshes ExeFS and `nsp-direct.tsv` when uncompressed updates or DLCs change, or converts the game and its update/DLCs to a `.nup` (removing `direct/` once complete) if a compressed update/DLC is added.
- **The game page's choice:** direct takes the newest update and every DLC in its files, so a build goes direct only when that is what the game page's Build area chose (`FileChoice.asAll`: nothing picked, or the newest update, none when the files hold none, with no DLC of the files left out). Any other choice (an older update, no update, DLC left out), or files that cannot be read with a choice, imports a `.nup` that honours it; rebuilding a direct game with such a choice converts it to a `.nup` and removes `direct/`. The Build area says direct only for the same choices.
- **Turning the setting off** changes only new builds: a game already built direct stays direct when it is rebuilt (only a choice direct does not give, or a compressed update/DLC, converts it to a `.nup`, as above).
- **`DumpLayout`, `RomfsCheck`, `Pack`, `PackService`, `GameActivity`:**
  - `DumpLayout` resolves `romfs` to `.../nsp-direct.tsv:romfs` for Python tools and `RomfsCheck`, reports missing source NSP/XCI files clearly, and counts DLCs from `nsp-direct.tsv`.
  - `PackService` passes `DM_NXIMPORT_LIB`, `DM_NX_KEYS`, and `\x1f`-joined add-on roots (`nsp-direct.tsv:aoc/<index>`) to `shader_split.py`.
  - `Pack.romfsPath` returns `nsp:<base>[|<update>]` (or throws a clear missing-file error), and `Pack.aocLinks` maps `<index>.nsp` -> `<dlc.nsp>` in `DM_AOC_DIR`.
  - `GameActivity.start` checks `files/keys/prod.keys`, passes `DM_NX_KEYS`, and routes mods to `<game home>/mods` (`NspDirect.gameHome`).
- **`LibraryScanner`, `Library`, `GameSheet`, `LibrarySettings`:**
  - Direct folders show as `"direct NSP/XCI"`, omit multi-GB `.nup` copy space warnings, and extract cover icons from the referenced dumps.
  - When a direct build's original NSP/XCI file is moved or missing, the library and `GameSheet` report `"File gone"` / missing original via `NspDirect.missingFiles` before Play is pressed.
  - **Settings › Library › Free up space** never lists or deletes any NSP/XCI referenced by a direct build.

## The forms

`DM_ROMFS=nsp:<file>[|<file>...]`

Each `<file>` is a path, or `fd:<n>/<name>` for a descriptor opened by the launcher. Which file is the base and which is the update is read from the files, not their order. Paths cannot contain `|`, tab, or newline. At most four files.

`DM_NX_KEYS=<prod.keys>` names the keys file. A `title.keys` beside it is read too.

Add-on content: `<index>.nsp` in `DM_AOC_DIR` (symlink or file) points to the add-on's NSP. Inside the host this opens as `nsp:<file>|aoc/<index>`.

`DM_ROMFS_OVERLAY` works as before: a mod's folder is checked first, ahead of the direct NSP RomFS.

A mod port's edits of the game's own text archives read them through the same reader (`GameFilesBridge.romfsFile`, `NspDirect.readRomfsFileOrFail`, #1552).

## What it does not read directly

Direct mode refuses (with an actionable error message; use `.nup` import instead):
- missing `prod.keys` or keys that do not decrypt the dumps
- compressed dumps (`.nsz` / `.xcz`, or any container holding `.ncz` entries)
- personalized tickets (title key wrapped for one console)
- sections using AES-XTS (encryption types 5/6)
- updates that patch a base not among the inputs, or sparse bases without their update
- paths containing `|`, tab, or newline

## Tests and PC benchmarks

- **C unit tests (`dm/peanuts/import/tests/direct_test.c`, `nsp_test.c`, `crypto_test.c`, `lz4_test.c`):**
  Synthetic encrypted NSP, BKTR update, LZ4 compressed RomFS, XCI base + NSP update, DLC add-on, 4-thread x 1,000 random LZ4 reads, `nximport_romfs_read_file`, shared host/companion image refcount, and all refusal cases (`direct_test`: 23/23 pass).
- **Python tests (`peanuts/tests/test_nsp_direct.py`):**
  End-to-end `nsp_romfs.py` + `romfs.py` (`os.walk`, `scandir`, `seek`, lazy `mmap` spill + cleanup) + `pack_dump.py` parity against synthetic encrypted NSP/LZ4/XCI/DLC fixtures (7/7 pass).
- **Java JVM tests (`peanuts/tests/test_nsp_direct_java.py`):**
  Compiles with `javac -Xlint:all -Werror` and verifies `NspDirect`, `DumpLayout`, `RomfsCheck`, and `Pack` including missing-file handling and `Free up space` path protection.
- **Real commercial Switch NSP PC measurements (Windows x86-64, Release, `aes=aesni`):**
  - *Double Dragon Revive* (4.73 GiB base + BKTR update v65536): ExeFS extract **0.14 s** warm / **2.19 s** cold, **78.61 MiB** on disk vs **3,826.30 MiB** `.nup` (97.9% storage saved); RomFS open **1 ms**; warm sequential 1 MiB decrypt+read **4,428 MiB/s**; full **3.66 GiB (23 files) SHA-256 byte-for-byte parity** between Python `nsp_romfs.py` and `nup.py` verified identical in 6.96 s.
  - *Mario & Luigi: Brothership* (9.98 GiB base + update v65536): ExeFS extract **1.50 s**, **53.66 MiB** on disk (99.5% storage saved); RomFS open **2 ms** (128 entries, 119 files, 9.77 GiB).
  - *Hogwarts Legacy* (17.07 GiB base + update v327680 + 5 DLCs): ExeFS extract **2.36 s**, **84.44 MiB** on disk (99.5% storage saved); all 5 `aoc` entries validated and recorded in `nsp-direct.tsv`.

## On-device verification (AYN Odin 2)

Verified end-to-end on **AYN Odin 2** (Snapdragon 8 Gen 2, Adreno 740, Qualcomm system driver `0x802a4000`, 16 GB RAM, Android 13 SDK 33) with *NARUTO X BORUTO Ultimate Ninja STORM CONNECTIONS* (`01005A20190A6000`, 16.6 GB uncompressed base + `v655360` update NSPs on SD card):

- **UI and safety checks:** `GameSheet` displayed direct-NSP messaging and `direct` badge; **Settings › Library › Space › Load NSP / XCI directly** toggled cleanly; **Free up space** reported nothing to free (source NSP files protected).
- **Full on-device direct-NSP Prepare (39 s total, zero `.nup` copy):**
  - ExeFS extraction: **4.17 s**, **45 MB** in `direct/` (total build folder **149 MB** vs **18.1 GB** `.nup` build; **99.2% / 17.9 GB saved**).
  - 4-worker `split` (`nxpack_worker` reading encrypted NSPs via `libnximport.so` + `nsp_romfs.py`): **2 s**, `targeted split: its tables are the profile's, byte for byte` (570/570 shaders, 0 missing).
  - `shaders` (570/570): **3 s**; parallel `rewrite` (`main`, `subsdk0`, `sdk`): **24 s**; `pack`: `romfs	nsp-direct.tsv:romfs`.
- **Direct runtime launch and 3D gameplay (no `.nup`):**
  - Host mount: `[dm] fs dumps nsp:...: 1843 entries, read where they are (base ... + update v655360 ...)`.
  - Booted cleanly through language select, save creation, EULA, full-HD opening video, and into live 3D Training battle (Naruto vs Kakashi) at locked **30.0 fps** (`interval 1 100 %`, 281-287 draws/frame, GPU busy p50/p90 **6.7/7.2 ms**, replay recording **5.2-5.5 ms/frame**, footprint **2,974 MiB**, 426,000 audio callbacks with **0 underruns**).
  - `DM_FSLOG` trace: **1,245 reads across 76 unique files**, **137.09 MiB** streamed on the fly (p50 read **20.3 KiB**, p90 **347.3 KiB**, max **1,024 KiB**).

## Remaining follow-up

- Record an additional `DM_FSLOG` trace on an LZ4-compressed title (such as *Echoes of Wisdom*) on an arm64 handheld to confirm or tune the 16 MiB `NX_SHCACHE_BYTES` cache size under sustained gameplay.
