# Kingdom Hearts Birth by Sleep Final Mix (`010090C022978004`)

Program 4 of *Kingdom Hearts HD 1.5+2.5 ReMIX* (`010090C022978000`), base v0 (1.0.0). The member's `main.npdm` identifies `010090C022978004`. The collection menu is program 0 and has another `main` build. Kingdom Hearts Final Mix (`010090C022978001`) and Kingdom Hearts II Final Mix (`010090C022978003`) are programs 1 and 3 and have profiles of their own. The SDK modules of the three programs match (`sdk`, `subsdk0` and `subsdk1` have the same build IDs in all three).

The game draws with Vulkan, not NVN, like programs 1 and 3: `main` imports `vkCreateShaderModule` and `vkCreateViSurfaceNN`, and its shaders are SPIR-V modules embedded in `main`. The profile uses the guest Vulkan presentation path (#996): `scripts/pack_android.py` verifies the `guest_spirv` row instead of translating NVN shaders, and the launcher routes the game's Vulkan imports to the Android loader. There are no shader tables, for the same reason as programs 1 and 3: there are no NVN shaders to split.

As a member of a collection whose program 0 has no profile, the game gets a card of its own from the collection's `.nup` (`Pack.nupMembers`, #2626 and its follow-ups), as programs 1 and 3 do. No code names programs 1 and 3: a member gets its card by having a profile.

## Status

**Plays and saves with a custom Qualcomm driver; crashes after the opening movies with Qualcomm's system driver** (2026-12-14). All runs were on a Samsung Galaxy Z Fold6 (SM-F956U, Adreno 750, Android 17), on a test app with the fake pack engine and a `pack_android.py --program 4` pack brought in with Import pack… (which needs #3170: before it, Import pack… refused guest Vulkan packs).

1. **Qualcomm's system driver** (Vulkan 1.3.128, build `bb11e2f361`, 07/24/26). The game created its Vulkan device and swapchain, ran at 60.0 fps (frame times p50 16.62 ms, p95 17.62 ms over 1,681 frames) and played three movies through the movie decoder. Then, at 30 fps, it crashed about 49 s in: the driver's `vkCmdBindPipeline` got a null pipeline (`x2=0`, read of 0x8), called from `main+0x3d08ec` on the main thread. The host passes the game's pipeline compiles to the driver unchanged (`vka_guest.c`), so the likeliest cause is a pipeline the driver refused and the game bound without checking. This run was before the log line for such a refusal (#3171, `guest vkCreateGraphicsPipelines: … pipelines null`). The game read program 0's RomFS (`rom0:`) beside its own.
2. **A custom Qualcomm driver package, "886.6"** (Vulkan 1.3.295, build `d19dedb9cd`, 08/12/26), with the refusal log line. Past the movies with no crash, until stopped about 3.5 minutes after boot. The last 30 s read 60.0 fps (p50 16.66 ms, p95 17.32 ms, slowest 66.46 ms). No pipeline refusal was logged. No save writes (one commit at boot, 0 writes), and the game never asked whether save data exists.
3. **886.6 again, with `DM_SAVE_WATCH=30`.** Played in game: mostly 60 fps, with steady 30 fps stretches (33 ms frame times) and some CPU thermal throttling. Home and back twice worked. Saving works: `save commit #2 … (24 save writes so far)` into the collection's save folder (`saves/010090C022978000`, files under `KINGDOM HEARTS HD 1.5+2.5 ReMIX/`), with no write left uncommitted. After a restart on the same phone and driver, Load Game showed this save (as the user reported; no log kept). An earlier save had shown as an empty slot at the next boot; that save was most likely interrupted before its commit.

Not tried on Turnip.

## Tested on

The device runs are in Status. The checks below were made off the device, in a proot shell on the phone:

| | |
|---|---|
| Source | the collection's `.nup` (all six programs: 0 to 5), program 4's base v0 |
| Bank | 48 SPIR-V modules (26 vertex, 22 fragment; 46 distinct), each ending in `OpFunctionEnd`, packed back to back, read from `main`'s decompressed memory image |
| Check of the method | the same scan of programs 1 and 3 gives exactly their `guest_spirv` rows (offset, size and SHA-256) |
| Memory charge | the same rule gives programs 1 and 3 their `mem_used` (70 and 66 MiB) |
| Pack | `pack_android.py <collection .nup> --program 4` rewrote `main`, `subsdk1` and `sdk` and verified the `guest_spirv` bank in the rewritten `main` (same SHA-256), a folder pack of 27.1 MiB without shaders, the member's RomFS left in the `.nup` |

## Builds

| Module | Build ID |
|---|---|
| `main` | `f6716b59006be88b0c55874fbf83dc3b` |
| `subsdk1` | `99e21f98a397434b534c1459fc38a2b8` |
| `sdk` | `bc204aae7319bab274894f1cc3f5da92` |

The IDs were read from the member's own v0 ExeFS. The SPIR-V bank in `main`'s decompressed memory image (`guest_spirv`):

| Offset | Size (with padding) | SHA-256 |
|---|---|---|
| `0x50ae94` | `0x317d8` | `b52c690589823afbec647ef9d6fdce886b4af4243c3b0f16ae4ba8f7ea0efd8b` |

The member's RomFS holds 20 files (5,659,561,286 bytes), `bbs_first.pkg` among them. The game mounts program 0's RomFS beside its own, as programs 1 and 3 do.

`mem_used` is the image charge of `main`, `subsdk1` and `sdk` (image and bss of each, rounded up to 1 MiB): 229 MiB. The member's `main` reserves far more than programs 1 and 3: 202.5 MiB of bss, against 44.2 MiB and 39.6 MiB. The other memory rows are copied from programs 1 and 3 and were not measured on a device.

## Open

- The crash with Qualcomm's system driver (Status, run 1): a run there with the refusal log line (#3171), and a run on Turnip.
- Program 0's RomFS: what the game reads from it, and whether it stops without it.
- The 30 fps stretches: the game's own cap or the phone's heat. Programs 1 and 3 pace themselves on the 60 Hz vsync event and offer no cap.
- The memory peak, against the 202.5 MiB of bss.
- No `smoke.tsv` yet: a `reach` needs the log's `[nvn] frame <n>` lines, and the guest Vulkan path logs none (as for programs 1 and 3).
