# How docs are written and changed

Every doc of Peanuts Native lives in `peanuts-docs/`, in one of its sections. This page says where a page goes, how it
is written, and what a pull request that changes docs needs. CI checks the rules marked **(CI)** on every pull
request: `dm/tools/tests/test_docs.py` the layout, the indexes and the links, and the scripts named at the other
rules. `peanuts/scripts/pr_ready.py` runs the checks of a pull request's own lines before it is opened.

## Where a page goes

| Section | What goes there |
|---|---|
| [players/](players/README.md) | using the app: setup, playing, settings, saves, problems |
| [multiplayer/](multiplayer/README.md) | Peanuts Local and Peanuts Online |
| [development/](development/README.md) | building, testing and changing the app, games and kits |
| [reference/](reference/README.md) | how the engine meets each part of a game, and the switch tables |
| [agents/](agents/README.md) | playbooks for porting and debugging a game; the symptom and patch indexes |
| [project/](project/README.md) | architecture, releases, contributors and credits |
| `images/` | the pictures pages show |

- `peanuts-docs/` holds only `README.md`, this page and the folders above. **(CI)**
- A folder's `README.md` is its index: it links every page in the folder, and `peanuts-docs/README.md` links every
  folder. A page no index reaches is an error. **(CI)**
- No Markdown docs outside `peanuts-docs/`, except the root `README.md`, `CONTRIBUTING.md`, `AGENTS.md` (with its
  `CLAUDE.md` link) and `PEANUTS.md`, a `README.md` that describes its own code folder, licence and notice files,
  `.github/` templates, test fixtures, `third_party/`, and the notes beside code that `test_docs.py` names. A new
  page goes into a section. **(CI)**
- A game's own facts stay in its note, `dm/games/<title ID>/README.md`.
- New file names are lower case with dashes (`room-codes.md`). Existing names stay: a rename costs every open pull
  request that touches the page, and every link from outside.

## How a page is written

- English. Plain sentences in the present tense that say what the app and the code do now.
- Facts carry how they were checked: "checked on an AYN Thor (Android 13), 2026-12-07".
- No decision log, no questions to the maintainer, no to-do lists. "Not offered, and why" is fine.
- No personal names: say "the maintainer". GitHub handles appear in credits only. A feature's own README may end with
  one credit line, "<Feature> was designed and built by <handle>."
- No local paths, device serials, addresses or e-mail addresses (`peanuts/scripts/check-publish.sh`). **(CI)**
- No pointers to design canvases or other pages a reader cannot open (`peanuts/tests/test_no_canvas_pointers.py`). **(CI)**
- The words the app shows are in **bold**, as the app writes them. A path through menus uses ›: Settings › App ›
  **Theme**.
- Add no em dash, en dash or bullet character; use a colon, a comma or a new sentence. A middle dot appears only
  inside a label the app shows. **(CI, on what a pull request adds: `peanuts/scripts/docs_style.py`)**
- Link to repository files with relative links, and to a heading by its GitHub anchor. Every relative link and anchor
  resolves. **(CI)**

## Generated pages

These are written by a script from their sources. Change the source, then run the script; never edit the page:

| Page | Source | Script |
|---|---|---|
| `agents/symptoms.md` | the entries of `reference/*.md` | `python3 dm/tools/docs_symptoms.py` |
| `agents/game-patches.md` | the patch files, host tables and profiles | `python3 dm/tools/docs_patches.py` |
| `project/CONTRIBUTORS.md`, the contributors in `README.md` and `project/README.github.md` | `peanuts/contributors.tsv` | `python3 peanuts/scripts/credits.py` |
| the Supported games tables in `README.md` and `project/README.github.md` | `peanuts/games.tsv` | `python3 peanuts/scripts/games_catalog.py` |
| the gallery in `reference/nxnative.md` | `images/gallery.tsv` | `python3 dm/tools/docs_gallery.py` |
| the fix table in `players/troubleshooting/start-and-crashes.md` | `dm/tools/advanced_fix.tsv` | `python3 dm/tools/advanced_fix.py --write` |

## A pull request that changes docs

- A change to what the app or the code does changes its page in the same pull request.
- Moving or renaming a page updates every link to it in the same pull request. The old path gets no stub, except
  the paths installed apps open (below).
- Run `python3 -m unittest dm/tools/tests/test_docs.py` and `python3 peanuts/scripts/pr_ready.py`.

## Paths installed apps open

Released apps open these paths on `main`. Each keeps a one-line page that links the moved page, until no app that
opens it is in use:

| Old path | Opened by | Now |
|---|---|---|
| `peanuts/docs/FAQ.md` | the **Questions and answers** row and button, 0.1.1 to 0.1.11 (`MainActivity.WIKI_URL`) | [players/faq/](players/faq/README.md) |
