# Peanuts Native docs

Every doc of Peanuts Native, by section. How docs are written and changed: [STYLE.md](STYLE.md).

| Section | What is in it |
|---|---|
| [players/](players/README.md) | Using the app: setup, playing, settings, and what to do when something goes wrong |
| [multiplayer/](multiplayer/README.md) | Peanuts Local and Peanuts Online |
| [development/](development/README.md) | Building, testing and changing the app, its games and its kits |
| [reference/](reference/README.md) | How the engine meets each part of a game, and the switch tables |
| [agents/](agents/README.md) | Playbooks for porting and debugging a game; the symptom and patch indexes |
| [project/](project/README.md) | Architecture, releases, contributors and credits |
| `images/` | The pictures the gallery shows |

At the repository root: [README.md](../README.md), [CONTRIBUTING.md](../CONTRIBUTING.md), [AGENTS.md](../AGENTS.md)
(agents read it as `CLAUDE.md` too) and [PEANUTS.md](../PEANUTS.md).

## Old paths

Some files keep their exact bytes, so their comments still name where a doc was before this folder: the game
profiles (`dm/games/<title ID>/`, which kits carry), the rewriter's files (the rewrite key hashes them) and the
shader chain's files. The docs are here now:

| Old path | Now |
|---|---|
| `peanuts/docs/FAQ.md` | `players/faq/`, one page per topic, and `players/troubleshooting/` |
| `peanuts/docs/AMIIBO.md`, `THEMES.md`, `LAUNCHERS.md` | `players/` |
| `peanuts/docs/BUILD-KITS.md`, `BUILDER.md`, `CONTROL.md`, `FPS-METHODS.md`, `INCREMENTAL-BUILD.md`, `NEW-GAME.md`, `NSP-DIRECT.md`, `PACK-UPGRADE.md`, `UPDATES.md` | `development/` |
| `peanuts/docs/ARCHITECTURE.md`, `CONTRIBUTORS.md`, `README.github.md`, `RELEASING.md` | `project/` |
| `peanuts/docs/AGENTS.md`, `peanuts/docs/CONTRIBUTING.md` | the root `AGENTS.md` and `CONTRIBUTING.md` |
| `peanuts/docs/multiplayer/` | `multiplayer/` |
| `docs/agents/`, `docs/reference/`, `docs/images/` | `agents/`, `reference/`, `images/` |
| `docs/env_switches.tsv`, `advanced_settings.tsv`, `env_gates_retired.tsv`, `settings.md`, `nxnative.md`, `playing.md`, `geometry-metal-research.md` | `reference/`, the same names |
| `docs/development.md` | `development/development.md` |
| `docs/banana-native-README.md`, `docs/banana-native-README.github.md` | `project/credits/` |
| `android/TESTING.md`, `SHADERS.md`, `NUP.md`, `PORTING.md`, `FRONTENDS.md` | `development/android/` |
| `peanuts/HOME.md`, `peanuts/DESIGN-library.md` | `development/` |
| `wiki/`, `docs/guides/` | `players/`: the settings pages and the in-game menus; the other topics are in `players/faq/` and `players/troubleshooting/` |
