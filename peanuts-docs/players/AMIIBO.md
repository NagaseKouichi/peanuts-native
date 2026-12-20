# amiibo

Games that read amiibo find one on Peanuts' virtual stand: a player places one of their own amiibo, or one of the app's list, and the game reads it as
it reads a figure on a console's NFC reader. GitHub issue #582.

## On only where the player turns it on

amiibo is off by default. **Settings › Users › amiibo** turns it on for every game, and a game's own **amiibo** switch in its Game options
(shown for a game AmiiboAPI lists, or one seen opening nfp while amiibo was on for it) turns it on or off for that game alone; the game's own switch
comes first. A change counts from the game's next start (`dev.peanuts.amiibo.AmiiboSwitch`, its own prefs file `peanuts_amiibo`).

- A game started with amiibo on gets `PN_AMIIBO=1`. The host's loader then resolves the game's `nn::nfc` and `nn::nfp` imports to
  `dm/peanuts/peanuts_amiibo.c` before its own take-over table (`dm/host/loader.c` `force_lookup`, one marked hook under the compile-time `PN_AMIIBO`
  of `android/host/CMakeLists.txt`). The file's take-overs sit in a table of their own (the section `pnamiibo`), so `hle_sdk16.c`'s block stays in the
  host unchanged; the loader's own duplicate check only looks inside one table.
- Every other game gets `hle_sdk16.c`'s nfc and nfp block, exactly as without amiibo: NFC reported off by `nn::nfc`, `nn::nfp` with no tag. Peanuts'
  stand is not reached: no helper thread starts, nothing is read or written, and the launcher's amiibo answers refuse (`enabled=0` in the status).

## How a game sees it

With amiibo on, the SDK's `nn::nfp` calls are taken over by `dm/peanuts/peanuts_amiibo.c` in place of `hle_sdk16.c`'s block. The take-over sits above
the NFC service and above the figures' encryption: a game asks for plain structures and gets them from what the app hands over.

| Call | Answer |
|---|---|
| `ListDevices`, `GetNpadId` | one NFC device on the connected controller |
| `StartDetection` | the device searches (state 1); the app sees the search (`Bridge.amiiboStatus`) |
| an amiibo placed | state 2, the activate event signalled |
| `GetTagInfo` | the tag's UID (7 bytes), NFC-A, type 2 |
| `Mount` | state 4 |
| `GetModelInfo` | from the amiibo's ID: the character as the ID's bytes hold it, variant, type, model number, series |
| `GetCommonInfo` | last write, write count, area size 0xD8 |
| `GetRegisterInfo` | the player's Mii as the owner (the picture's Mii of the user the game started with), the character's name as nickname |
| `OpenApplicationArea`, `GetApplicationArea`, `SetApplicationArea`, `Flush` | this game's area, kept by Peanuts per access ID |
| `CreateApplicationArea`, `RecreateApplicationArea` | written at once |
| `Unmount` | state 2; a second later the tag leaves the stand on its own (state 3, the deactivate event) |
| `StopDetection` | state 0; a tag on the stand leaves it |
| amiibo settings applets | end at once: already registered, nothing to erase or restore |
| `nn::nfc::IsNfcEnabled` | on |

Each game gets an area of its own on an amiibo (its access ID), as Ryujinx keeps them: there is no "data of another game" step, and resetting one
game's data leaves the others'.

## What the app keeps

- `res/raw/amiibo_db.tsv` (peanuts source set): every amiibo of [AmiiboAPI](https://github.com/N3evin/AmiiboAPI) (MIT, Copyright (c) 2017 Nevin Vu)
  with its name, series and type, and what each does in which Switch game, offline. `peanuts/scripts/amiibo-db.py` makes it from a pinned commit.
- `files/amiibo/own/<ID>-<UID>/`: one of the player's amiibo. `tag.txt` (ID, UID, from a file or the list), `placed.tsv` (per game: how often, when
  last), and what the host writes: `area-<access ID>.bin` with the game's title ID beside it (`.title`) and `common.txt` (writes, last written).
- `files/amiibo/games.txt`: games seen initializing nfp while amiibo was on for them, so their page shows the amiibo area though AmiiboAPI does not
  list them.

- `cacheDir/amiibo/<ID>.png`: pictures, downloaded from AmiiboAPI's images on GitHub (raw.githubusercontent.com) only when a page shows the amiibo,
  and kept; only once the player has turned them on (Settings › Users › amiibo pictures, off by default) and while amiibo is on, in Settings or for a
  game (`AmiiboSwitch.picturesOn`). Otherwise, or offline, each amiibo shows as Peanuts' own card and nothing is downloaded. A download that gets no
  answer at all (offline, a captive network) pauses every download for five minutes (`cacheDir/amiibo/.offline`), so a page's other pictures do not
  each wait their own timeout.

An imported `.bin` gives its ID (plain at 0x54) and its UID (the first pages). Everything else in a dump as a reader takes it from a figure is
encrypted and is not read: the game data the figure carries stays in that file, and the import's line
and the amiibo's page say so. A decrypted dump (the plain form other emulators read as well; `AmiiboBin` knows it by the tag's fixed bytes at 4 and
0x28) also brings its game data: its area (0xD8 bytes at 0xDC) is kept as `area-<access ID>.bin` (its access ID at 0xB6), with no `.title`, and a game
that opens that access ID reads it, as it reads the figure on a console. Peanuts' own data for that access ID is never replaced by a file imported again;
removing the amiibo and importing it again starts over from the file. Nothing is written back to the player's file. No keys of any kind are asked for, read or shipped.
The host logs the game data an amiibo brings when it is placed (`amiibo: <key> placed (...); game data on it: <access IDs>`, or `no game data on it`)
and each area a game opens or does not find (`amiibo: area <access ID> opened`, `amiibo: no area <access ID> on it`).

## The game page

A game that uses amiibo has an amiibo tile (after Controls). Its area starts with the game's amiibo switch (the same as in its Game options; the tile says
"Off for this game" while it is off), then shows the player's own amiibo that fit the game, then every amiibo that fits it, each with its picture once the
player has turned the pictures on (Settings › Users › amiibo pictures, off by default) and as Peanuts' own card until then,
searches all of them, and imports .bin files, folders and ZIP packs. An amiibo's page says what it does in this game and whether the game keeps data on
it, and resets that game's data (Reset game data) or removes the amiibo from the player's own.

## In game

In a game amiibo is on for, the quick menu has an amiibo tab when the game uses amiibo; its rail item lights up while the game looks for one. The app
reads the stand only while the game has its amiibo library open: a thread sleeps in the host until nfp's Initialize or Finalize
(`Bridge.amiiboWaitLib`), and only in between is the stand read, every 150 ms while the game is in front. In a game amiibo is off for, nothing of this
starts. After the game has looked for 0.4 s,
once per search, a card slides in over the game (Suggest, the default): one of the player's own that fits, or the last placed in this game, with A Place
and B Not now; a short row of several; or Choose an amiibo, which opens the tab. B closes the card and the game goes on looking. "When a game looks for an
amiibo" in the tab also offers Only light up this tab and Place my last one at once. A placed amiibo comes with a short show (about
2.3 s: the peanut cracks on the stand and the amiibo's picture, or Peanuts' own card offline, rises out of it, then stands with the line "On the stand" and its name for a good
second; no title beside amiibo; any button skips it), and the game gets the tag when the peanut cracks. With the pictures off there is no show, and the game gets the
tag at once. Placed from the tab
while the game does not look, it is ready for the next search.

## Control

`adb shell am start -n <package>/dev.peanuts.ctl.Command -e cmd game -e do amiibo -e value <status | off | ID | own:<ID>-<UID>>` (CONTROL.md).
