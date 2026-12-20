# Mods and cheats

How to add mods and cheats to a game, turn them on and off, and what the app does with them: the build with mods for mods that
carry code, mod kits for a mod made for another version of a game, and cheats after a game update. Labels in **bold** are the
words the app shows.

## Mods

### What kinds of mods work?

Mods you have as files on this device. A mod can carry `romfs` file replacements, cheats, `exefs` code, and code patches: `.ips`,
`.ips32` and the emulators' `.pchtxt` text patches, in `exefs_patches` or beside the code in `exefs`. A `.pchtxt` works as it is,
without turning it into an IPS patch first: the app applies its `@enabled` patches to the build its `@nsobid-` line names.

The app reads a mod in these layouts, as a folder or as a zip:

- Atmosphère: `atmosphere/contents/<title ID>/` with `romfs`, `exefs` or `cheats` in it, and patches in
  `atmosphere/exefs_patches/<name>/`.
- The mod's own folder with `romfs` or `exefs` inside, or a folder that holds one such folder, as Yuzu and Eden keep mods. The inner
  folder's name becomes the mod's name.
- Ryujinx: `mods/contents/<title ID>/<mod>/`, with one mod in it.

A mod for one of the game's DLC keeps its files in a folder named after the DLC's title ID (for Fire Emblem: Three Houses,
`010055D009F78000`, its second DLC is `010055D009F79002`). The app installs those files for that DLC, and the mod's row says
**DLC 2 files**, with the DLC's number. They are read when the game opens that DLC, never in place of the game's own files.

A mod whose zip has other folders beside `atmosphere/`, such as Cobalt's `engage/` for Fire Emblem Engage, keeps them as files of
the game's SD card, and its row says **SD card files**. A zip with nothing but such folders installs the same way: Cobalt's mods,
made to be extracted to the card's root (`engage/mods/<name>/`). The game sees these files only when its code opens the SD card,
which mods with code do, and what the game writes there goes into its own SD card folder. A plugin among them (an `.nro` file)
makes the mod one with code, which needs a [build with mods](#what-is-a-build-with-mods).

What the app refuses, with the reason, installing nothing:

- A mod whose code is made for a 32-bit version of the game. The app plays only the games' 64-bit versions, so that code cannot
  run here.
- A mod for another game: the message names the title ID it is for.
- A mod whose patches are for another version of this game: the message names the build they are for and your game's build. Use
  the mod made for your game and version.

A mod that a mod kit knows, such as CTGP Deluxe for Mario Kart 8 Deluxe, installs as its kit lays it out, see
[Mod kits](#mod-kits).

### Can the app find or download mods for me?

No. Peanuts Native has no mod catalog and never downloads a mod or a cheat. Download the mod from its own page yourself, then add
it in the game's **Mods & Cheats**, or straight from your browser with **Add mod**
([Can I add a mod straight from the browser?](#can-i-add-a-mod-straight-from-the-browser)). The one thing the app downloads for
mods is a mod kit, a small file from the app's releases on GitHub, and only after you allow it.

### Where are a game's mods and cheats?

On the game's page, in **Mods & Cheats**. Hold the game's cover to open its page, then open the **Mods & Cheats** tile. Its line
says what the game has, for example how many cheats are on and how many mods there are. At the top, **Cheats** and **Mods** switch
between the two lists (each shows a count), and **Add** adds either. On a narrow screen, such as a phone held upright, the area
opens as a page of its own.

The game must be built first: cheats are made for one build of a game, and a mod is checked against the build when you add it.
For a game that is not built, the tile reads **Build the game first: cheats are made for one build of it**.

### How do I add or remove a mod?

1. Hold the game's cover. Its page opens.
2. Open **Mods & Cheats** and pick **Mods** at its top.
3. Tap **Add**, then **A file** for the mod's zip, or **A folder** for its folder. Pick it in Android's file picker.
4. The app reads it and installs it, with how far it is in the list. At the end a message says "Installed" with the mod's name,
   and that it is on from the game's next start.

The mod appears in the list, turned on. The line under its name says what it carries: **Files**, **Cheats**, **DLC 2 files**,
**SD card files** or **Code: needs a build with mods**. The chip before its switch says when it applies: **Next start** for
files and cheats, **Needs a build** for a mod with code until its build with mods is ready, then **Built**.

Good to know while a mod is added:

- A zip from a cloud service is copied to the device first. A folder must be on the device's storage or its SD card.
- A zip needs room to unpack, up to about three times its own size. If there is not enough, the app says so before it starts.
- You can leave the page. A notification, **Adding a mod**, stays while the app works on it.
- One mod is added or deleted at a time: add the next one when the one before has finished.
- When a mod's files bring shaders of their own, the app translates them after the install, under **Translating mod shaders**.
  **Not now** (or **Play without them**, before a start) skips that: the game then starts without those shaders and leaves out
  what draws with them, and the next start asks again.

Some games' Mods section also has **Get mods**: mods tried in Peanuts Native for the game, with who made them and how each
version played. **Get** opens the mod's download page in your browser, where you download it and open it with **Add mod**.

To remove a mod, tap the bin at the end of its row and confirm **Delete this mod?** with **Delete**. The mod and its files are
deleted from this device, and for a mod with code, the builds with mods made with it too. The game and its saves are not changed.
A large mod can take minutes to delete: its row shows how far it is.

### Can I add a mod straight from the browser?

Yes, a mod's zip. In the browser's downloads or in a file manager, open the zip with Android's "Open with" or "Share", and pick
**Add mod** (Peanuts Native).

1. The app finds the game from the zip: a mod a mod kit knows, such as CTGP Deluxe, or the game's title ID folder in it.
2. It asks once, **Add mod**, naming the game. **Add** adds it; **Another game** lets you pick a different one of your built games.
   When it cannot tell the game, it lists your built games to pick from.
3. It installs the mod as **Add** in **Mods & Cheats** does, with how far it is, and ends with **Mod added** or **Not added** and
   the reason.

What is not added:

- A RAR or a 7z file. Extract it with a file manager, then share the zip with Peanuts Native, or add the extracted folder in the
  game's **Mods & Cheats**.
- A file that is not a zip, or a zip that cannot be read (damaged, or still downloading).
- A mod for a game that is not built yet. Build the game once, then add the mod again.

### How do I turn a mod on or off?

Use the switch in the mod's row. A mod of files or cheats is on or off from the game's next start. When the switch changes which
mods with code are on, their build with mods starts by itself if that set has none yet.

When two mods that are on have the same file, the one higher in the list wins. A new mod goes to the end of the list. To move a
mod, tap **Change order** under the list (it shows with two mods or more), move the mod with the arrows in **Order of the mods**,
and tap **Save**. The new order applies from the game's next start. When it changes the order of the mods with code that are on,
their build starts by itself.

While you play, the quick menu's **Mods** tab has the same switches. After a change it offers **Restart**, which starts the game
again with the mods as they are now: progress since your last save in the game is lost. See
[the in-game menus](../Side-Panel-In-Game.md#mods).

### What is a build with mods?

The build a mod with code needs. Mods of files and cheats apply to the game's normal build without one. A mod with code (an
`exefs` module, a patch, or a plugin) changes the game's code, so the app builds the game once more with it, as a separate
variant: the normal build stays as it is.

You do not start that build yourself. It starts when such a mod is added, and again whenever a switch, a new order or a delete
leaves a set of mods with code that has no build yet. A set that was built before is used again as it is. The **Build with mods**
row in the **Mods** list says where it is:

- "Building:" with the step and the percent.
- "Waiting:" while another build runs, or a mod is being added or deleted. Only one build runs at a time, for any game, and this
  one starts when the other has finished. Keep the app open while it waits. If the app was closed in between, open the game's
  **Mods & Cheats** again and the build starts.
- "Ready. Play starts the game with its code mods."
- "Failed:" with the reason. Tap the row to read all of it.

A build that failed or that you stopped does not start again by itself while the app runs. Tap **Build with mods** (or
**Rebuild with mods** for a set that was built before) to try again, or change which mods with code are on.

A mod that hooks the game through an `.ips` patch and a module of its own can work this way: Luminescent Platinum on Pokémon
Brilliant Diamond builds and runs. So can a mod that patches the game's code while the game runs (an exlaunch-style hook
module): Pokémon Compass on Pokémon Scarlet builds and runs. The list then shows **A hook module: it changes the game's code while
the game runs**, with what to expect. A hook on a part of the code this app converts differently does not take effect, and the
game's log names it in a `[RED] hooks` line. When a set of mods cannot be built at all, the list shows **Cannot build with these
mods** and the reason; **Nothing to build** means the mods with code that are on have no module and no patch in them.

Once the row reads "Ready", every start of the game uses the mods that are on: the page's **Play**, a tap on the cover, a home
screen shortcut or a frontend. Turn a mod off or delete it, and the game starts without it.

While mods with code are on but their build is not ready (it runs, waits or failed, or an older version of the app made it), the
game does not start. **The build with mods is not ready** says how far the build is and when it should be ready, and starts it if
it has not started yet. Without its mods with code, a game can write over the save you made with them at its start, before its
first picture shows: Pokémon Brilliant Diamond does this to a Luminescent Platinum save. **Play without mods** starts the game
without them once, after the warning **Play without mods?**. The app backs up the save first when it changed since the last
backup, and **Restore saves** in the game's **Saves** brings it back; if that backup fails, the game does not start. Nothing of a
mod with code is used in such a start, not its files or its cheats either: they belong to its code. Mods of files and cheats
apply either way.

After an app update, a build with mods may have to be made again; the **Build with mods** row then says so. It starts by itself
when you open the game's page or tap **Play**.

## Mod kits

### What is a mod kit?

A small file that converts one whole mod made for another version of a game to the version the app plays. The mod itself is never
in it: you add the mod as you download it, and its kit says where each of its files goes. A kit holds data only, never code. The
first is CTGP Deluxe's, for Mario Kart 8 Deluxe.

The app gets a mod's kit when you add the mod. With downloads allowed, it takes the newest kit this app version can use from
Peanuts Native's releases on GitHub. Otherwise it asks first: **Allow downloads**, **Use a kit file…** for a kit you got on
another device, or **Cancel**. An app that brings the kit offers **Allow downloads** for the newest, or the version it has (for
example **Use 1.0.0**). If the download fails: **Try again**, **Use a kit file…** or **Cancel**. Without a kit the mod is not
added, and nothing is left of the try.

### How do I add CTGP Deluxe to Mario Kart 8 Deluxe?

Add the download as it comes from ctgpdx.com, the zip or the folder it unpacks to, in the game's **Mods & Cheats** or with
**Add mod** from the browser. CTGP Deluxe is made for version 3.0.3, and its own code is 32-bit, so its code does not run here. Its
kit converts the rest for version 4.0.1 on your device: CTGP's 16 cups with their tracks come after the game's own cups, with their
music, pictures and names, and the game's own cups and tracks stay as they are. It installs as a mod of files, so it needs no build
with mods.

More on what works: [the game's note](../../../dm/games/0100152000022000/README.md#ctgp-deluxe-android).

### How do I update a mod kit, or go back?

Under a mod that has a mod kit, **Mods & Cheats** shows a row **Mod kit** with the version it has. When a newer one is ready, the
row says so and has an **Update** chip. Tap the row for **What's new**: every version's notes, newest first, with
**Update to** the newer version, or **Go back to** the version the mod had before.

Nothing changes a mod until you tap one of the two, and the change needs no new download of the mod. It does not run while a game
runs: **Close the game first** says so. Until it is done, the mod stays as it was. A newer version that needs a newer Peanuts
Native says so.

### My mod says Convert or Add again. What do I do?

- **Convert**: the mod was added as it is, made for another version of the game, by an app without its mod kit. Tap it, then
  **Convert**: the kit converts it where it lies, in about a minute, and you do not add it again. Its own code goes, since it
  cannot run here. **Mods & Cheats** offers this once when it opens, and **Play** asks before it starts such a mod.
- **Add again**: an earlier Peanuts Native converted the mod without a record its kit can update. Tap it, then **Add again**, and
  add the mod's own download once more (its zip or the folder it unpacks to, not a converted copy). The new one takes the old one's
  place, with the same switch and place in the order.

A mod that has a mod kit is never kept twice: when it was added more than once, the newest stays, with the first one's switch and
place in the order.

### Where do I turn mod kit downloads on or off?

In Settings › App, under Updates:

- In an app that downloads build kits, mod kits come with **Build kits** and its switch **Download build kits**.
- In an app that brings its build kits, the row is **Mod kits**, with **Download mod kits**, **Check now** and **Use a kit file…**.

Once allowed, the app looks for newer mod kits once a day, when **Mods & Cheats** opens for a game with such a mod (once a run of
the app), and when a mod is added or converted. A newer kit is only downloaded: an installed mod changes only when you tap **Update to** in its game's
**Mods & Cheats**.

## Cheats

### How do I use cheats?

Open the game's page › **Mods & Cheats** › **Cheats**. Cheats that come with the app are listed there, under **Comes with the
app**. **Add** takes **A file** (a `.zip` or a `.txt`) or **A folder** with Atmosphère, Eden or Ryujinx folders. A cheat file
names the build of the game it is for:

- Cheats for your version: **Add cheats** shows how many, and adds them. Turn on the ones you want.
- Cheats for another version: **These cheats are for another version**. **Keep them anyway** keeps them for when the game is that
  version.
- Cheats for another game, or a file that names no build: nothing is added, and the message says why.
- A zip or a folder with `romfs` or `exefs` folders is a mod: it is added as a mod, see
  [How do I add or remove a mod?](#how-do-i-add-or-remove-a-mod)

Each cheat has a switch. A switch works at once in a running game and is kept for the next start. Cheated values are stored when
the game saves. With a controller: A switches the cheat, Y shows its details and code, X turns all cheats off.

Cheats are listed under the name they were added under. Tap that name to turn all of them on or off at once, to see their files
for other versions, to **Remove** them, or to **Save as a ZIP**: your files as you added them, in Atmosphère's folders
(`atmosphere/contents/<title ID>/cheats/<build ID>.txt`), for your Switch or for **Add** on another device.

**Show in the game**, at the top of the cheats, shows or hides the quick menu's tabs for this game.

### How do I use cheats while I play?

While you play, the quick menu has **Cheats** and **Mods** tabs with the same switches. Each cheat shows its state: **Running**,
the buttons it waits for, **Not possible here** or **Next start**. A cheat that sets a number has a field to change it; the cheat
file itself is never changed. Settings › App › **Mods tab** turns the tabs off for every game, and a game's **Show in the game**
for that game. The cheats you turned on still run. See [the in-game menus](../Side-Panel-In-Game.md#cheats).

### What happens to my cheats after a game update?

A cheat file is for one version of the game. While **Mods & Cheats** is open on that version, Peanuts notes the code around each
cheat's place (**Getting ready for game updates.**). After an update, open **Mods & Cheats** once: Peanuts looks each place up in
the new version, and a cheat runs there only where the code is the code it was made for. Such a cheat reads **Moved**. The others
are listed, off, with the reason.

To keep one cheat to the version it was made for, hold it (or press Y on it) and pick **Only for** that version. **Use here too**
takes it back.

Your cheat files are never changed or deleted by this. A file for the new version is always used as it is.
