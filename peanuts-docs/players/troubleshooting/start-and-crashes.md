# A game does not start, or stops

Find what you see below and try the steps in the order given: the first ones are the quickest. If nothing helps, share the log and open an issue, as the [first steps](README.md) say.

Some of the app's messages name a game's settings the way its older menus did, with ⋯: "⋯ › Game settings › GPU driver", "⋯ › Prepare again", "⋯ › Restore saves". Those settings are on the game's page: on Home, hold the game's cover. This page names the place on the game's page each time.

## Before the game starts: a question instead of the game

When you tap a game to play, the app checks a few things first. When one of them is missing, it asks instead of starting:

| What you see | What it means | What to do |
|---|---|---|
| **Firmware needed**: "… stops at startup with Android's fonts. Add your firmware first (Settings › Console › Firmware), then play." | This game needs the fonts of the console's firmware. | Tap **Choose firmware…** and add your firmware ([Keys and firmware](../faq/keys-and-firmware.md)). **Play anyway** starts without it. |
| **Turnip recommended**: "You're about to play with the system GPU driver. We recommend Turnip for better game compatibility and stability." | The game would start on the phone's own GPU driver, on a GPU where a custom driver can load. | **Choose driver** opens this game's GPU driver page ([GPU drivers](../faq/gpu-drivers.md)). **Play anyway** starts with the phone's own driver. |
| **GPU driver problem**: "This GPU driver draws broken on this phone: the picture and the app's own screens can be striped or blink." | The picked driver is a build known to draw wrongly on this GPU. | **Change driver** and pick another one ([the picture](graphics.md#the-picture-is-striped-or-the-apps-own-screens-blink)). **Play anyway** starts with it. |
| **The build with mods is not ready** | Code mods are on for this game, and their build is not finished. | Tap **OK** and wait for the build, or **Play without mods**, which asks again with a warning ([Mods and cheats](../faq/mods-and-cheats.md)). |
| **… needs a signed kit**: "It was built with an unsigned build kit, and Allow unsigned build kits is off." | The game's build came from a build kit the app no longer allows. | Tap **Rebuild**, or turn unsigned kits on again in Settings › App › **Build kits**. Nothing was deleted. |
| **Untested game version**: "The pack is for …, a version this app has not been tested with" | The game's build is of a version this app was not tested with. | Use a version the app supports ([Library and files](library-and-files.md)). **Play anyway** starts it: "The game may not start, may crash, or may draw parts wrongly or not at all." |
| **The pack cannot start this game**, **Shaders missing** | The game's build does not fit its files, or has no shaders for this app. | See [Builds](builds.md). |
| **Game file gone**, **Save folder gone** | A file or folder the game used is no longer where it was. | See [Library and files](library-and-files.md) and [Saves and users](../faq/saves-and-users.md). |
| "This app version does not include …" | Your app version has no build of this game. | See [Library and files](library-and-files.md). |
| A frontend or a home screen shortcut opens Home instead of the game | The game needs you first: it has no build yet, needs one made or its shaders updated, or the app lacks All files access. | Do what Home asks for that game, then start it from the frontend again ([Launchers](../LAUNCHERS.md)). |

Some messages only ask you to wait:

- "A save backup or restore of … is still working: Play waits for it."
- "An export or import of …'s pack is still working: Play waits for it."
- **… is running**: "Stop it first (the in-game panel › Stop the game), then start …. One game runs at a time." Open the in-game menu, tap **Stop the game**, then start the other game ([the in-game menus](../Side-Panel-In-Game.md)).

## "Not ready for this game"

Before the game itself starts, the app checks what the GPU driver of this game offers against what the game needs: the same check as Settings › Help › **Readiness check**, on the driver this game uses. When something the game needs is missing, **Not ready for this game** says what: "Missing: " and the names of the missing items, then what follows from it.

- **Try anyway** starts the game all the same. It may stop or draw wrongly; if it stops, the notice afterwards says so (code `crash-try-anyway`, below).
- **Start anyway (black screen)** is offered instead when placed memory maps are missing: without them nothing is drawn, so the screen stays black while the game runs. The notice says which driver to pick: "Pick a custom driver that has placed memory maps" when the game uses the phone's own driver, "Pick System (the phone's own driver)" when it uses a custom one. When it says "This GPU's own driver has no placed memory maps, so nothing is drawn" and that the custom drivers are for Adreno GPUs only, this phone cannot draw the game yet. On a Mali GPU, see [GPU drivers](../faq/gpu-drivers.md) for PanVK builds with placed memory maps.
- On Android 12 the notice adds "Android 12: games need Android 13 or newer". On an Adreno GPU it names the other way: a GPU driver that provides Vulkan 1.3 (Settings › Graphics › **GPU driver**). The rest of the app works on Android 12.
- **Details** lists each missing item with its sentence, and **Copy report** copies the full report for an issue. **Back** returns to Home.

To act on it, pick another GPU driver for this game (hold its cover › **Graphics** › **GPU driver**) and start it again. A check that finds only lesser gaps ("Ready, with limits") shows no notice at the start: Settings › Help › **Readiness check** lists them.

## "Preparing shaders" before the game shows

This is not an error. Before some games start, the app prepares their shaders for the GPU driver, with the game's cover, a count and the line "This happens once for each graphics driver. After that the game starts right away." A large game can take minutes. After a change of GPU driver it happens once more, for that driver.

- **Play anyway** starts the game now and prepares the rest at the next start. Parts of the picture can be missing for a while ([the picture](graphics.md#preparing-graphics-over-the-picture)).
- **Close** leaves the game. What was prepared up to the last half minute is kept.

## "Cannot start"

The game's screen shows **Cannot start** and the game's name when the start could not go on, with the reason. **OK** ends it. The reasons a player can act on:

| The reason | What to do |
|---|---|
| "The save folder … is gone. Use the app's save, or pick the folder again." | The save folder the game was given is no longer there. Start the game from Home: it asks with **Use the app's save** and **Pick the folder** ([Saves and users](../faq/saves-and-users.md)). |
| "The save … is in use: a backup or restore of it is working. Try again when it is done." | Wait for the backup or restore, then start the game again. |
| "prod.keys is missing: add your keys in Settings › Console before launching a direct NSP/XCI game." | Add your keys in Settings › Console › **Keys** ([Keys and firmware](../faq/keys-and-firmware.md)). |
| "Your save could not be backed up (…), so the game does not start without its code mods" | Back up the save yourself (hold the cover › **Saves** › **Back up saves**), or wait for the build with mods. |
| "The game was stopped while it was in the background (Android ended its process)." | Android ended the game while you were in another app. Start it again from Home; see [the game closes when you switch away](#the-game-closes-when-you-switch-away-and-come-back). |

## "The game stopped unexpectedly"

When a game's process ends without you stopping it, the app tells you once, the next time Home shows (within about two seconds when Home is already showing). The notice is titled "The game stopped unexpectedly" and starts with the game's name and what happened.

With Settings › App › **Smooth Experience** and its **Start screen** on, a start that stops shows a card over the game instead: "The game stopped while starting", or "The game stopped" once the game had shown its picture, with **Share log** and **Close**.

### What the notice shows

Most notices have three parts: what happened, what to do, and a code: "Code: gpu-hang. Share log sends the log of that run, which says more." The same code heads the digest the notice writes of the log; name it when you open an issue. When the app can tell less, the notice gives one plain sentence instead, sometimes with a line "Likely cause:" read from the end of the log.

- **Share log** sends the log of that run, and beside it a short digest the app wrote of it (`<log name>.digest.txt`: the verdict, the crash, the red lines). When the game also has a build log, it asks first: **Newest game run** or **Newest build**.
- **What it means** opens a page with the cause in a sentence and the technical line below it, in smaller type. Its **More details** opens the project's page on that cause, written for developers.
- **Try: …** shows when a setting may help with this end ([Settings to try](#settings-to-try)).
- **OK** closes the notice. It does not come back for that run.

### The GPU driver

| Code | The notice says | What to do |
|---|---|---|
| `gpu-lost` | "The GPU driver stopped working while drawing." | Pick another GPU driver for this game (hold its cover › **Graphics** › **GPU driver**), or restart the phone. If one driver does this every time, that driver does not work for this game. |
| `gpu-hang` | "The GPU stopped responding during a frame." | The same as `gpu-lost`. |
| `crash-driver` | "The GPU driver crashed." | Pick another GPU driver for this game. |
| `crash-try-anyway` | "This phone's GPU driver lacks something the game needs, and the game was started anyway." | The game was started with **Try anyway** past [Not ready for this game](#not-ready-for-this-game). Pick a GPU driver that passes the check. |

### Memory

| Code | The notice says | What to do |
|---|---|---|
| `oom-android`, `oom-android-log` | "Android closed the game to free memory." | Close other apps before playing. Take the notice's **Try: Soft textures** when it shows. Turn on **RAM saver** for this game (hold its cover › **Advanced** › **RAM saver**: "Keeps texture data in a file instead of compressed memory. Needs gigabytes free."). Lower **Resolution** (hold its cover › **Graphics**). |
| `oom-alloc` | "The game ran out of memory." | The same as `oom-android`. |
| `oom-background` | "Android closed the game in the background to free memory. Unsaved progress is lost." | Save in the game before you switch to another app, and close other apps first ([below](#the-game-closes-when-you-switch-away-and-come-back)). |
| `killed-unknown` | "Android closed the game without saying why, often to free memory." | Close other apps before playing, then as for `oom-android`. |
| `address-space` | "The app could not reserve the memory the game needs." | Close other apps, or restart the phone, then start the game again. |

Settings › Help › **Readiness check** counts how often Android stopped a game for memory in the last 7 days (**Memory kills**).

### The game's files, its build and its save

| Code | The notice says | What to do |
|---|---|---|
| `files-missing` | "The game's files are missing or were moved." | Hold the cover › **Files** › **Folders** shows where the game, its pack and its saves are. A game file that moved shows as **File gone** on Home ([Library and files](library-and-files.md)). If the files are there, build the game again (hold its cover › **Build** › **Rebuild**). |
| `pack-mismatch` | "This game's prepared files do not fit this app version." | Hold the cover › **Build** › **Rebuild** ("Makes again what no longer fits this app version"). |
| `crash-storage` | "Part of the game's files could not be read from storage." | Check the free space and the microSD card the game is on, then start the game again ([Library and files](library-and-files.md)). |
| `save-journal` | "An earlier save was interrupted, so the save is held back." | Hold the cover › **Saves** › **Restore saves** and bring back a backup ([Saves and users](../faq/saves-and-users.md)). |

### Mods

| Code | The notice says | What to do |
|---|---|---|
| `crash-mod` | "A mod's code (…) crashed the game." | Turn that mod off on the game's page under **Mods & Cheats**, then start the game again ([Mods and cheats](../faq/mods-and-cheats.md)). |

### The game's own code

These say the game did something the app does not handle like the console yet. Start the game again first: some happen once. If it stops at the same spot again, share the log and open an issue, with a save from just before that spot if you can.

| Code | The notice says |
|---|---|
| `crash-game` | "The game's code crashed on something the app does not do like the console yet." |
| `crash-game-null` | "The game read data that was never set up: something the app gives it differs from the console." |
| `crash-game-unmapped` | "The game used memory the app had not given it." |
| `game-abort` | "The game stopped itself on one of its own checks." |
| `hang` | "The game stopped responding and was closed." |
| `crash-game-jump` | "The game called a function the app does not provide." Starting again does not help: share the log, the game needs a fix in the app. |
| `crash-stack` | "One of the game's threads ran out of stack space." Share the log, so the app can give the game more. |
| `crash-cpu` | "The game uses a processor instruction this phone does not have." This game cannot run on this phone yet. |

### The app or the phone

| Code | The notice says | What to do |
|---|---|---|
| `crash-host` | "Peanuts Native itself crashed. This is a bug in the app, not in your game files." | Start the game again. Share the log: it helps fix it. |
| `crash-host-guest` | "Peanuts Native crashed while handling the game's memory. This is a bug in the app, not in your game files." | The same. |
| `crash-abort` | "Peanuts Native stopped itself on an internal check." | The same. |
| `app-crash` | "The app (not the game) crashed." | The same. |
| `crash-system` | "The game crashed inside Android's own code." | The same. |
| `crash` | "The game crashed." | The same. |
| `not-responding` | "Android closed the game because it stopped responding." | The same. |
| `not-supported` | "The game asked for something Peanuts Native cannot do yet." | Look for a newer version (Settings › App › **Check for updates**), then share the log. |
| `thread-slot` | "Something else on this phone uses a part of the system the app needs." | Restart the phone and start the game again. |

### Without a code

When the app has no log of the run, or Android ended the game without a reason the log can add to, the notice says one of these sentences:

| The notice says | Read it as |
|---|---|
| "The GPU driver stopped responding, so the game had to close." | [The GPU driver](#the-gpu-driver) |
| "Android closed it: the phone ran out of memory. Closing other apps before playing can help." | [Memory](#memory) |
| "Android closed it while it was in the background: the phone ran out of memory. Unsaved progress is lost." | [Memory](#memory), `oom-background` |
| "Android closed it without saying why. This is often for memory: closing other apps before playing can help." | [Memory](#memory) |
| "Android closed it for using too much of the phone's resources." | [Memory](#memory) |
| "The game ran into an error and crashed." | [The game's own code](#the-games-own-code) |
| "The game reached something the app cannot handle yet, so it was stopped." | `not-supported` |
| "The app ran into an error and had to close the game." | `app-crash` |
| "Android closed it because it stopped responding." | `not-responding` |
| "Android closed it because one of the app's permissions changed." | Start the game again. If you took a permission away (such as All files access), give it back first. |
| "The game ended with an error." or "It closed without saying why." | Start the game again; if it happens again, share the log. |

## Settings to try

For some ends a setting is known to help. The notice and its **What it means** page then show a line "A setting may help: …" with a button **Try:** and the setting's name. A tap sets that setting for this game only: the line then says it "Applies at the next start", and the button becomes **Undo**, which puts it back to **Auto**. The offer shows only while the setting is still **Auto** for the game, and once for each setting and game. You can set the same rows yourself: hold the game's cover › **Advanced** › **Advanced switches**, and search for the row's name ([Settings: Advanced](../Settings-Advanced.md)).

<!-- fix-table:begin (dm/tools/advanced_fix.py) -->
| What you see | Settings > Advanced > row | What it does |
|---|---|---|
| "The game stopped unexpectedly", likely cause: Android's low-memory killer ended the game: the phone ran out of memory | the game's ... button > Game settings > Advanced switches > Memory > **Soft textures**: On | Keeps large textures without their finest level: less memory, textures look a little softer. |
| "The game stopped unexpectedly": Android closed it, the phone ran out of memory | the game's ... button > Game settings > Advanced switches > Memory > **Soft textures**: On | Keeps large textures without their finest level: less memory, textures look a little softer. |
<!-- fix-table:end -->

When memory still runs out with **Soft textures** on, the Advanced switches have two more rows for it: **Soft texture levels** ("more levels save more, textures get softer"), and **Texture cache limit**, which its own line says to lower when "the game is killed for memory".

## The screen stays black

Try these in order:

1. If [Not ready for this game](#not-ready-for-this-game) offered **Start anyway (black screen)**, the black screen is expected: pick the GPU driver that notice names.
2. If **Preparing shaders** showed, let it finish ([above](#preparing-shaders-before-the-game-shows)). On a first run, parts of the picture can stay missing for a while after the game shows ([the picture](graphics.md)).
3. Pick another GPU driver for this game: hold its cover › **Graphics** › **GPU driver**. On a phone whose own driver is older than Vulkan 1.3, a custom driver is needed ([GPU drivers](../faq/gpu-drivers.md)).
4. Run Settings › Help › **Graphics self-test** on the driver picked in Settings. It needs no game and ends in **PASS** or **FAIL** after about 10 seconds. A FAIL on the phone's own driver with a PASS on a custom one means: use the custom one ([first steps](README.md#graphics-self-test)).
5. If the game's page shows **Shader update** under Play, tap it, then **Update shaders**. After an app update, build the game again: hold its cover › **Build** › **Rebuild**.
6. If the self-test passes and the game stays black, share the game's log and open a **Game problem** issue, with the Readiness check's **Copy report**.

## The game freezes

When the picture stops and the app does not close the game:

1. Wait a minute: a game that loads a large area can hold its picture for a while.
2. Open the in-game menu and tap **Share log**: it sends the log of this run so far. Then tap **Stop the game** ([the in-game menus](../Side-Panel-In-Game.md)). Unsaved progress is lost.
3. Start the game again. If it freezes at the same spot, open a **Game problem** issue with that log, and say whether the sound went on.

When the app closes a frozen game itself, the notice says so: code `hang` or `not-responding` ([above](#the-games-own-code)).

## The game closes when you switch away and come back

A game in the background keeps running in its own process, and Android may end it there when the phone needs memory. You then see "Android closed it while it was in the background" on Home, or **Cannot start** with "The game was stopped while it was in the background (Android ended its process)" on the game's screen. Unsaved progress is lost.

1. Save in the game before you switch to another app.
2. Close other apps before you play.
3. Open Settings › Help › **Readiness check**. If its **Battery** item says "Battery use is Restricted: Android may stop the app in the background." or that the app is in Android's restricted standby group, tap **Open the app's settings** and lift the restriction.
4. If it happens with nothing else open, try the memory settings above ([Memory](#memory)).

## The game stops at the same place every time

When the notice gives no clear way out, work through these, and start the game after each:

1. Update the app (Settings › App › **Check for updates**) and build the game again (hold its cover › **Build** › **Rebuild**). Many problems are fixed this way.
2. Turn off the game's mods under **Mods & Cheats**.
3. Pick another GPU driver for this game (hold its cover › **Graphics** › **GPU driver**).
4. Undo your own changes: on the game's page, **Graphics** › **Recommended for this phone** › **Recommended** puts the recommended values back, and **Advanced** › **Advanced switches** › **Reset all** puts every switch of this game back to **Auto**.
5. Share the log of the run that stopped, and open a **Game problem** issue ([first steps](README.md#opening-an-issue)).
