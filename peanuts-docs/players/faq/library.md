# Your library

This page covers how the app finds your games, what the covers on Home say, which game versions it builds, and how to keep
games on a microSD card or free up storage. How a game is built is on [Building games](building.md).

## Finding your games

### Where does the app look for my games?

In every folder listed in Settings › Library: each **Game folder**, **Update and DLC folder** and **Build folder**, and in
each of them up to two folders deep. It finds `.nsp`, `.xci`, `.nsz`, `.xcz` and `.nup` files and dump folders. A dump folder
can be in any of these layouts:

- the dump tools' layout, with `base/` and `updates/<version>/`;
- the console's layout as OunceCake serves it, `base/program/0/`;
- one version's folder, with `exefs` and `romfs` at its top. Its `exefs` must hold the game's whole code: `main`, `main.npdm`
  and `sdk`.

A dump folder's version is its `updates/<version>/`, else the version its `main` was built for, so a game updated on a PC
shows as that update. Build starts from `base/` or `updates/<version>/` only: for one version's folder, make a folder named
`base` in it, move `exefs` and `romfs` into it, then tap **Rescan**.

Updates and DLC are matched to their game by title ID, wherever they are in these folders. A file deeper than two folders is
not found: move it up, or add its own folder in Settings › Library.

The app skips mods made for other emulators: folders named `mods`, `load` or `atmosphere`, and a version's folder whose
`exefs` lacks `main`, `main.npdm` or `sdk`. To use a mod here, add it on the game's page: see
[Mods and cheats](mods-and-cheats.md).

When Home says "No games found in …", put your files in that folder, then tap Settings › Library › **Rescan**. **Rescan**
reads every folder again, for games you added or removed while the app was open. When Home shows **Allow file access** above
the games, tap it and allow the app in Android's settings: dump folders need it, `.nup` files do not. A game that still does
not show is on [Library and files](../troubleshooting/library-and-files.md).

### Can I use several game folders?

Yes, and several folders for updates and DLC, and several build folders, for example one on internal storage and one on the
microSD card.

1. Open Settings › Library and tap **Add folder**.
2. The sheet asks "What is in the folder?": tap **Games**, **Updates and DLC** or **Builds**.
3. Pick the folder in Android's folder picker.

The sheet comes back with the folder under **Added**, and **Add another** has a button for each kind, so you can add the next
folder at once. Tap **Done** when you have them all. A folder must be on the device's storage or its SD card: a folder of a
cloud provider is refused.

Every folder is a row of its own in Settings › Library. Tap a row to see what the library found in it:

- **Remove** takes the folder off the list. The files in it stay where they are, and its games leave Home until you add it
  again.
- **Make default**, on a build folder that is not the first one: new builds go there.

The same sheet adds a **Frontend pictures** folder (covers and banners from ES-DE or Cocoon, see
[Can I choose my own cover?](#can-i-choose-my-own-cover)) and a **Frontend** folder for launchers
([Launchers](../LAUNCHERS.md)).

Without a build folder, a game you build from an NSP or XCI gets its `.nup` in a folder named after the game, inside the game
folder that holds its file.

### Can I build from NSZ or XCZ files?

Yes. Files compressed with nsz (`.nsz`, `.xcz`) build like `.nsp` and `.xci`, also mixed with them: a compressed base with an
uncompressed update, for example. You do not need an uncompressed copy of the game.

- The import rebuilds each compressed part of the game and checks it against the checksums the game's own files carry
  before it writes the `.nup`. A damaged or incomplete file stops the build with its name, and nothing is changed: copy or
  compress the file again, or build from the uncompressed file.
- A file compressed as one solid stream is unpacked first into a temporary file beside the `.nup`, which is deleted when the
  import ends. It needs about the game's size in extra free space while the import runs. The **Space** row of the game's
  **Build** area counts it: "About … of it only while the compressed game is unpacked."
- A file compressed in blocks is read where it is and needs no extra space.
- When the library finds both the `.nsp` and the `.nsz` of the same game, it uses the `.nsp`.
- A file compressed with settings the app cannot read stops with a message that says so: compress it again with nsz's
  default settings, or build from the uncompressed file.
- The keys are your own `prod.keys` and the file's ticket, as for an `.nsp`.
- **Load NSP / XCI directly** does not apply to them: compressed files are always imported into a `.nup`.

### How do updates and DLC work?

Put them in a game folder, or add the folders they are in with Settings › Library › **Add folder** › **Updates and DLC**.
They are matched to their games by title ID.

Tap the cover of a game that is not built: its page opens at its **Build** area, where **Game files** has a card each for
**Base**, **Update** and **DLC**.

- **Update** shows the update the build takes: the newest one found, unless you chose another. **Choose another** (or
  **Choose**, when no update goes in) lists every update found, each marked recommended, supported or untested for this app version, and **No update** (the base game
  alone). **Pick a file…** takes an update from elsewhere. With no update found, the card's **Choose** opens the file picker
  at once.
- **DLC** shows the DLC found. **Choose** opens **DLC that goes in**, where you can leave some out, and **Add a file…** adds
  one from elsewhere. With no DLC found, the card's **Add** opens the file picker.

This works for one file that holds the game, its update and its DLC too: what you leave out does not go into the build, and
the file stays as it is. A picked file must be on the device's storage: "Pick the file from the phone's storage (not Recent
or a cloud provider), so the app can open it by its path."

When the game's `.nup` was made with another choice than the one on its cards, the yellow **Build** button says "Imports the
game files again first". For a game that is built, the way to change what its `.nup` holds is
[Import again](building.md#what-is-import-again-and-when-do-i-need-it).

### A built game says an update was found. What do I do?

For a game built into a `.nup`, the cover tells you when the library found a newer update this app version builds, or DLC the
`.nup` does not hold yet: a yellow arrow mark, and "Update 3.0.4 found" or "An add-on found" in its words. A tap asks first:

- **Build** takes them in with Import again.
- **Play** plays the game as it is.
- **Not now** asks no more for these. The mark turns pale and the words end in "for later". A newer find asks again.

Nothing is built without your tap. Such a build keeps what did not change since the game's last build (its shaders, its code,
the game files the shader search read) and makes only the rest, so it takes a fraction of a first build. Its ready message
says what came from earlier builds. Later, while the device charges and no game runs, the app checks the shaders it kept
against a translation made from the start.

The game's **Build** area shows the same find as a card, with **Build with update …** (or **Build with it** for DLC alone) and
**Not now**.

### Can I build on a microSD card?

Yes. Add a build folder on the card: Settings › Library › **Add folder** › **Builds**. The first build folder is the default:
tap another one's row and **Make default** to change it. The library finds the games in every build folder too.

To choose for one game: in its **Build** area, under **Where and how**, tap **Destination**. **Build destination** lists the
default first, then every build folder, and **Add folder…** adds another. The game's new `.nup` and its pack go into a folder
named after its title ID in that build folder. Your game files can be in a game folder on the card too.

### What happens when I remove the microSD card?

- Built games on the card leave the grid at once. Nothing is deleted: a button beside the tabs says how many are hidden, for
  example "2 hidden", with **Show**, which shows them again.
- Games on the card that are not built yet are simply not found.
- Put the card back and tap Settings › Library › **Rescan**. The games return.

Do not remove the card during a build or while a game from it runs. A build whose build folder cannot be reached stops with
"The game's build folder cannot be reached. Connect its storage again, or pick another Build destination, then tap Retry."

## Covers and labels

### What do the labels on a cover mean?

Each cover carries one mark at its top right. The words for it show where there is room: in the **Compact** view, on the line
under the large cover in **Row** and **Carousel**, on the card of a dual-screen device's bottom screen, and for TalkBack.

| Mark | Words | Meaning |
|---|---|---|
| A green check | **Ready** | Built. Tap the cover to play. |
| A yellow tool | **Build needed** | Found in your folders, not built yet. A tap opens its **Build** area. |
| A red folder | **File gone** | A file of this game is no longer where the app found it. See [What does "File gone" mean?](#what-does-file-gone-mean) |
| Red layers | **Wrong version** | This app version does not build the version you have. See [What does "Wrong version" mean?](#what-does-wrong-version-mean-and-how-do-i-fix-it) |
| A yellow pill with a hammer and a percentage | **Building** and its percentage | A build runs. A tap opens the Builds page. |
| An hourglass and a number such as "#2" | "Queued, 2 of 5" | It waits in the build queue; the number is its place. |
| A red square | **Build stopped** | The build failed or was stopped. A tap opens the Builds page, which says why and what helps. |
| A yellow arrow | "Update 3.0.4 found", "An add-on found" | A newer update or DLC is beside a built game. See [A built game says an update was found](#a-built-game-says-an-update-was-found-what-do-i-do). |
| A yellow arrow | "A fix is ready" | A newer build kit changes how the game is built. See [Building games](building.md). |
| The **NO SUPPORT** tape across a grey cover | **Not Supported Yet** | This app version has no profile for the game. See [What does "Not Supported Yet" mean?](#what-does-not-supported-yet-mean-and-what-can-i-do) |

Two more marks can show beside the state:

- **New**, a small yellow pill at the top left: the library found the game less than two weeks ago and it was never started.
- A green badge with two bars at the bottom right: a dual-screen companion is installed for the game.

A game built with an unsigned build kit says **Unsigned kit** in its words, or **Needs a signed kit** once unsigned kits are
off again: see [Building games](building.md#can-i-use-a-build-kit-that-is-not-from-the-releases).

A tap on a cover plays a ready game, opens the Builds page for one that builds or waits, and opens the game's page otherwise.
A long press (or Y on a controller) opens the game's page.

### How do I find and sort my games?

The tabs above the covers are **All**, **Building**, **Ready**, **Build needed** and **Not Supported Yet**, each with its
count. A tab shows only for a state that has games, **Building** only while something builds, and there are no tabs at all
when every game is in one state. **File gone** and **Wrong version** games are under **Build needed**. With a controller, L
and R step through the tabs.

The library's buttons are at the start of the bar at Home's top right, or on a phone held upright in the dock at the bottom. In
the bar each button is an icon: with a controller, the button you move to shows its name under the bar; with a finger, hold it.

- **Find** searches by name. **Find** and **Sort** show once you have two games.
- **Sort** orders the games by **Last played** (the default), by name from A to Z, by **Recently added** or by **Play time**.
  Recently added goes by when the library first found the game (for a game it had before, the time of its file), so
  importing a game again does not move it.
- **View** changes how Home shows the covers: **Grid**, **Row**, **Compact**, **Carousel** or **Covers**. Hold it to choose.
- **Build all** shows while some game needs a build: see [Building games](building.md#can-i-build-several-games-one-after-the-other).

In **Sort**, **Keep Ready, Build needed and Not supported yet apart** is on by default: **All** shows the ready games first,
then the ones that need a build, then the unsupported ones, each in the chosen order. Off, **All** is one list. Games that
build stay at the top either way. The app remembers your choice.

### A built game has no cover, only a letter. How do I get it back?

The app keeps a game's cover from the first place that has one: a picture already kept, a `.png` beside the game's `.nup`, the
cover inside the `.nup`, then the game's NSP or XCI and its updates. A `.nup` the app makes now carries the cover inside it,
so the cover stays when the original file is gone and the app's data is cleared. A `.nup` made by an older version of the app
may have none.

For such a game whose original was deleted, put the original NSP or XCI, or one of the game's updates, into a game folder once
and tap Settings › Library › **Rescan**. The cover is then kept beside the `.nup`, and you can delete the original again.
[Import again](building.md#what-is-import-again-and-when-do-i-need-it) also makes a new `.nup` with the cover in it. Or choose
a picture yourself: see the next question. The game plays the same either way.

### Can I choose my own cover?

Yes, for a built game. Hold its cover to open its page, open **Game options**, and under **Pictures** tap **Cover** ›
**Choose a picture…**. **From the game** brings the game's own cover back. **Banner** sets a wide picture that Game art shows
behind both screens. The pictures stay in the app and only change how the game is shown.

With a **Frontend pictures** folder (Settings › Library › **Add folder** › **Frontend pictures**, the folder your frontend
downloaded its media into), each game takes its cover and banner from ES-DE or Cocoon. **Fetch from the frontend again**
takes them anew after you chose your own.

## Versions

### How do I read the version numbers?

The app writes a game version as the game's own number, such as 1.2.0, where the game's profile names it, and otherwise as a
short number such as v5.

- v0 is the base game with no update.
- The short number counts the game's updates. It is not the game's own version number.
- Dump tools and file names often show the long form, for example `v327680`. Divide it by 65536 to get the short form:
  327680 is v5, 1507328 is v23.

Settings › About › **Games** lists the games this app version includes. Open one: **What you need** names the base game and
the updates it builds, with their title IDs.

### What does "Wrong version" mean, and how do I fix it?

Every supported game has a profile, and the profile lists the game versions this app builds. The app compares the version the
build would use, the update on the game's **Update** card or else the base game, with that list. **Wrong version** means
your version is not on it.

Tap the cover. In the **Build** area, the card of the version that goes in (**Update**, or **Base** without an update) carries
a mark:

- **Recommended** with a green check: the version the build is made for.
- **Supported, slower first build**: supported, but its first build looks at every shader.
- **Untested**: not on the list. The yellow **Build** button is off and says "Untested game version".

The usual causes and their fixes:

| Cause | How it looks | Fix |
|---|---|---|
| No update file was found | **Update** reads **None found** | Put the update dumped from your own console in a game folder or an update and DLC folder, then tap **Rescan**. Or tap the **Update** card's **Choose** and pick the file. |
| The update is in a folder the app does not read | The same | Add its folder with Settings › Library › **Add folder** › **Updates and DLC**, or pick the file on the **Update** card. |
| Your update is newer or older than the supported ones | **Untested** on the **Update** card | Use an update the app builds, dumped from your own console: **Choose another** marks each one found. If the base game itself is a supported version, choose **No update**. |
| Your keys are not added yet | Every version reads v0 | Add your keys in Settings › Console › **Keys**, then tap **Rescan**. |

When it is fixed, the card says **Recommended** or **Supported, slower first build**, and the yellow button reads **Build**.
Settings › About › **Games**, then the game, names the updates under **What you need**.

### What does Build anyway do, and what can go wrong?

For a version that is not on the list, the **Build** area's **More ways** has **Build anyway**. It asks first (**Build
anyway?**), names the versions this app builds, and then builds without the version check:

- The game may not start, may crash, or may draw parts wrongly.
- The first build is slower, because it looks at every shader.
- Your game files and saves do not change.

It is a try, not a supported path. If it fails, use a supported update and build again. When you report a problem with a game
built this way, say so. **Build all** leaves such a game out: its page asks first.

## Games the app cannot build

### What does "Not Supported Yet" mean, and what can I do?

Every game needs a profile, which the app carries or its build kits bring. This app version has none for that game, so it
cannot be built or played. Its cover is grey under the **NO SUPPORT** tape, and a tap opens its page, which says why. Most
often that is "This app version does not include … Install an app version that includes it." When your files hold only the
Switch game of a game this app runs as its Nintendo Switch 2 Edition, the page says so: dump the game again with its upgrade.

- To see which games this version includes: Settings › About › **Games**. Its filters show **All**, the games new in this
  version, and those **With a dual-screen companion**.
- Look for a newer app version: Settings › App › **Check for updates**, or the project's releases page. See
  [Updating the app](updates.md).
- A game whose profile needs no code of its own can also come with the releases' build kits, without an app update. It shows
  from the next start of the app.
- If no version includes it, wait for a later version. Requests for new games, other versions or DLC are not taken as
  issues: the [Supported games](../../../README.md#supported-games) list says what the app runs.

How the three labels differ:

| Label | The problem | Can you fix it? |
|---|---|---|
| **Not Supported Yet** | The app has no profile for the game. | No. Only a newer app version or build kit can. |
| **Wrong version** | The app supports the game, but not the version you have. | Yes: use a supported update, or try **Build anyway**. |
| **File gone** | The app supports the game, but a file it found is missing now. | Yes: put the file back, or pick it again. |

### What does "File gone" mean?

The base game, or the update the build would take, was in your folders when the app found it and is not there now. Typical
causes: the file was moved, renamed or deleted, or the microSD card was removed. For a game read straight from its NSP or XCI
files ([Load NSP / XCI directly](#can-i-play-my-nsp-or-xci-files-without-a-nup-copy)), one of those files is missing.

1. Put the file back, or insert the card.
2. Tap Settings › Library › **Rescan**. If the folder itself moved, add it again with Settings › Library › **Add folder** and
   remove the old row.
3. For an update, you can also pick the file again with the **Update** card's **Choose another**.

Until then the yellow **Build** button is off and says "Pick the file again first", or "Put the missing NSP/XCI file back
first" for a game read straight from its files.

A built game outside your folders asks **Game file gone** when you tap it, with **Pick it again**, **Remove** and **Cancel**.
**Remove** takes the game off the list only. When the app has All files access and the file of a built game is confirmed
missing at two checks at least a minute apart, the app takes the game off Home by itself. Your saves, the game's pack and your other files are kept either way,
and the game comes back when a scan finds its file again.

### Which games are supported?

The [Supported games](../../../README.md#supported-games) table of the project's README lists every game, with the game
version each one builds. Settings › About › **Games** lists the games of the app you have installed. A game's page there has
**What you need**, **How it runs**, **Supported** and **Known issues**.

## Storage

### How do I free up storage?

- Settings › Library › **Free up space** lists the original NSP and XCI files of games already built into a `.nup`. Each one
  is deleted only after its own question (**Delete the original dump?**). The game keeps playing from its build, with its
  saves and its cover. Keep the original if you will add a later game update: an update can only be applied to the original.
- Settings › Library › **Storage** finds leftovers and old files the app no longer needs and removes the ones you tick. Saves
  are never listed.
- A game imported with an update by version 0.1.6 or older: **Import again** makes its `.nup` smaller, see
  [Why is a `.nup` smaller since 0.1.7?](#why-is-a-nup-smaller-since-017)
- **Load NSP / XCI directly** makes no `.nup` copy at all: see the next question.

### Can I play my NSP or XCI files without a `.nup` copy?

Yes. Turn on Settings › Library › **Load NSP / XCI directly** (it is off by default). A build of uncompressed NSP and XCI files
then reads them where they are and makes no `.nup` copy, which saves gigabytes. The game's **Base** card reads **Direct
NSP/XCI**.

- The original files must stay where they are, and your keys must stay in the app at every start.
- NSZ and XCZ files are still imported into a `.nup`.
- A direct build takes the newest update and every DLC in the files. When you chose an older update, no update, or left DLC
  out, the build imports a `.nup` instead.
- Turning the setting off changes only new builds.
- **Free up space** never offers a file that such a game reads.

### Why is a `.nup` smaller since 0.1.7?

With an update, the `.nup` holds the update alone. The update already carries the whole game, so the base game inside was a
second copy. A game whose data is one big file the update changes is about half the size: Yoshi's Crafted World went from
11.34 GB to 5.67 GB. An older `.nup` keeps working as it is. To get the smaller file, tap **Import again** in the game's
**Build** area: it needs the base game's NSP or XCI and the update again, and builds the game again. Such a `.nup` plays its
update only, not the base game: to build a game's base version, build it with **No update**.
