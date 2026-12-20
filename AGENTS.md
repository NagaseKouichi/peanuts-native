# Notes for agents

Peanuts Native is built on [Banana Native](https://git.eden-emu.dev/moceure/BananaNative) and adds a
dual-screen companion (Eden Duo's package/runtime format) on the second display of a dual-screen Android handheld
(developed on the AYN Thor). Full narrative status and the day-by-day log: `PEANUTS.md` at the repo root. Full
contributor guide (prose): `CONTRIBUTING.md` beside this file.

Peanuts Native is no longer synced from Banana Native: it was detached on 2026-12-02. No `PEANUTS` markers or
upstream edit rows are needed for new changes. Leave the `PEANUTS` comments already in the code as they are.

## Where code goes

- `android/app/src/main/java/dev/peanuts/` — launcher side (Java).
- `android/app/src/peanuts/` — the Peanuts flavor source set (icons, strings, manifest fragment); does not exist
  upstream.
- `dm/peanuts/` — host side (plain C): companion loader, guest readers, tick, input, importer, `.nup` RomFS
  provider, the companion runtime port (`dm/peanuts/rt/`).
- `peanuts/` — companion packages, docs, tests, scripts.
- A change to a file that came from Banana Native is fine where it belongs. Keep it to what the change needs; never
  reformat, restyle, or "fix" anything else in the file as part of an unrelated change.
- A new default for a `DM_VK_*` switch that can change a game's look or timing ships as a default gate
  (`peanuts-docs/development/development.md`, Default gates): games keep the default they were checked with until their profile's
  `baseline` takes the new one. A proven core fix of the replay (it replaces the per-game rows that worked around
  it, with A/B runs on a phone across games) becomes the default for every game without a gate.
- A fix that's true for every title belongs in the core (`dm/peanuts/`, or the shared host code). A fix true only
  for one title's own code goes in that title's profile (`dm/games/<title ID>/patches.tsv` rows, or `patches.py` for code, gated by build ID), never
  as a per-title branch in shared code.
- A profile change and an engine change never share a pull request: the engine change lands first, off by default or
  behind a switch, and the profile that takes it stacks on it. `peanuts/scripts/pr_ready.py` runs the profile rules
  (`CONTRIBUTING.md`, "The profile rules"), the kit notes of a change among them.
- **The shader chain is one chain.** `dm/gfx/tools/dmsh_*.py` and `dm/gfx/tools/vk_android_*.py` are not
  independent of each other (`DMSH_VK_CHAIN` covers `DMSH_CHAIN`). Never touch any file in either without the full
  regenerate-and-byte-compare procedure in `CONTRIBUTING.md` ("The shader chain is one thing, not two"), and never add a `vk_android_same.tsv`
  row without an evidence string that names an actual build and an actual byte comparison — "by inspection" does
  not count as evidence for this file.

## Before touching anything

1. Read `PEANUTS.md`'s code map and its latest status entries: know what's already verified and what's open.
2. Identify which of these you're doing, since they're different jobs:
   - Getting a title running at all → a host problem; fix it in the host code where the bug is.
   - Fixing or completing a title's **profile** (`dm/games/<id>/`: `game.tsv`, shader tables, `patches.py`) → edit
     the profile, not shared code.
   - Companion work (loading, matching, native module, RomFS reads) → `dm/peanuts/` + `dev/peanuts/`.
3. Never write game files, keys, `.nup`s, packs, or anything extracted from a game into the repository, the chat, a
   commit, or an issue. Keys and game data stay on the device/build machine, with the game's own dump folder. Keep
   that dump/work folder outside the repository and git-ignored, and delete a title's folder once you're done with
   it (disk-budget practice, and it makes "did I stage game data" trivial to answer by inspection).

## Verification checklist (mandatory before marking anything done)

- [ ] **Booted on a real device**, not just "it compiles" or "the build succeeded." Name the device, the GPU driver
      (system or Turnip + version), the title, and its build ID as reported in the log.
- [ ] **Pack build vs. profile build checked**, for anything touching version handling: is the dump's build *listed*
      in `game.tsv`, and if so is it the *package* build (fast targeted shader scan) or a different listed one
      (slower full scan, not a bug)? A build not listed at all is a real gap (Dragon Quest III HD-2D Remake is the
      live example) — say which case you're in, don't conflate them.
- [ ] **Companion loads and reads correctly**, if the change touches companion code: confirm with an actual gameplay
      state (not just the standby page) when the change could affect live reads. Also confirm the companion's own
      `build_ids` actually cover the pack build you tested — a companion can support fewer builds than the pack
      profile (Mario Kart 8 Deluxe's 4.0.0-only companion against a 4.0.0/4.0.1 pack is the live example).
- [ ] **Frame rate / crash status checked**, not assumed, for anything that could regress performance or stability:
      state the number or the "no crash in N seconds" window actually observed, with what that's based on (watched
      live, or how long a log/recording covers).
- [ ] **Driver coverage stated.** If only the system driver was tried, or only Turnip, say so — don't imply both were
      checked when they weren't.
- [ ] **A native crash is symbolicated**, not guessed at: `llvm-addr2line -f -C -e <unstripped libnxhost_<id>.so>
      <pc offset>` — note it is `libnxhost_<id>.so`, not `libnxlaunch.so`, for a companion-side crash too, since
      `dm/peanuts/` and the runtime are linked into the host. Match the symbol file to the exact build that produced
      the log, before proposing a fix.

## Hard rules — never do these

- Never commit, paste into chat, or attach to an issue/PR: game ROM/RomFS/NSP/XCI data, decrypted game code or
  assets, `prod.keys` or any key value (key *names* are fine), a `.nup`, a built pack, a shader library, or a
  companion's resolved-from-game-data content.
- Never publish or distribute a shader library, pack, or `.nup` — these are derived directly from someone's own game
  files and redistributing them is redistributing that game's assets.
- Never add anything that asks for keys/games, explains how to obtain them, or links to a site that provides them.
- Never send a contribution derived from this project toward Eden's upstream (the Eden emulator) — that project bans
  AI-assisted contributions, which is exactly why Eden Duo's companion runtime (and this port of it) stays private.
  Keep that boundary; don't assume work done here is upstream-portable to Eden itself. (Banana Native's own upstream
  has no such restriction and does accept AI-assisted PRs — don't conflate the two upstreams' policies.)
- Never install, uninstall, or overwrite a build on someone else's device without saying the package name and size
  first and getting an explicit go-ahead; never touch their existing (non-test) install without being told to.
- Never carry a fixed/hardcoded address or offset across a game build without checking its build ID gate first.
- Never change a shader-chain file (`dmsh_*.py`, `vk_android_*.py`, `dmsh_abi_vk.h`) without the full
  regenerate-and-byte-compare procedure — see "Where code goes" above.
- Never touch this repository's git state beyond reading it (no commit/reset/stash/checkout/restore/rebase/
  merge/push) unless explicitly asked.

## Diffs and commits

- Small, single-concern, independently verifiable. A large speculative change is hard to review.
- Commit message states the symptom, the cause, the fix, and what was checked on-device — cite the evidence (log
  line, crash address + symbol, frame-rate number, screenshot filename), don't just assert it works.
- Commit and push only when explicitly asked. `origin` is a local bare repo; the GitHub repository is private and
  only the owner pushes to it.
- **No AI attribution:** never add a `Co-Authored-By`, `Signed-off-by`, `Assisted-by` or "Generated with" line naming
  an AI tool or vendor, and never commit as an AI identity. The commit author is the owner's identity only.
- **No private data:** no LAN or adb addresses, home or mount paths, work-folder paths, or personal e-mails in any
  committed file or message; use placeholders (`<work dir>`, `<device ip>`).
- `sh peanuts/scripts/check-publish.sh` must print "clean" before any push.
- Run `sh peanuts/scripts/install-hooks.sh` once in every clone (worktrees share its hooks): the `commit-msg` and `pre-push` hooks then refuse an AI trailer and run `check-publish.sh` on every push, so the rules above are checked, not only read. `CLAUDE.md` at the root links to this file and `CLAUDE.md` here to the `AGENTS.md` beside it, for agents that read only that name; the repository-wide notes are in `AGENTS.md` at the root. A Windows checkout with `core.symlinks=false` gets a one-line text file holding the target path instead of the link: open that path yourself.

## Where findings go

- A fact about one title (why its profile needs a key, a measured frame rate, a known gap) → that title's own note
  (`dm/games/<id>/README.md`).
- A general mechanism (true for every title) → the relevant page of `peanuts-docs/reference/` if it's a
  fact about the engine, or `PEANUTS.md`'s status log
  if it's Peanuts-specific and not yet stable enough for its own doc section.
- Don't repeat a finding in two places — link to it.
