#!/usr/bin/env python3
"""Writes the GitHub issue forms (.github/ISSUE_TEMPLATE/<n>_*.yml) from one source, so the fields the forms share stay alike.

    python3 peanuts/scripts/issue_forms.py          # write the forms
    python3 peanuts/scripts/issue_forms.py --check  # exit 1 if a form differs from what this script writes

The games and their versions are the game catalog's (peanuts/scripts/games_catalog.py: the shipped games, each version Android plays), the
newest app version is peanuts/VERSION. .github/workflows/catalog.yml runs this script and the catalog's on every push to main and commits
what changed, so a game added or removed needs no step by hand.
The fields come from what the issues so far had to ask for again and again (the log of the run, the driver really used, the settings,
a rebuild after an update, where the game and the build are, an older version that worked). Every form keeps free text boxes for more.
"""
from pathlib import Path
import importlib.util
import json
import sys

ROOT = Path(__file__).resolve().parents[2]
FORMS = ROOT / '.github/ISSUE_TEMPLATE'
REPO = 'https://github.com/igawa6/peanuts-native'
OTHER_VERSION = 'One of these games, but another update or the base game (say which below)'
ANOTHER_GAME = 'Another game the app supports (say which below; not for requests)'
# PEANUTS: game requests are not taken as issues (owner, 2026-11-26): every form says so first, and the Game request form is gone
NO_REQUESTS = ('**Requests for new games are not accepted.** Issues are for problems with the games and versions the app already supports '
               f'(the [Supported games]({REPO}#supported-games) list). An issue asking for a game, another version or DLC is closed.\n')

_spec = importlib.util.spec_from_file_location('games_catalog', Path(__file__).with_name('games_catalog.py'))
catalog = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(catalog)


# ---- Inputs ----

def game_versions(root=ROOT):
    """One option per game and version this app plays, in name order, the newest version first. Builds of one game that show the same version
    (byte-identical updates, such as two update numbers of one display version) are one option: a player could not tell two of them apart (#1380)"""
    out = []
    for g in catalog.build(root, warn=lambda m: None)['games']:
        for b in g['builds']:
            shown = b['display'] or f'update v{b["number"]}'
            out.append(f'{g["name"]} {shown} ({g["title_id"]})')
    return list(dict.fromkeys(out))


def current(root=ROOT):
    """The newest release, from peanuts/VERSION"""
    return (root / 'peanuts/VERSION').read_text(encoding='utf-8').strip()


def versions(root=ROOT):
    """The release options: the newest (peanuts/VERSION) and the two before it, then older ones and test builds. A hotfix X.Y.Z.W lists its
    earlier hotfixes and X.Y.Z before them"""
    v = current(root)
    major, minor, patch, *hotfix = (int(x) for x in v.split('.'))
    out = [f'{v} (the newest)']
    if hotfix:
        out += [f'{major}.{minor}.{patch}.{h}' for h in range(hotfix[0] - 1, 0, -1)] + [f'{major}.{minor}.{patch}']
    out += [f'{major}.{minor}.{p}' for p in range(patch - 1, max(patch - 3, -1), -1)]
    if patch - 3 >= 0:
        out.append(f'{major}.{minor}.{patch - 3} or older')
    elif minor > 0:   # early in a minor: the previous minor's releases still need an answer
        out.append(f'{major}.{minor - 1}.x or older')
    elif major > 0:
        out.append(f'{major - 1}.x or older')
    out.append('A test or development build (say which in "Anything else")')
    return out


# ---- Elements ----

def md(text):
    return {'type': 'markdown', 'attributes': {'value': text}}


def field(kind, id_, label, description=None, placeholder=None, value=None, options=None, multiple=False, required=False):
    a = {'label': label}
    if description: a['description'] = description
    if multiple: a['multiple'] = True
    if options is not None: a['options'] = options
    if placeholder: a['placeholder'] = placeholder
    if value: a['value'] = value
    e = {'type': kind, 'id': id_, 'attributes': a}
    if required: e['validations'] = {'required': True}
    return e


def text(id_, label, description=None, placeholder=None, value=None, required=False):
    return field('textarea', id_, label, description, placeholder, value, required=required)


def line(id_, label, description=None, placeholder=None, required=False):
    return field('input', id_, label, description, placeholder, required=required)


def save_zip(label, why):
    """The optional save field (Game problem, Setup or app problem): the app's Back up saves, or the backup folder with its manifest zipped"""
    return text('save', label, why + (
        "Hold the game's cover › **Saves** › **Back up saves**. If it makes a `.zip`, drag that file into this box. Otherwise zip the newest "
        "folder in `Switch2/save-backups/<title ID>/` together with the `.manifest.tsv` beside it (then **Import save** checks every file), "
        "and drag the zip in. GitHub takes files up to 25 MB.\n"
        "A save holds your progress, not game data, so it is fine to attach; it can hold the names you gave in the game.\n"),
        'Drag the save .zip here')


def pick(id_, label, options, description=None, multiple=False, required=True):
    return field('dropdown', id_, label, description, options=options, multiple=multiple, required=required)


def checks(id_, label, options, description=None):
    """options: [(text, required)]"""
    return {'type': 'checkboxes', 'id': id_, 'attributes': {'label': label, **({'description': description} if description else {}),
                                                              'options': [{'label': t, **({'required': True} if r else {})} for t, r in options]}}


LANGUAGE = 'Write in English if you can; another language is fine too.'
NO_FILES = 'Never attach game files, keys, firmware or anything extracted from a game. Logs, saves and screenshots are fine.'


def rules(play='I play a dump of a game I own, made with my own console.'):
    return checks('rules', 'Rules', [(play, True), ('I am not attaching, offering or linking game files, keys or firmware.', True)],
                  'Posts that share, offer or ask for game files, keys or links are edited or removed.')


def what(description):
    return text('what', 'What happened', description, required=True)


OFTEN = pick('often', 'How often', ['Every time', 'Sometimes', 'Once so far'])

REGRESSION = pick('regression', 'Did it work before?', [
    'It never worked, or this is the first try',
    'It worked in an older app version (say which in "Anything else")',
    'It worked before a game update',
    'It worked before I changed a setting, the driver or a mod',
    "I don't know",
])


def example_game(root=ROOT):
    """The example in the free text box: the catalog's first game (name order) with a display version, as (name, title ID, version, update
    number), so the forms name a game the app plays without this script naming one"""
    for g in catalog.build(root, warn=lambda m: None)['games']:
        for b in g['builds']:
            if b['display']:
                return g['name'], g['title_id'], b['display'], b['number']
    raise SystemExit('issue forms: no game in the catalog has a display version')


def game_fields(which):
    """The game and its version as one pick (a form cannot make one list depend on another), and a line for one that is not listed"""
    name, title, shown, number = example_game()
    return [
        pick('game', 'Game and version', game_versions() + [OTHER_VERSION, ANOTHER_GAME],
             f'Every game with every update this app version plays: pick {which}, as its card shows it. Not listed? Pick one of the last '
             'two lines and write it below.'),
        line('game_other', 'Game and version, if not in the list', 'The name, the title ID (16 characters, on the game\'s sheet) and the '
             f'update, in either form ({shown} or v{number}).', f'{name}, {title}, {shown}'),
    ]


def release():
    return pick('release', 'Peanuts Native version', versions(),
                'Settings › About shows it. In an older version, please try the newest first: many problems are fixed there.')


DEVICE = [
    pick('device', 'Device', [
        'AYN Thor',
        'AYN Odin (2, 3 or another)',
        'Retroid Pocket Duo',
        'Retroid Pocket with the Dual Screen add-on',
        'Another Retroid Pocket',
        'AYANEO Pocket DS',
        'Another handheld',
        'Phone',
        'Foldable phone',
        'Tablet',
    ]),
    line('model', 'Model', 'The exact model, and for the Thor its variant (Base, Pro or Max).', 'AYN Thor Max', required=True),
    pick('chip', 'Chip', [
        'Snapdragon 8 Elite Gen 5 (Adreno 840)',
        'Snapdragon 8 Elite (Adreno 830)',
        'Snapdragon 8s Gen 4 (Adreno 825)',
        'Snapdragon 8 Gen 3 (Adreno 750)',
        'Snapdragon 8s Gen 3 (Adreno 735)',
        'Snapdragon 8 Gen 2 (Adreno 740), as in the AYN Thor',
        'Snapdragon 8 Gen 1 or 8+ Gen 1 (Adreno 730)',
        'Snapdragon 888, 870 or 865 (Adreno 660 or 650)',
        'Snapdragon 7 series (for example 7+ Gen 2 or 7+ Gen 3)',
        'Snapdragon G series (G3x Gen 2, G3 Gen 3, ...)',
        'Qualcomm Dragonwing (as in the Retroid Pocket Duo)',
        'Snapdragon 6 or 4 series, or older',
        'MediaTek Dimensity or Helio (Mali GPU)',
        'Samsung Exynos (Xclipse or Mali GPU)',
        'Google Tensor',
        "Another chip, or I don't know",
    ], 'The device\'s settings show it under About phone, or look the model up. The chip, not the GPU alone.'),
    pick('ram', 'RAM', ['Less than 8 GB', '8 GB (Android may show 7.x GB)', '12 GB', '16 GB', '24 GB or more']),
    pick('android', 'Android version', ['Android 12 or 12L', 'Android 13', 'Android 14', 'Android 15', 'Android 16', 'Android 17', 'Newer than Android 17',
                                        'Older than Android 12']),
]

DRIVER = [
    pick('driver', 'GPU driver (Settings › GPU driver, or the game\'s own)', [
        'System driver',
        'Turnip by Mr. Purple (T-numbers, for example T30)',
        'Turnip Gen8 by StevenMXZ (V-numbers, for example V39)',
        'Another Turnip (mainline Mesa, TurnipZ, Turnip Duo, ...)',
        'PanVK (Mali)',
        'RADV (Xclipse)',
        'Another custom driver',
        "I don't know",
    ], 'The one the game used: a game can have its own. Its log says which driver it really loaded.'),
    line('driver_version', 'Driver name and version, if not the system driver', 'As Settings › GPU driver lists it.', 'Turnip Gen8 V39'),
]

READINESS = pick('readiness', 'Readiness check (Settings › Readiness check)', ['Ready', 'Ready, with limits', 'Not ready', 'Not run'],
                 'Its **Copy report** copies the full text: paste it into "Anything else" when it says more than Ready.')

STORAGE = ['Internal storage', 'microSD card', 'USB drive or SSD', "I don't know"]

LOG_BLOCK = '<details>\n<summary>Log (click to expand)</summary>\n\n```text\npaste the log here, or delete this block when you attach the file\n```\n\n</details>\n'

BUILD_LOG_HOW = ("Tap **Share log** on the game's card on Home (it shows while a build has stopped or failed), on the Prepare card, or hold the "
                 "game's cover › **Help** › **Share log…**, and pick **Newest build** when it asks; then **Save to a folder**, and drag that .zip "
                 "into this box as it is.")


def searched(extra=()):
    return checks('checks', 'Before sending', [('I searched the open issues, and this is not one of them.', False)] + list(extra))


def anything(description):
    return text('extra', 'Anything else', description)


# ---- The forms ----

def game_problem():
    return {
        'name': 'Game problem',
        'description': 'A game crashes, freezes, shows a black screen, draws wrong, runs slowly, sounds wrong, or its controls or saves misbehave',
        'labels': ['bug'],
        'body': [
            md('Thanks for the report. Your device is probably not the one this was tested on, so these details are what a problem is traced '
               'with. Most fields are a pick from a list.\n'
               '**Adding a game went wrong** (the import, Prepare or the companion)? Use **Build problem**. **Keys, firmware, the library, '
               'storage, a driver or companion install, saves import** or the app itself? Use **Setup or app problem**.\n'
               f'{NO_FILES} {LANGUAGE}\n'),
            what('What you did and what you saw, and where in the game (a level, a menu, a scene, a race). Text on the screen is worth '
                 'copying in, word for word.'),
            pick('kind', 'What goes wrong', [
                'The game closes or crashes',
                'The game freezes (the picture stops; say whether sound goes on)',
                'Black or blank screen',
                'Objects, characters, water or sky are black, missing or invisible',
                'Flicker, glow, particles or effects look wrong',
                'Text, menus or videos look wrong',
                'It runs slowly, stutters or the frame rate drops',
                'The game runs too fast or too slow (its speed, not the frame rate)',
                'The device gets hot, or the app says it is too hot',
                'Sound (crackling, missing, out of sync)',
                'Controls, gyro or touch',
                'Saves (not saved, lost, or will not load)',
                'The companion on the second screen',
                'Something else (say what in "What happened")',
            ], multiple=True, description='Pick all that apply.'),
            pick('when', 'When', [
                'When the game starts, before its title screen',
                'In the game\'s menus',
                'While playing',
                'After playing for a while (minutes or hours)',
                'After coming back to the game (from Home, or closing and opening the lid)',
                'Other (say when in "What happened")',
            ]),
            OFTEN,
            REGRESSION,
            *game_fields('the one the game runs with'),
            release(),
            *DEVICE,
            *DRIVER,
            pick('driver_tried', 'With another driver', [
                'The same problem with another driver',
                'Only with this driver',
                'Not tried',
            ]),
            READINESS,
            pick('settings', 'Settings you changed for this game', [
                'Nothing, all as they came',
                'Console mode (docked or handheld)',
                'Resolution, its scale, or Dynamic resolution',
                'Upscaler or FSR sharpness',
                'Frame rate cap (not "Game owned")',
                'Hold 60 fps',
                'Frame generation',
                'Use fast cores',
                'RAM saver',
                'Advanced switches, Tester settings or extra environment',
                'Swap screens',
                'Mods (say which in "Anything else")',
            ], 'Pick all that apply, and give the values in "Anything else".', multiple=True, required=False),
            pick('controls', 'Controls used, if the problem is with controls', [
                'The device\'s own buttons',
                'A Bluetooth controller (Switch Pro, Xbox, DualSense, ...)',
                'A USB controller',
                'On-screen controls',
                'The device\'s gyro',
                'A controller\'s gyro',
            ], multiple=True, required=False),
            text('log', 'Log of the run', (
                "Right after the problem, before you start the game again: hold the game's cover › **Help** › **Share log…** and pick "
                "**Newest game run** when it asks, or Settings › Help › **Share log**. After \"The game stopped unexpectedly\", the dialog's **Share log** works too. Its "
                "file name starts with the game's title ID.\n"
                "Best: save the file, zip it and drag the .zip into this box. Or paste the whole log into the block below (it is collapsed in "
                "the issue), and keep the `<details>` lines.\n"), value=LOG_BLOCK, required=True),
            text('build_log', 'Build log, if the problem began after a build',
                 'When the game ran before and the problem began after it was built, prepared or updated again. ' + BUILD_LOG_HOW,
                 'Drag the build log .zip here'),
            save_zip('Save zip, to reproduce it', (
                "With your save, the problem can be played on another device instead of guessed at: most of all when it happens at a certain "
                "place or point in the game (for a crash before the title screen it is not needed). Back up right where the problem starts.\n")),
            line('save_from', 'From the save to the problem',
                 'Which slot or file to load and what to do from there. Say so if the save comes from another game version than the one '
                 'picked above, a console or an emulator.', 'Slot 2: walk north out of the village; it freezes on the bridge'),
            anything('The values of the settings you changed, the readiness report, a phone cooler or charger, other apps open, screenshots '
                     'or a short video (a link to YouTube or similar is fine).'),
            searched([
                ("The log is from the run with the problem, of this game (its file name starts with the game's title ID).", True),
                ("I built the game again after the last app update (its page › Build › Rebuild), or it was built with this version.",
                 False),
            ]),
            rules(),
        ],
    }


def build_problem():
    return {
        'name': 'Build problem',
        'description': 'Adding a game went wrong: the import, Prepare or the companion failed, stopped or never finished, or the app closed during it',
        'labels': ['bug'],
        'body': [
            md('Thanks for the report. A build is traced with its **build log**, so that field matters most. Most other fields are a pick '
               'from a list.\n'
               '**The game was built and then misbehaves** when you play? Use **Game problem**. **The game is not listed, has no Build '
               'button, or says Wrong version, File gone or Not Supported Yet**? Use **Setup or app problem**.\n'
               f'{NO_FILES} The build log holds none of them. {LANGUAGE}\n'),
            what('What you did and what you saw.'),
            line('message', 'The message on the card', 'Word for word, as the game\'s card or the Prepare card shows it.',
                 'Finding the shaders stopped'),
            pick('stage', 'Where it stopped', [
                'Importing (reading the NSP, XCI or dump folder)',
                'Converting the game\'s code',
                'Finding or translating the shaders',
                'Companion (downloading or installing it)',
                'It finished, but the card still asks to build or prepare',
                "I don't know",
            ], 'The step the card showed last, with its percentage in "What happened" if it had one.'),
            pick('outcome', 'What the build did', [
                'It failed with a message',
                'It stopped or paused, and Resume does not get further',
                'The progress stands still for a long time',
                'The app closed during it',
                'The device restarted, or got very hot',
                'Something else (say what in "What happened")',
            ]),
            OFTEN,
            REGRESSION,
            *game_fields('the one you built (another update means Build anyway)'),
            pick('source', 'What you built it from', [
                'An NSP',
                'An XCI',
                'A dump folder (exefs and romfs)',
                'A .nup package',
                'Something else (say what in "What happened")',
            ]),
            pick('mods', 'Mods', ['No mods', 'With mods (say which and their version in "What happened")']),
            pick('game_storage', 'Where the game files are', STORAGE),
            pick('build_storage', 'Where the build goes (Settings › Library › Build folder)', STORAGE),
            line('free', 'Free space before the build', 'Roughly, on the storage the build went to. The build log\'s summary has it too.',
                 '40 GB'),
            pick('other_apps', 'Other apps during the build', [
                'None, only Peanuts Native',
                'Some apps in the background',
                'Another game or an emulator',
                'I used the device for something else meanwhile',
            ]),
            release(),
            *DEVICE,
            READINESS,
            text('build_log', 'Build log', BUILD_LOG_HOW + (
                '\nIt holds the build\'s own log, its step logs, the job\'s state and a summary (the app, the device, memory, free space, and '
                'why Android ended the app if it did). Never keys, game files, `.nup` files or saves. If you tried again since, that is fine: '
                'the log keeps the recent tries one after the other.\n'), 'Drag the build log .zip here', required=True),
            anything('The readiness report, what you tried (Resume, Retry, Rebuild, a restart), whether another game builds, a screenshot of the '
                     'card.'),
            searched([("The build log is of this game (its file name has the game's title ID).", True)]),
            rules('I build from a dump of a game I own, made with my own console.'),
        ],
    }


def setup_problem():
    return {
        'name': 'Setup or app problem',
        'description': 'Keys, firmware, the game folder and library, storage, a GPU driver, a companion or mod install, saves, the second screen, '
                       'or the app itself',
        'labels': ['bug', 'app'],
        'body': [
            md('Thanks for the report. For a game that misbehaves while you play, use **Game problem**; for a build that fails, '
               '**Build problem**.\n'
               f'{NO_FILES} {LANGUAGE}\n'),
            pick('area', 'What it is about', [
                'Keys (prod.keys)',
                'Firmware',
                'The game folder or the library (a game is missing, has no cover, or its base, update or DLC is the wrong one)',
                'A cover says Wrong version, File gone or Not Supported Yet',
                'Storage (microSD, a USB drive, the build folder, file access)',
                'Installing or picking a GPU driver',
                'Installing or updating a companion',
                'Installing a mod',
                'Saves (Back up saves, Restore saves, Import save, or a save from an emulator)',
                'The second screen (which display shows what, Swap screens, an add-on screen)',
                'A warning that the device is too hot',
                'The app itself (it closes, a setting does not stick, the overlay, an app update)',
                'Something else',
            ]),
            what('What you did, step by step, and what you saw.'),
            line('message', 'The message the app shows', 'Word for word, for example the text on the Keys or Firmware row.',
                 'The importer does not accept these keys'),
            OFTEN,
            REGRESSION,
            line('firmware', 'Firmware version, for keys and firmware problems', 'As the Firmware row shows it.', '22.5.0'),
            pick('same_console', 'Keys and firmware, for keys and firmware problems', [
                'Both from my console, dumped at the same system version',
                'Both from my console, dumped at different times',
                "I don't know",
            ], 'Keys and firmware have to match: firmware newer than the keys cannot be read.', required=False),
            pick('storage', 'Storage involved', STORAGE, 'Pick all that apply.', multiple=True, required=False),
            line('game', 'Game, if one is involved', 'Its name, title ID and version, as its card or sheet shows them.',
                 'Super Mario Odyssey, 0100000000010000, 1.4.1'),
            release(),
            *DEVICE,
            *DRIVER,
            READINESS,
            text('log', 'Log or screenshots', (
                "Settings › Help › **Share log**, or a screenshot of the screen with the message. For storage problems, the folder's path as the app "
                "shows it. For the library, the folder tree as text (names only, never the files).\n"), 'Drag the log or screenshots here'),
            save_zip('Save zip, for a save problem', (
                "When a save does not back up, restore, import or load: the save it is about, so the same steps can be tried with it. A save "
                "from a console or an emulator: zip it as you tried to import it, and say where it came from in \"What happened\".\n")),
            anything('The readiness report, what you tried, anything that differs from a usual setup (a launcher, a custom ROM, a file '
                     'manager).'),
            searched(),
            rules(),
        ],
    }


def builder_problem():
    return {
        'name': 'Desktop builder problem',
        'description': 'Building a game on a computer (BUILDER.md) or another tool of the repository fails',
        'labels': ['bug'],
        'body': [
            md(f'Building on the device? Use **Build problem**. The desktop builder is described in [BUILDER.md]({REPO}/blob/main/peanuts-docs/development/'
               'BUILDER.md). A problem with Peanuts Native Builder, the official app for Windows and Linux, goes to '
               '[its own issues](https://github.com/davdxpx/peanuts-native-builder/issues).\n'
               'Give paths only as far as they matter, and never attach game files, keys or anything the builder extracted from a game. '
               f'{LANGUAGE}\n'),
            what('What you ran and what happened.'),
            pick('os', 'Computer', ['Linux', 'macOS (Apple silicon)', 'macOS (Intel)', 'Windows', 'Windows with WSL', 'Something else']),
            line('os_version', 'System version', 'For example the distribution and its version.', 'Ubuntu 24.04'),
            line('source', 'Source', 'The release or the commit you built from (git rev-parse --short HEAD).', f'v{current()} or 04cad56'),
            line('command', 'Command', 'The command line as you ran it.', 'peanuts/scripts/peanuts-build.sh "Game.nsp" "Game-update.nsp" --push',
                 required=True),
            line('tools', 'Tool versions', 'Python, .NET and whatever else the failing step uses.', 'Python 3.14.0, .NET 10.0.100'),
            line('game', 'Game, if one is involved', 'Its name, title ID and version.', 'Super Mario Odyssey, 0100000000010000, 1.4.1'),
            pick('device_push', 'The device, if the build is pushed to one', ['No device involved', 'AYN Thor', 'Another device (say which below)'],
                 required=False),
            text('output', 'The output', 'The whole console output of the failing step, from its start.', value=LOG_BLOCK, required=True),
            anything('What you tried, a survey report, anything that differs from BUILDER.md\'s setup.'),
            searched(),
            checks('rules', 'Rules', [('I am not attaching, offering or linking game files, keys, firmware or anything extracted from a game.',
                                       True)]),
        ],
    }


def feature_request():
    return {
        'name': 'Feature request',
        'description': 'Suggest something the app could do: performance, picture, controls, the second screen, the library, builds, mods, '
                       'saves and more',
        'labels': ['feature-request'],
        'body': [
            md('One idea per post: it is easier to discuss and to close when done. First search the open issues, and add a 👍 to an existing '
               f'one instead of a new one. {LANGUAGE}\n'),
            pick('area', 'Area', [
                'Frame rate, speed or frame generation',
                'Picture: resolution, upscaling, HDR, effects',
                'Controls, gyro, controllers or on-screen layouts',
                'The second screen or companions',
                'The library, game formats or importing (for example compressed games)',
                'Builds: speed, storage, the build folder',
                'Mods',
                'Saves',
                'GPU drivers',
                'Online or local multiplayer',
                'The app\'s screens and settings',
                'Building on a computer (the desktop builder)',
                'Something else',
            ]),
            text('idea', 'The idea', 'What the app should do, as you would use it.', required=True),
            text('why', 'Why', 'What it would make possible or easier, and for which games or devices.'),
            line('device', 'Your device', 'If it matters.', 'AYN Thor Pro'),
            anything('How another app does it, a sketch or a screenshot, details of how it should behave.'),
            checks('checks', 'Before sending', [('I searched the open issues, and this is not one of them.', True)]),
            checks('rules', 'Rules', [("My post has no game files, keys, firmware or links to them, and doesn't ask for any.", True)]),
        ],
    }


def host_gap():
    return {
        'name': 'Core fix request',
        'description': 'A game works only with a profile key or option (for example core_preempt). Ask for the fix in the core so '
                       'every game gets it',
        'labels': ['host-gap'],
        'body': [
            md('A game profile makes a game better than on the console; it should never be what makes the game work. When a game needs a key '
               'or a DM_ switch to draw or run correctly, the cause is in the shared core, and this form asks for that fix so every game gets it '
               '(peanuts-docs/project/ARCHITECTURE.md). You can keep the key in your profile pull request meanwhile: link this issue in it. The '
               'maintainer reads these in the triage pass. '
               f'{LANGUAGE}\n'),
            line('game', 'Game', 'Its name, title ID and version, as its card or sheet shows them.', 'Super Mario Odyssey, 0100000000010000, 1.4.1',
                 required=True),
            line('workaround', 'Key or switch that makes it work', 'The game.tsv key or DM_ switch, and its value.', 'core_preempt lock',
                 required=True),
            text('without', 'What happens without it', 'What you see or hear, and where in the game.', required=True),
            line('device', 'Device and GPU driver', 'Device, chip, Android version, and the driver (Turnip and its version, or the system driver).',
                 'AYN Thor Pro, Snapdragon 8 Gen 2, Android 13, Turnip 27.0.0-R2', required=True),
            line('pr', 'Profile pull request', 'Its number, if there is one.', '#1234'),
            text('log', 'Log, if you can', 'Drag in the log of a run without the key: hold the game\'s cover › **Help** › **Share log…** and pick **Newest game run** when it asks.'),
            checks('rules', 'Rules', [("My post has no game files, keys, firmware or links to them, and doesn't ask for any.", True)]),
        ],
    }


def question():
    return {
        'name': 'Question, device report or development topic',
        'description': 'Ask how something works, tell how a game runs on your device, or discuss how to build or contribute something',
        'body': [
            md('For a problem, use **Game problem**, **Build problem**, **Setup or app problem** or **Desktop builder problem**: their logs '
               'and details are what a problem is traced with. For a wish, **Feature request**; requests for new games are not accepted.\n'
               '**No game files, keys, firmware or links to them**: don\'t share them, offer them or ask where to get them. Peanuts Native '
               f'works with your own dump of a game you own. Posts that break this are edited or removed. {LANGUAGE}\n'),
            pick('kind', 'What is this?', [
                'A question about using Peanuts Native',
                'A device report: how a game runs on my device',
                'A development topic (how to build, change or contribute something)',
                'A mistake in the README, the FAQ or the wiki',
                'Something else',
            ]),
            text('body', 'Your post', 'What you want to know or tell, and why. For a device report: the game and its version, the device, the '
                                      'driver, the settings and how it runs. For development, the part of the code you are looking at and '
                                      'what you have read or tried so far.', required=True),
            line('context', 'Device, app version and game, if they matter', placeholder=f'AYN Thor Max, Peanuts Native {current()}, Mario Kart 8 Deluxe'),
            text('links', 'Logs, screenshots or links', 'Anything that goes with the post.'),
            checks('rules', 'Rules', [("My post has no game files, keys, firmware or links to them, and doesn't ask for any.", True)]),
        ],
    }


def with_notice(make):
    """The form, its first text block starting with NO_REQUESTS (so the notice is the first thing a form shows)"""   # PEANUTS: owner 2026-11-26
    def made():
        f = make()
        first = f['body'][0]['attributes']
        first['value'] = NO_REQUESTS + '\n' + first['value']
        return f
    return made


FILES = {
    '1_game_problem.yml': with_notice(game_problem),
    '2_build_problem.yml': with_notice(build_problem),
    '3_setup_problem.yml': with_notice(setup_problem),
    '4_builder_problem.yml': with_notice(builder_problem),
    '5_core_fix_request.yml': host_gap,
    '6_feature_request.yml': with_notice(feature_request),
    '7_question.yml': with_notice(question),
}


# ---- YAML ----

def q(s):
    return json.dumps(s, ensure_ascii=False)


def block(lines, key, s, indent):
    lines.append(' ' * indent + f'{key}: |')
    for ln in s.rstrip('\n').split('\n'):
        lines.append((' ' * (indent + 2) + ln) if ln else '')


def render(form):
    out = ['# Written by peanuts/scripts/issue_forms.py: change that script, then run it.', f'name: {q(form["name"])}',
           f'description: {q(form["description"])}']
    if form.get('labels'):
        out.append('labels: [' + ', '.join(q(x) for x in form['labels']) + ']')
    out.append('body:')
    for e in form['body']:
        out.append(f'  - type: {e["type"]}')
        if 'id' in e:
            out.append(f'    id: {e["id"]}')
        out.append('    attributes:')
        for k, v in e['attributes'].items():
            if k == 'options':
                out.append('      options:')
                for o in v:
                    if isinstance(o, dict):
                        out.append(f'        - label: {q(o["label"])}')
                        if o.get('required'):
                            out.append('          required: true')
                    else:
                        out.append(f'        - {q(o)}')
            elif isinstance(v, bool):
                out.append(f'      {k}: {"true" if v else "false"}')
            elif '\n' in v:
                block(out, k, v, 6)
            else:
                out.append(f'      {k}: {q(v)}')
        if e.get('validations'):
            out.append('    validations:')
            out.append('      required: true')
    return '\n'.join(out) + '\n'


def main(argv):
    check = '--check' in argv
    bad = []
    for name, make in FILES.items():
        path = FORMS / name
        want = render(make())
        if check:
            if not path.is_file() or path.read_text(encoding='utf-8') != want:
                bad.append(name)
        else:
            path.write_text(want, encoding='utf-8', newline='\n')
    extra = sorted(p.name for p in FORMS.glob('*.yml') if p.name != 'config.yml' and p.name not in FILES)
    if extra:
        print('forms this script does not write: ' + ', '.join(extra))
        return 1
    if bad:
        print('out of date (run python3 peanuts/scripts/issue_forms.py): ' + ', '.join(bad))
        return 1
    print('issue forms: ' + ('up to date' if check else 'written') + f' ({len(FILES)})')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
