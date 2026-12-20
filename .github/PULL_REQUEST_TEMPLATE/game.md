<!-- A pull request that changes one game's files only (CONTRIBUTING.md, "The game lane"). Open it with this form: add ?template=game.md to the compare page's address.
     Scripts check the rest (python3 peanuts/scripts/pr_ready.py, and the Game rules check). Here go the facts no script can check, each as what was run. -->

## The game

<!-- Its name, title ID, and the game versions this covers (display version and the build ID from the log). -->

## What players get

<!-- What is better for someone playing it, in a sentence or two. The same words go into the version's row in peanuts/kits/games/<title ID>.tsv. -->

## Checked on

- Device: <!-- model, chip, RAM and Android version, e.g. AYN Thor, Snapdragon 8 Gen 2, 16 GB, Android 13 -->
- Drivers: <!-- each driver that ran, with its version: for Tier B a named Turnip build (never 27.0.0-R3); the Qualcomm system driver is a bonus; say which did not run -->
- Build ID from the log: <!-- PN_BUILD_ID -->
- Played: <!-- the tier (CONTRIBUTING.md, Device evidence), then on the head build, on each driver: what, and the minutes of play past the first scene (Tier B: at least 10 on Turnip; title, menus, cutscenes and loading do not count); a new game: player control (peanuts-docs/agents/08-new-game-pr.md) -->
- Frame times per cap: <!-- median and slowest frame times and the game speed (10 game seconds take 10 s) at each cap the profile offers -->
- Memory peak: <!-- at the heaviest place played -->
- Smoke route: <!-- a new or changed smoke.tsv: the run its save, keys and reach come from; or a video of the run attached with its log, for the maintainers to write it -->
- Not checked: <!-- every item above that did not run -->

Attached: the log of each run (Settings > Help > Share log); a new game: the `vk_pipelines.keys` of each driver's run.
