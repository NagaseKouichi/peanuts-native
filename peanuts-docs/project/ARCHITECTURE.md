# Architecture: one core, games as data

Peanuts Native runs every Switch 1 game on the same core. A game's profile describes the game or makes it better than on the
console; it is meant never to be the setting that makes the game work. Adding a game is meant to be a change to its own profile
folder only. This page is the target; the Levels section shows how far the repository is from it today.

## Rules

- **P1 One core.** The runtime host (`dm/host`), the graphics replay (`dm/gfx/vk_android`, `dm/gfx/nvn`), the code rewriter
  (`dm/tools/patch_nso.py` and the files in `scripts/pack_android.py` `REWRITER`) and the shader translator (`dm/gfx/tools/dmsh_*`,
  `vk_android_*`) are the same for every game.
- **P2 A profile describes or improves.** Allowed in `dm/games/<title ID>/`: the game's identity, its memory layout, build data for
  the builder (shader tables), enhancements (frame rate, aspect, resolution choices) and game facts the host cannot find out by itself.
  Key test: remove the key once; if the game still works, only worse, it is an enhancement or a game fact; if it breaks, the cause
  is in the core. A profile row may also work around the game's own defect, shown by evidence that does not depend on the host (an
  instruction replay, an unlocked write in the game's code, the game's own core masks): that is compat, not core repair.
- **P3 A core gap is debt, not a feature.** A key the ledger in `dm/tools/docs_patches.py` marks `goal: host` (for example
  `core_preempt`) hides a core problem. It stays only with the condition that removes it; once the core fix lands, the rows it covers
  are retired (`tex_flush_upload` / `tex_dirty_upload`: the replay's texture follow, on for every game on Android, but Tears of the Kingdom, whose terrain tiles need the write-back the keys bring; `gpu_timestamps`: timestamp reports per segment, the host's default). Ask for the core fix with the
  "Core fix request" issue form instead of adding a new one. A few ledger `goal: host` keys may turn out to be game
  facts awaiting reclassification; those need no issue.
- **P4 Versioned seams.** The pack format (`pack.tsv` `format 1`) is never bumped silently; new information goes in optional rows ([the pack contract](../reference/packing.md#the-pack-contract-a-new-fact-about-a-pack-would-have-needed-a-new-pack-format)).
  The rewriter key stays a byte hash: an edit that does not change the output adds a verified `dm/tools/rewriter_equiv/` copy in the
  same pull request; an edit that does says "Rewrite output: changes" in its body. A copy stays only while it completes the tools of
  one of the newest three releases or of a commit since (`dm/tools/tests/test_rewriter_equiv.py`, which also rewrites synthetic modules,
  a Unity 2018 one among them, with each such tool set, with each copy alone, and with the current files, and fails when they differ; `sdk_patches.tsv.<commit>` is the data half of
  `sdk_patches.py.<commit>`, one copy with it). Gate numbers between rewritten code and the host are only appended, never renumbered or reused
  (`peanuts/obs-gates.tsv`, checked by `peanuts/tests/test_obs_gates.py`).
- **P5 Shared code never names a game.** No title ID, build ID or game-only branch in shared code. A game's difference is a key or a
  row in its profile. Code for one game's feature (a mod's cups and HUD, for example) is moving to a mod library loaded only for it.
- **One-game changes in shared code** ship on for every game after the maintainer's multi-game check (the standard set: Hollow
  Knight, Super Mario Odyssey, Mario Kart 8 Deluxe, Octopath Traveler 0, plus the games the change names). If a fix cannot pass, it is
  a ledgered core-gap key with the condition that removes it and the owner's OK, or it does not land.
- **Profile data and code.** The rewriter's patch tables of a game's builds (cuts, observation gates, function-matched rules, capabilities, variants, frame-step stubs) are data rows in
  `patches.tsv` ([format](../../dm/games/README.md)), which a build kit can carry. **Profile code** (`patches.py`: a frame step the `step_*` rows cannot express; no release game has one, code written for other addresses is moved by the rewriter's relocator, `step_reloc_*` rows) ships with the app and uses only `nso_asm`, `struct` and the rewriter's `ctx` helpers (`here`, `emit`,
  `state`, `site`, `put`, `render_scale`, `limit_only`; `peanuts/tests/test_patch_api.py`). Set `ctx.limit_only = 1` to read the selected host cap without enabling host frame stepping. See [Frame rate](../reference/frame-rate.md) for restrictions. A need beyond these helpers becomes a rewriter helper.
- **Choice or repair ledgers.** Each patch's `BINDING` entry (`PATCH_LEDGER`) and each profile row that sets a `DM_` switch for its game
  (`OPTION_LEDGER`: `option` rows, and `recommend` rows of `pso_async`) is classified in `dm/tools/docs_patches.py`: an enhancement or the
  player's choice, or a repair that works around a core problem, with the host, translator or rewriter work that retires it, or (a patch
  only) compat, a guard against the game's own defect that no host work retires, with its evidence and no retire. The purpose
  is a hint, not the class (Mario Kart 8 Deluxe's extra cups say runtime and are an enhancement; Three Houses' yield-to-sleep says power and
  is a repair of the host's yield). The ledgers live there because `patches.py` and `patches.tsv` are hashed into the rewrite key.
  `game_levels.py` counts the repairs (target 0, not enforced yet) and the compat rows apart from them; a row without an entry fails
  `peanuts/tests/test_game_ids.py` and `docs_patches.py --check`. The table is in `peanuts-docs/agents/game-patches.md`, "Choice or repair".

## Levels

`python3 peanuts/scripts/game_levels.py` prints how deep each game reaches into shared code (CI prints it on every pull request):
L0 data only (`patches.tsv` included), L1 a core-gap key or a `DM_` option row the ledger counts as a repair (a player-choice option row is an enhancement, L0), L2 code in the profile (`patches.py`), L3 named in shared code. The aim is
that L3 reaches zero and L1 shrinks as core gaps are fixed. L1 counts every ledger `goal: host` key; a few of them may still be
reclassified as game facts.

## Guardrails

`peanuts/scripts/pr_ready.py` warns (one release as warnings, then must-fix):

- `gameid`: a title or build ID added to shared code (`peanuts/scripts/check_game_ids.py`; today's ones are in
  `peanuts/game-ids-allowlist.tsv`, a list that only shrinks).
- `key`: a new `game.tsv` key without a profile that sets it, or without its ledger row.
- `regress`: a change to shared runtime code: list in the pull request the games you ran it on; the maintainer adds the multi-game
  check before it lands (a warning, not yet a required check).
- `chain`: a shader chain change without a per-game impact table in the pull request body (today a text check only;
  `peanuts/scripts/vk_impact.py` measures the games the author has and `pr_ready.py --impact --vk-work` prints the table).
- `rewriter`: an edit to a rewriter file without its `dm/tools/rewriter_equiv/` copy (whose output the author checks is the same on
  game modules, and `test_rewriter_equiv.py` on synthetic ones) and without a "Rewrite output: changes (<what>)" line in the body, which
  would make every pack rewrite unannounced; an edit of only comments, docstrings or formatting always needs the copy. With that line, an
  earlier copy of the changed file left in `dm/tools/rewriter_equiv/` is a warning too: a pack made with it would count as current and never
  get the change.
