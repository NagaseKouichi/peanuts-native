# Building games

A game plays here once it is built: the app imports your game files, rewrites the game's code for this device and makes its
shaders for its GPU. This page covers how to build, the build queue and its notifications, the ways to build a game again,
build kits, and builds made on a computer. A build that fails is on [Builds that fail](../troubleshooting/builds.md); how the
app finds your games is on [Your library](library.md).

## How building works

### How do I add and build my games?

The first-run setup adds your keys, your firmware and your game folders: see [Getting started](getting-started.md). Home then
shows your games.

1. Tap the cover of a game that says **Build needed**. Its page opens at its **Build** area.
2. Check **Game files**: the **Base**, the **Update** that goes in and the **DLC** (see
   [How do updates and DLC work?](library.md#how-do-updates-and-dlc-work)).
3. Check **Where and how**: the **Destination** of the build, the **Space** it needs against what is free there, the
   companion (**Install the companion**, when the game has one), and the **Time** it takes.
4. Tap the yellow **Build** button: on a wide screen at the left under the game's cover, on a phone in the bar at the bottom.

The build imports an NSP, XCI, NSZ or XCZ game into one `.nup` file first; a dump folder or a `.nup` is used as it is. Then it
makes the game for this device and installs the dual-screen companion when its switch is on. Only one build runs at a time: a
second one waits in the [build queue](#can-i-build-several-games-one-after-the-other).

Without keys or firmware the yellow button reads **Add keys** or **Choose firmware** instead: they are needed once, before the
first build. Later, add or remove folders in Settings › Library; **Rescan** reads them again.

### Why does building take so long?

The app rewrites all of the game's code for this device and translates every shader for its GPU. The Builds page shows the
steps: **Importing the game**, **Converting the game's code**, **Finding the shaders**, **Making shaders for this phone**,
**Finishing up** and **Installing the companion**. Making the shaders takes the most time. The size of the game, the number of
its shaders, the device's memory and its temperature all change the time.

The **Time** row of the game's **Build** area says how long builds of that size took on this device, for example "About 32
minutes, from 4 builds on this device". Before the first build it is a first guess, and says so. While a build runs, its card
and the Builds page show the time left.

### Can I use the device while it builds?

Yes. The build goes on when you leave the app and with the screens off. The queue does not start its next game while you play
a game. A game that compiles shaders while it runs is started once by its own build, to capture them.

While a build runs or waits, the Builds page has a **Screens off** button in its header (on a phone held upright, also on the
build card in Home's **Building** tab). It makes every screen of the device black at the lowest brightness and keeps the
device awake, so a long build does not mark an OLED panel. A tap on a screen brings the app back, and the black goes away by
itself when no build is left.

### It sits at the same percentage for a long time. Is it stuck?

Probably not. Some steps say nothing for minutes while they work. Tap the building cover: the Builds page shows the step, its
own percentage and the time left. The app stops a build by itself only when it made no progress and used no processor time for
30 minutes, or made no progress at all for 3 hours. Its card then says "Stopped: it made no progress" and offers **Resume**,
which goes on from where it stopped. More on [Builds that fail](../troubleshooting/builds.md).

### What happens if the build is interrupted or the device sleeps?

What is made so far stays. The game's cover says **Build stopped**, its card offers **Resume** or **Retry**, and the next
build goes on from what was made.

- If Android ends the app, its build service starts again and the game that was building goes on where it stopped. After a
  restart of the device, it goes on when you open the app. If the app ended three times while building the same game, or
  crashed while importing its files, that game is marked **Build stopped** and the queue goes on without it.
- When Android limits the app's background work, the card says "Paused: Android allows only so much background work a day.
  The build of … goes on when you open the app."
- If the screen going off stops builds on your device, turn on Settings › Screens › **Keep the screen on while preparing** and
  keep the device charging.
- A build can also wait by itself for heat or a low battery: see [When does the queue wait?](#when-does-the-queue-wait)

If a game keeps stopping, send its build log: see [Builds that fail](../troubleshooting/builds.md).

## The build queue

### Can I build several games one after the other?

Yes. While a game builds, the yellow button of another game says **Add to queue** and the game's place ("Builds 2nd, after
…"). The game waits in the build queue and starts when the games before it are done, one at a time. You can queue your games,
put the device on its charger and go to sleep.

**Build all** in Home's header (on a phone held upright, in the dock) shows while a game needs a build. It checks your games,
asks once (**Build 3 games?**, naming them), and **Build all** puts them into the queue: every game that says **Build needed**,
every game whose build stopped, and every built game whose build is of an earlier app version ("part of its build is made
again"). It leaves out a game whose page asks first: one whose file is gone, one of an untested version, or one that needs an
import again. The question names them.

- A waiting game's cover shows an hourglass and its place, such as "#2", and its words say "Queued, 2 of 5".
- On the Builds page, tap a waiting game under **Up next** for **Build next**, **Move up**, **Move down**, **Remove from
  queue** and **Game page**. The game's **Build** area has **Remove from queue** too. Removing asks first and changes none of
  its files.
- A game whose build fails, crashes or hangs, or that you stop, is marked **Build stopped**, and the next game starts by
  itself. The Builds page says why it stopped and what helps.
- Before a game starts, the app checks that its `.nup` fits the free space, and that its pack has at least 512 MB to be made
  in. If not, it stops that game before writing anything and goes on with the next.
- **Stop** (on the build card, in the game's **Build** area or on the Builds page), or **Cancel** in the notification, stops
  the game that builds; the queue goes on. **Cancel all** in the notification, or **Stop all** on the Builds page, stops
  everything. What is built so far is kept either way.
- **Pause** on the Builds page pauses the whole queue. **Resume** there goes on where it stopped.

### When does the queue wait?

Before each game the queue waits, and goes on by itself:

- while the phone is hot;
- while the battery is below 20 % and not charging;
- while a game runs;
- while a build with mods runs;
- while Import pack works on the next game;
- with **Only while charging** on, until the phone charges;
- with **Overnight** on, until 23:00.

The Builds page and the notification say what it waits for, for example "Waiting: the phone is hot".

**Only while charging** and **Overnight** are in Settings › Library, under **Builds**, both off by default. They hold only new
builds: a build that runs goes on when the phone is unplugged, or at 7:00. **Overnight** starts new builds from 23:00 to 7:00;
on Android 14 and newer it asks once for Alarms & reminders, so the builds start on time.

While a game builds, the build pauses when the phone gets too hot and goes on by itself from where it stopped once it has
cooled. The game's **Build** area then says "Paused: the phone is too hot". If it keeps pausing (a phone on its charger heats
up more), tap **Go on anyway** on the build card, in the **Build** area, on the Builds page or in the notification. The build
then goes on without pausing for heat, and later builds on this device do too. A phone that gets very hot still pauses. The
pause for a low battery has no such button.

### What is the Builds page?

Everything about building, in one place. It opens from a building cover, from **Open Builds** on the build card in Home's
**Building** tab or in a game's **Build** area, and from a build's notification. Its two tabs, **Now** and **History**, switch
with L1 and R1 on a controller.

- **Now**: the game that builds, its steps with their times, its percentage and the time left, why the queue waits, **Pause**,
  **Stop** and **Go on anyway**. Under **Up next**, each waiting game with its place and its time, and when they will all be
  done ("All done at about …"); **Build all…** and **Stop all**. With nothing to build it says **Nothing builds now**.
- **History**: the builds that ended on this device, by day. A ready one shows how long it took. Tap a stopped one for why, in
  words, and what helps: **Resume** or **Retry**, **Free up space**, **Import again with DLC**, **Try anyway**, **Share build
  log**, **Game page** and **Dismiss**.

Its header has **Screens off** while something builds, and **Settings**, which opens Settings › Library at its folders.

### What notifications does a build show?

- While it builds: "Building …" with the game's name, the current step, a progress bar and **Cancel**. With more games in the
  queue it shows the game's place ("2 of 5") and has **Cancel all**. It is silent.
- While the queue waits between two games: "Waiting to build …" with the next game's name and the reason, and **Cancel all**. A
  wait for heat has **Go on anyway**.
- When the queue is paused: "The build queue is paused", and "Open the app and tap Resume to go on."
- When it ends while the app is not in front: for one game, "… is ready to play" or "Building … stopped" with the reason. A
  queue of several games sends one notification at its end instead: "Your games are ready to play", or "The build queue has
  finished" with which games are ready and which stopped. This one vibrates, unless you stopped the build yourself.

A tap on a notification opens the Builds page. The app asks for the notification permission when you start your first build.
Without it the build still runs, but you see no progress outside the app. Android lists the two kinds as **Building games** and
**Build finished**, so you can silence either one.

## Build, Rebuild, Import again and Prepare again

### What is the difference between Build, Rebuild, Import again, Build again and Prepare again?

They all live in the **Build** area of the game's page. A tap on a ready cover plays the game, so for a built game hold its
cover (or press Y) to open its page, then open **Build**.

| Name | Where | What it does |
|---|---|---|
| **Build** | The yellow button of a game that is not built | The first build: imports the game into one `.nup`, makes it for this device and installs the companion. |
| **Rebuild** | The **Rebuild** card of a built game | Makes again what no longer fits this app version (its code, its shaders) and updates the companion. It keeps the `.nup`, and is quick when little changed. |
| **Import again…** | **More ways**, for a game whose base is a `.nup` | Makes the `.nup` again from your game files, with the update and DLC chosen on the cards, then builds the game. See [below](#what-is-import-again-and-when-do-i-need-it). |
| **Prepare again** | Under **Prepare**, for a game that is a dump folder or a `.nup` | Remakes what does not fit of the game's pack, from its dump. It does not import and does not touch the companion. |
| **Build anyway** | **More ways**, for a game version this app does not list | Builds without the version check, after a question. See [Your library](library.md#what-does-build-anyway-do-and-what-can-go-wrong). |
| **Import pack…** | **More ways** before the first build; the **Files** area of a built game | Puts in a pack made on a computer or exported from another phone. See [below](#can-i-use-a-pack-made-on-a-computer-or-on-another-phone). |
| **Build with mods** | The game's **Mods & Cheats** area | Makes a separate build that carries code mods. See [Mods and cheats](mods-and-cheats.md). |

Build again was a row of the game's Storage tab in older app versions. The game page's **Build** area took its place: its
**Rebuild** card does what Build again led to.

### When do I need Rebuild?

Hold the game's cover, open **Build** and tap **Rebuild**. It makes again what no longer fits this app version and updates the
dual-screen companion. Play keeps working with the build the game has until the new one is done. You need it:

- when the **Rebuild** card says "This game's graphics were prepared with Peanuts Native …": the game still plays, but misses
  the graphics fixes since then;
- when a message asks for it, for example "Parts of this companion may stay empty because the game's build is missing a file
  they need. Rebuild the game to fix that.";
- when the **Build kit** row says "Built with …. Version … is ready, rebuild to use it.", or the cover says "A fix is ready";
- to install a newer version of the game's companion.

**Build all** also takes in the built games whose build an earlier app version made. Rebuild does not read your game files again: it uses the
`.nup` that is there. For a newer game update or added DLC, use [Import again](#what-is-import-again-and-when-do-i-need-it).

### What is Import again, and when do I need it?

It makes the game's `.nup` again from your game files (the base, the update, the DLC), then builds the game. Nothing else does:
**Build** and **Rebuild** use the `.nup` that is there. You need it:

- when the DLC was not in your folders at the first build, and you have it now;
- after you add a newer game update (the cover usually asks by itself, see
  [A built game says an update was found](library.md#a-built-game-says-an-update-was-found-what-do-i-do));
- to take an update or DLC out of a built game: change the **Update** or **DLC** card first;
- when a build says its shaders come with the game's DLC (its card then offers **Import again with DLC**);
- for a `.nup` made by an older app version that is larger than needed or has no cover.

Open the game's **Build** area and tap **Import again…** under **More ways**, or tap **Build** in the question a built game's
cover asks when it found a newer update or DLC. It asks first (**Import again?**) and says:

- what is deleted: the `.nup` that is there now, with its size and where it is. It is replaced only when the new one is
  complete: if the import fails or is stopped, the game stays as it is;
- what is kept: your saves, mods and settings, and the built game until the new build replaces it;
- what you left out on the game's page, if anything;
- what it found: the base game, the update and how many DLC.

Tap **Import again** to start. From the cover's question it starts at once, unless it would take another update than the one
the question named.

Your game files must still be in their folders, with the base game as an `.nsp`, `.nsz`, `.xci` or `.xcz` file. If one is
missing, the app names it and the folders it looked in, and changes nothing. Every part the old `.nup` has must be found
again: its base, an update at least as new, and each of its DLC, unless you left it out on the game's page.

The new file is written beside the old one, so for a while both are on the storage. If there is not enough room, **Not enough
free space** says how much is needed. When deleting the old file first would make room, it offers **Delete the old file
first…**, which asks once more (**Delete the old game file first?**). The risk: if the import then fails or is stopped, the
game has no `.nup` and cannot be played until a build from its page has made one.

### What does Prepare again do?

It makes the game's pack again from its dump, for what no longer fits; the rest is kept. It is there for a game that is a dump
folder or a `.nup` and that this app version includes: hold the cover, open **Build**, and under **Prepare** tap **Prepare
again**. It reads no NSP or XCI file and does not touch the companion. While another game builds, it waits in the build queue.

## Build kits

### Does building a game use the internet?

Only for the game's build kit, and only in an app that downloads build kits: Settings › App then has **Build kits** under
**Updates**. An app without that row carries every game's tables and builds without the internet.

A build kit is a small file with the game's shader list and fixes, from Peanuts Native's releases on GitHub. Nothing is
downloaded until you allow it: tap **Allow build kit downloads** on the card of a build that stopped for its kit (or on the
Builds page), or turn on **Download build kits** in Settings › App › **Build kits**. After that the app keeps the kits of your
games on the phone, so a build starts at once and works without internet.

- A kit holds data only, never code. The app takes the releases' list of kits only when it carries the releases' signature,
  and a kit only when its checksum is the one the list names.
- GitHub sees your IP address and which kits are downloaded. Nothing is uploaded: no files, keys or saves.
- A built game plays without its kit and without internet.

### What can I set in Settings › App › Build kits?

- **Download build kits**: from Peanuts Native's releases on GitHub. Off, nothing is downloaded, and a game builds only with
  a kit already on the phone or a kit file.
- Which kits the phone keeps: **For my games** (the default: the games in your library, kept up to date), **For all games**,
  or **Only when I build** (a game's kit downloads when you build it).
- **Use mobile data**: off, downloads wait for Wi-Fi.
- **Check now**: looks for newer kits and downloads the missing ones, in a dialog. **Hide** leaves it running, **Cancel**
  stops it.
- **Use a kit file…**: a kit downloaded on another device, for building without internet.
- **Allow unsigned build kits** and **Remove unsigned kits**: see
  [Can I use a build kit that is not from the releases?](#can-i-use-a-build-kit-that-is-not-from-the-releases)

Once downloads are allowed, the app checks once a day on Wi-Fi (or on any network with **Use mobile data**), and when a scan
finds a new game.

### Can I build without internet?

Yes, once the game's kit is on the phone. Without it, the build stops before anything is written, and its card offers **Try
again** (or **Allow build kit downloads**, before you allowed them) and **Use a kit file…**. **Use a kit file…** names the
file to get: "Download … on another device, copy it to this one, then pick it here. It is in the release called kits on Peanuts
Native's GitHub page." **Open that page** opens the release, **Pick the file** takes the file you copied, and the build goes
on.

A kit file a release names is checked and used. A kit file no release names is used only when it holds no code and differs
from the app's own kit in its shader tables alone. The game's **Build kit** row then says "Not checked, your own file", and
**Stop using kit files that are not checked** in Settings › App › **Build kits** goes back to the releases' kits. Any other kit
file is an [unsigned kit](#can-i-use-a-build-kit-that-is-not-from-the-releases).

When a newer kit cannot be downloaded, a build of a game that was built before takes its previous kit and says so.

### A cover says "A fix is ready". What is it?

A newer build kit changes how that game is built. Once a start, while downloads are allowed, the app looks for newer kits of
your built games. A newer kit that changes neither the game's code nor its shaders is used at once, with no rebuild. One that
changes the build shows on the cover as a yellow arrow and "A fix is ready", and a tap asks (**A fix for … is ready**) for
only the step it changes. Your game files and saves stay as they are.

- **Update shaders** makes the game's shaders again and keeps its code.
- **Rebuild code** rewrites the game's code and keeps its shaders.
- **Rebuild now**, when the kit changes both (or the game was built before kits said which), does both steps and keeps what
  did not change.
- **Play now** plays the game as it is built, and asks again the next day.

While downloads are allowed, the app first brings the newer kit, so it can tell which step it changes, and asks only then.
- **What's new** shows the kit's versions and what each one changed.

The game's **Build** area shows its kit in the **Build kit** row, with its version; tap it for **What's new in the build kit**.
The game's page shows a **What's new** line only while a newer kit is ready that its build does not have yet; it goes once you rebuild.

### Can I use a build kit that is not from the releases?

Only if you turn on **Allow unsigned build kits** in Settings › App › **Build kits**. It is off by default, and turning it on
asks once more (**Allow unsigned build kits?** › **Allow**). An unsigned build kit is a kit file no Peanuts Native release
names, from someone else or made by you. The project has not checked it: it can make that game build or play wrongly. It cannot
bring code or code patches, because the app refuses a kit with either, but it can change where the app's own hooks sit in that
game's code, for that game only.

Pick it with **Use a kit file…**. The app asks **Use an unsigned build kit?** and names the file, its version and source, the
game and the start of its SHA-256. **Use this kit** is a yes for that one file; any other file asks again. A kit can also add a
game this app version does not include: the game shows from the next start of the app.

Games that use one say **Unsigned kit** on their cover, their page and in their logs, so please say so in an issue.

Turned off again, nothing is deleted. A game the app includes builds with its signed kit again. A game built with an unsigned
kit says **Needs a signed kit**, and Play offers **Rebuild** instead. A game only an unsigned kit adds is not supported from the
next start of the app. **Remove unsigned kits** deletes them from the phone.

### Do my built games play after the app got smaller?

Yes. When you install an app that downloads build kits over one that carried every game's tables, your built games play as
before, without a kit and without internet. At the first start the app asks once (**Your games stay as they are**): **Download
for my games**, with their size, gets the kits of the games in your library, on Wi-Fi, and **Ask me when I build** leaves it to
each build. You
can change it later in Settings › App › **Build kits**.

## Builds made elsewhere

### Can I build on a PC or a Mac instead?

Yes, and a computer builds a game much faster. On Windows and Linux,
[Peanuts Native Builder](https://github.com/davdxpx/peanuts-native-builder) prepares the game on the computer and copies it to
the device over adb, by USB cable or Wi-Fi: drop the game's files on its window. Get it from its
[latest release](https://github.com/davdxpx/peanuts-native-builder/releases/latest). On macOS, the script
`peanuts_build.py` does the same. Both are described on [Building on a computer](../../development/BUILDER.md).

The script stops before it imports a game that needs a step on the device: a game that compiles shaders while it runs (Fire
Emblem: Three Houses, for example) or that keeps Unreal shader archives (TRIANGLE STRATEGY, for example). Build those in the
app.

While a computer with the builder is connected over adb, Home can show what it does for this device. Settings › Library ›
**Ignore PCs** leaves what the computer writes unread until you turn it off again.

### Can I use a pack made on a computer or on another phone?

Yes. A game's pack is what Build makes: its code for this app and its shaders. **Export pack…** in a built game's **Files**
area writes it as one `.zip`, into a folder you pick, and a build on a computer makes one too.

- For a game that is not built yet, open its **Build** area and tap **Import pack…** under **More ways**. Pick the `.zip`, or
  the pack's folder.
- When the game is a dump folder or a `.nup`, the pack is checked against that file, and the game is ready to play at once.
- When the game is still an `.nsp` or `.xci`, the pack must be made from the version Build uses: the update on the **Update**
  card, or the base game. Then tap **Build**: it makes the `.nup` and uses the pack, so the shaders are not made again.
- The app checks everything before it replaces anything. A pack of another game, of another version or of another build is
  refused with what to do next, and nothing is changed.
- A built game has **Import pack…** in its **Files** area.
