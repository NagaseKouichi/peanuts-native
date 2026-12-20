# A build fails, stops or stalls

Find the message the build shows below, then try the steps in order, cheapest first. How building works, how long it takes and how the build queue runs is in [Building games](../faq/building.md).

## Where a build says why it stopped

A game whose build stopped reads **Build stopped** on its cover. Its message is in four places, with the buttons that help:

- **Builds**: tap the game's cover and **Builds** opens at its **History** tab. The row says why in a few words, for example "Stopped: not enough space". Tap the row: it opens with the whole sentence and its buttons, then **Share build log**, **Game page** and **Dismiss**.
- Home's **Building** tab: the game's card shows the message, **Details** (the tools' own words, with **Copy details** for a report), the button that helps, **Share log** and **Dismiss**.
- The game's page (hold the cover), its **Build** area: "The last build stopped" with the same buttons.
- The notification "Building … stopped", with the message's first line. A tap opens **Builds**.

The card's first sentence is meant for you, and it says what to tap. **Resume** goes on from where the build stopped. **Retry** builds again and picks up what it can; on Home's card it opens the game's page, where you tap **Build**. **Dismiss** takes the card away and changes nothing else.

## "Not enough free space" or "The storage is full"

The storage the build writes to is full, or would be. The messages:

- "Not enough free space to import …: its game file needs about … GB, and … GB is free. Nothing was written. Free up some space, then tap Retry."
- "Not enough free space to build …: it needs more than 0.5 GB, and … GB is free. Nothing was written. Free up some space, then tap Retry."
- "The storage filled up while … was imported, so the import was stopped. What it had written was deleted. Free up some space, then tap Retry."
- "… stopped. The storage is full. Free some space, then tap Retry."

The build checks the space before it writes anything, so a game that cannot fit stops at once and the build queue goes on with the next game. **Details** names the folder that is short of space.

1. Tap **Free up space**. It opens Android's storage settings.
2. In the app, Settings › Library › **Free up space** deletes the original files of games that are built already, and Settings › Library › **Storage** finds leftovers the app no longer needs. See [How do I free up storage?](../faq/library.md) for what each keeps.
3. Tap **Retry**.
4. If one storage is always short, build onto another: add a build folder on the other storage (Settings › Library › **Add folder**), then pick it under the game page's **Destination**. See [Building games](../faq/building.md).

Before a build, the game page's **Space** row gives a rough estimate of what the build needs. A compressed `.nsz` file can need about the game's size once more while it is unpacked ("About … GB of it only while the compressed game is unpacked."). A red estimate never stops **Build**: the build checks the space itself. Settings › Help › **Readiness check** warns under **Free storage** when less than 10 GB is free.

**Import again…** writes the new `.nup` beside the old one. Without room for both it says "Not enough free space to import … again" and changes nothing. Its question offers **Delete the old file first…** when that makes room.

## The phone ran out of memory, or Android closed the build

Android ends a process when the phone runs short of memory, and a build is a large one. The messages:

- "… stopped. The phone ran out of memory. Close other apps, then tap Retry."
- "The phone ran out of memory while finding the shaders. Close other apps, then tap Retry."
- "… stopped. Android closed it. Close other apps, then tap Retry."
- "Android closed the build … times while … Close other apps, then tap Retry."
- "The build stopped because its process ended (the phone ran out of memory) and Android did not start it again. What it made so far is kept. Tap Resume on the game's card to go on."

What to do:

1. Close the other apps, and any game running in this app.
2. Tap **Retry** or **Resume**. What the build made is kept. Each time Android ends a build for memory, the next try runs fewer parts of the build at once, so a second try may get through. The app also sizes the build by the phone's memory from the start: a phone with 8 GB runs fewer at once than one with 16 GB.
3. Settings › Help › **Readiness check** shows **Memory**: how much the phone has and how much is free now.
4. If it still stops, build the game on a computer and copy it to the phone ([Building games](../faq/building.md)), or report it (below). The build log's summary says how Android ended the build's processes.

When the app itself ended three times while building the same game, the queue goes on without it: "The app ended 3 times while building …, so the queue went on without it. Its build log says how far it got. Tap Retry to build it again."

## "Paused: the phone is too hot"

The build pauses while Android reports the phone too hot (thermal status severe or worse), and goes on by itself from where it stopped once it has cooled down: at once when the status is light or better, or at moderate after 2 minutes below severe. Nothing is lost. The card says "Paused: the phone is too hot. It goes on from where it stopped when it has cooled down. If the phone does not feel hot, tap Go on anyway." The game's page says "Paused: the phone is too hot", and **Builds** says "Waiting: the phone is hot".

1. Let it cool: take it off the charger, or put it on a cooler. A build on the charger heats the phone more. After two pauses in one build the card says so: "The phone keeps getting hot; building on a charger heats it more. Go on anyway builds without pausing."
2. If the phone does not feel hot, tap **Go on anyway**. It is on the build's card, on **Builds**, on the game's page and in the notification while the queue waits for heat. The build then goes on without pausing for heat, and later builds on this device start that way too. Some devices report a hot phone at ordinary build temperatures, or keep reporting it after they cooled because their thermal report is stuck; this is for them. Only when Android reports the phone critically hot does a build still pause.

Between two games of the queue the same wait shows as "Waiting: the phone is hot" and "The phone is hot. The next build starts when it has cooled down.", with **Go on anyway**.

### The other waits

| What you see | What it means and what to do |
|---|---|
| "Paused: the battery is below 20 %. Plug in the charger to go on." or "Waiting: the battery is low" | The battery is below 20 % and the phone is not charging. Plug it in; the build goes on by itself. |
| "Waiting: a game is running" | A game of this app is open. Close it, and the next build starts. |
| "Waiting for the charger" | Settings › Library › **Only while charging** is on. Plug in, or turn it off. |
| "Waiting for the night" | Settings › Library › **Overnight** is on: new builds start from 23:00 to 7:00. Wait, or turn it off. |
| "A build with mods is running. The next build starts when it has finished." | A build with mods comes first. Wait for it. |
| "Import pack is working on the next game. Its build starts when the import has finished." | Wait for the pack's import. |
| "The build queue is paused" | The queue was paused, for example with **Pause** on **Builds**. Nothing starts until you tap **Resume** there. |

## It sits at the same percentage for a long time

Probably not stuck. A large game can stay on one step for many minutes. Tap its cover: **Builds** shows each step, the step's own percent and the time left. The steps are "Importing the game", "Converting the game's code", "Finding the shaders", "Making shaders for this phone", "Finishing up" and "Installing the companion".

The app watches every build and stops one that is really stuck:

- "The build made no progress for …, so it was stopped. What it made so far is kept. Tap Resume on the game's card to go on.": the build changed nothing and did no work for 30 minutes, or changed nothing for 3 hours while it worked.
- "The build stopped making progress. Tap Resume on the game's card to go on.": the build's process stopped running it for 10 minutes.
- "The import of … made no progress for 30 minutes, so it was stopped and the queue went on. What it had written was deleted.": the import starts over at the next try.

1. Tap **Resume** (or **Retry** after an import).
2. If it stops at the same place again, send its build log (below).

## The build stopped when the screen went off, or when you left the app

A build goes on when you leave the app or the screen goes off, but Android can stop it. The messages:

- "Android did not let the build start in the background. Nothing is lost. Open … and tap Resume on the game's card."
- "Paused: Android allows only so much background work a day. The build of … goes on when you open the app." Android 15 and newer allow a limited time of such work a day.
- "The build stopped because its process ended and Android did not start it again. What it made so far is kept. Tap Resume on the game's card to go on."
- "Stopped by you. What it made so far is kept.": **Stop** on the card or **Cancel** in the notification stopped it.

What to do:

1. Open the app and tap **Resume**.
2. Keep Settings › Screens › **Keep the screen on while preparing** on (it is on unless you turned it off): some phones stop a job once the screen goes off. For a long build, **Screens off** on **Builds** makes the screens black and keeps the device awake.
3. Settings › Help › **Readiness check**, **Battery**: when it says "Battery use is Restricted: Android may stop the app in the background.", tap **Open the app's settings** and allow the app to use the battery without restriction.
4. Keep the phone on its charger for a long build.

If Android ends the app or the phone restarts, the queue goes on when Android starts the app's build service again or when you next open the app, and the game that was building goes on where it stopped.

## "A game file is cut off" or "is damaged"

The import checks every part of the game against the sizes and checksums the game's own files carry. A file that was copied or downloaded only in part, or whose bytes changed on the way, stops the build with its name, and nothing is changed. **Retry** would stop at the same place, so the card offers **Open the game page** instead.

| The message says | What to do |
|---|---|
| "… is cut off, so … was not imported. … The file is shorter than its own contents say, so it was not copied or downloaded completely." | Copy the file again from where you keep your dumps, then build again. |
| "… is damaged, so … was not imported. … Its contents do not match the checksums inside it, so it changed when it was copied or downloaded." | Copy the file again, or dump it again from your console, then build again. |
| "… is damaged, so … was not imported. … One part of it does not read as game data, while its other parts read with your keys, so your keys are fine." | The same: copy or dump the file again. |
| "… is not a game dump the app can read, so … was not imported." | The file is another kind of file with a game's name, or a download that has not finished. Copy it from your own dump again. |
| "… was changed by a tool after it was dumped, so … was not imported." | Its parts are stored decrypted. Dump the game again from your console. |
| "… is damaged or incomplete, so … was not imported. … Copy or compress the file again, or build from the uncompressed file." | A compressed `.nsz` or `.xcz` file. Copy or compress it again, or use the uncompressed file. |
| "… was compressed with settings the app cannot read" | Compress it again with nsz's default settings, or build from the uncompressed file. |
| "… does not match your keys" | A compressed file. Compress it again from your own dump, or build from the uncompressed file. |

A game imported with an older version of the app was not checked this way. If its build stops at "Finding the shaders" with "A game file is damaged: …", the damage is inside its `.nup`: "Copy or dump the game again, then import it again." Put good files in your folders, then tap **Import again…** on the game's page.

### "… does not open with your keys" or "needs a key your prod.keys does not have"

- "… needs a key your prod.keys does not have (…)": your keys come from an older firmware than the game file needs. Dump the keys again from your console after updating it, pick them in Settings › Console › **Keys**, then tap **Retry**.
- "… does not open with your keys": if the same keys build your other games, the file is not a dump the app can read: dump the game again. If no game builds, dump the keys again and pick them in Settings › Console › **Keys**, then tap **Retry**.

## Shaders "are missing, all of them from files that are not in your game files"

The full message reads "… of the … shaders this app knows for … are missing, all of them from files that are not in your game files, for example …. One possible reason is DLC that was not part of the import …". Some of the shaders the app knows for the game come from files your import does not have, and it imported no DLC. The app's guess is that those files come with the game's DLC. It is only a guess: no game is known to need it yet, so a report with the message helps.

The build stops and lets you choose. The card has one of these buttons, by what it found:

1. **Import again with DLC**: DLC for the game was found. It makes the game's `.nup` again with the DLC, then builds. See [Building games](../faq/building.md) for Import again.
2. **Add a DLC folder**: no update and DLC folder is set. Pick the folder that has the DLC, then import the game again.
3. **Open the game page**: add the DLC file on the page's DLC card, then import the game again.

For a game added as a dump folder, the message says instead to dump the game again with its DLC and tap **Retry**.

Or tap **Try anyway**. It asks first ("Try anyway?"), then builds without those shaders: the base game runs, and what the DLC adds is drawn without them. Your game files and saves do not change, and **Import again with DLC** can make them later.

A game the app knows in several versions is not this case: a dump of one version lacks the other versions' shaders, which is normal, and the build goes on.

### Other shader messages

| The message says | What to do |
|---|---|
| "… of the … shaders this app knows for … are not in your game files … Dump the game again and tap Retry, or tap Try anyway.", or "… stopped. Some shaders could not be made. Try anyway builds the game without them, so some effects may not show." | The build tries anyway once by itself ("Trying anyway: …"). If it still stops, your game files may be incomplete or changed: dump the game again, then tap **Retry**. |
| "The game files do not have the shaders this app expects for this game version. If you dumped the game again, tap Retry." | Dump the game again, then tap **Retry**. |
| "The app found no shaders in the game files of …, so the game could not draw and was not built." | Dump the game again, then tap **Retry**. |
| A ready game's message ends "… of its … shaders could not be made, so some effects may not show. Its build log lists them." | The game is built and plays. If something is missing from its picture, report it with the build log. |

### "Finishing graphics setup"

Some games make shaders while they run. Their build starts the game once, behind a progress screen, to collect them.

- "Finishing graphics setup needs the game to start, and a game is running. Close it, then tap Retry."
- "Android did not let graphics setup start. Open the app and tap Retry."
- "Finishing graphics setup stopped with … shaders still missing, so some text or graphics may not show. Tap Retry. If it stops again, share the build log with a bug report."

Close any game that runs, stay in the app, and tap **Retry**.

A ready game's message can end "… of the shaders it makes while it runs were not made in the build, so some effects may not show." The game is built and plays.

## "Building … needs its build kit"

A game's build kit holds its shader list and fixes. The app downloads it from its releases on GitHub to build the game, and keeps it. When it cannot, nothing is started.

| The message says | What to do |
|---|---|
| "… Nothing is downloaded until you allow it, so nothing was started. Tap Allow build kit downloads, or use a kit file." | Tap **Allow build kit downloads**: the build goes on. |
| "… There is no internet now, so nothing was started. Connect and tap Try again, or use a kit file." | Connect, then tap **Try again**. |
| "GitHub is busy, so the build kit was not downloaded. Nothing was changed. Try again in a few minutes." | Wait a few minutes, then tap **Try again**. |
| "The build kit for … did not match its checksum, so it was not used. Nothing was changed. Try again later." | Tap **Try again** later. |

Without internet on the phone, tap **Use a kit file…**: it names the file to download on another device (**Open that page**), then **Pick the file** takes it from this one. See [Building games](../faq/building.md) for build kits and building without internet.

## Other messages

| The message says | What to do |
|---|---|
| "This game version is untested. To try it anyway, open the game page and tap Build anyway." | See [Wrong version](library-and-files.md#wrong-version-or-untested-game-version). |
| "Checking the game files stopped. The app cannot use these game files as they are." | **Details** says why. Check the files on the game's page, or dump the game again. |
| "… has one version's exefs and romfs folders at its top, and Build looks for them in a folder named base." | Make a folder named `base` in that folder, move `exefs` and `romfs` into it, tap Settings › Library › **Rescan** and build again. |
| "The app could not read your keys. Add them again in Settings › Console, then tap Retry." | Pick your `prod.keys` again in Settings › Console › **Keys**, then tap **Retry**. |
| "The app has no game folder to save the imported game in. Add a game folder in Settings › Library, then tap Retry." | Add one with Settings › Library › **Add folder**, then tap **Retry**. |
| "The game's build folder cannot be reached. Connect its storage again, or pick another Build destination, then tap Retry." | Put the microSD card back, or pick another folder under the game page's **Destination**. |
| "This game has an unfinished build in another folder." | Pick that folder (Details names it) as the game's **Destination**, then tap **Build**. |
| "These game files already have an unfinished build of another version." | Let that build finish, or delete its working files, then tap **Retry**. |
| "Installing the dual-screen companion stopped. … is ready to play without it. Tap Retry to try the companion again." | The game is built. Tap **Retry** for the companion. |
| "… stopped on a bug in the app's tools (…), so Retry will stop the same way." or "… this app version's setup for this game lacks its '…' entry" | Look for a newer app version (Settings › App › **Check for updates**), or report it with the build log. |
| "This app version's shader maker does not match the rest of the app, so Retry will not help." | Install the newest release of the app, or report it. |
| "This app version is missing a file it needs for this game. Install the app again, then tap Retry." | Install the app again, then tap **Retry**. |
| "The app crashed while importing …'s game files, so the queue went on without it. What the import wrote was deleted." | Tap **Retry**. If it crashes again, report it with the build log. |
| "The build stopped because of a problem in the app. Tap Retry. If it stops again, share the build log with a bug report." | Tap **Retry**; if it stops again, report it. |

## What to send

When **Retry** or **Resume** stops the same way, report the build. The build log puts everything a build of one game left into one `.zip`, small enough for an issue:

1. Tap **Share log** on the game's card, **Share build log** on its row in **Builds**, or the game's page › **Help** › **Share log…** (**Share build log** for a game not built yet). Settings › Help › **Share log** works too.
2. When the game also has a game run's log, it asks which one: pick **Newest build**. Each choice says when it ran and how it ended.
3. Tap **Share**, or **Save to a folder** and attach the file from there. Its name starts with `build-log-` and the game's title ID.

The `.zip` holds the build's own log (what the import and the build did, from which files, with how much memory and space), each step's log, the job's settings (a value whose name looks like a key, a token or a password keeps its name only), the app's messages of the build and of crashes, and a summary: the app version, the device, its memory and free space, and how Android ended the app's processes. It never holds your keys, game files, `.nup` files, saves or packs. Folder paths and game names are in it.

Open the issue with the **Build problem** form and attach the `.zip` as it is. The form also asks for the card's message word for word and the step it stopped at. See [Troubleshooting](README.md) for the other forms and what they ask.
