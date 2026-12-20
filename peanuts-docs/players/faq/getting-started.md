# Getting started

This page takes you from a fresh install to a running game: the first-run setup step by step, then the basics, what the
app is, which devices it needs and where your files go. Your keys and your firmware have a page of their own:
[Keys and firmware](keys-and-firmware.md).

Labels in **bold** are the words the app shows. "Settings" is the gear at the top of Home.

## First run, step by step

### How do I go from a fresh install to a running game?

You need three things from your own console first: your game dumps, your `prod.keys` and a firmware dump. Copy them to
the device, on its own storage or its SD card. Then:

1. Install the APK and open the app. Home shows the setup in place of your library: the **Welcome** screen with the
   app's peanut, still whole. Tap **Set up**. Four steps follow, one at a time, from **Step 1 of 4** to **Step 4 of 4**.
2. **Allow file access**: tap **Allow access**. Android opens its All files access page for Peanuts Native. Turn the
   switch on, then come back to the app. The step now reads **File access allowed**. Tap **Continue**.
3. **Add your keys**: tap **Choose prod.keys** and pick the `prod.keys` from your own console. The message
   **Keys loaded** shows and the step reads **prod.keys added**. Tap **Continue**.
4. **Add your firmware**: tap **A folder** (the firmware's NCA files, unpacked) or **A .zip file** (the firmware zip as
   it is) and pick your firmware dump. A bar runs while the app reads it, then the step reads **Firmware added**. Tap
   **Continue**.
5. **Where are your games?**: tap **Add a folder** and pick the folder that holds your dumps. Add every place you keep
   games, on the phone and on the SD card. If your updates and DLC are in a folder of their own, add it with
   **Updates and DLC in a folder of their own? Add it too**. Tap **Continue**.
6. **All set**: the peanut springs open, **Setting up Peanuts Native** shows while the app reads your folders, and
   Home shows your games as covers. A game that can be built reads **Build needed** on its cover.
7. Tap a cover. The game's page opens, and its main button reads **Build**. Check the game files the page lists, then
   tap **Build**. On Android 13 and newer, Android asks whether the app may send notifications: allow it, so you see
   the build's progress outside the app. [Building](building.md) explains the page and the build.
8. Wait. The cover reads **Building** and how far it is, in percent. You can leave the app while it builds.
9. When the build ends, the app says the game is ready to play and its cover reads **Ready**. Tap the cover to play.
   [Playing](playing.md) explains the rest.

The peanut cracks a little further with each step you finish; a step you leave for later cracks nothing. On a device
with a second screen, that screen explains the step you are on.

### Which steps can wait, and which cannot?

| Step | What it needs | Can it wait? |
|---|---|---|
| **Allow file access** | Android's All files access for the app | No: **Continue** goes on only once access is allowed. |
| **Add your keys** | your `prod.keys` | Yes, with **Later**. |
| **Add your firmware** | your firmware dump, as a folder or a `.zip` | Yes, with **Later**. |
| **Where are your games?** | at least one game folder | No: **Continue** stays dimmed until you add a folder. |

Keys and firmware are needed before your first build, not before the setup ends. When you leave either for later,
the end of the setup reminds you with **Keys later: needed before your first build** or
**Firmware later: needed before your first build**. Until both are in, a game's page shows **Add keys** or
**Choose firmware** where **Build** would be. You can add them any time in Settings › Console (**Keys**,
**Firmware**). See [Keys and firmware](keys-and-firmware.md).

### Why does the app need All files access?

The app reads your games and your firmware where you keep them, on the device or on an SD card, by their path, and
Android allows that only with All files access. The app reads only the folders you add, and nothing leaves the device.

Without it, the firmware step shows **Allow file access: the firmware is read then** and the games step shows
**Allow file access first**. Tap either to open Android's page. A firmware folder you picked before allowing access is
not lost: it is read as soon as you come back to the app with access allowed.

### Why can I not pick the Download folder or the top of my storage?

Android's folder picker does not let an app pick them. The games step offers them as chips instead, once file access is
allowed:

- **Use Download** adds the Download folder.
- **Use the Games folder** adds a folder named `Games` at the top of the storage. When there is none,
  **Make a Games folder** makes it first.

### How do I remove a folder I added by mistake?

Tap its chip on the games step, or its row in Settings › Library. A sheet shows the folder and what the app found in
it. **Remove** takes the folder off the list; the files in it stay where they are.

On the games step each folder's chip names the volume, **Phone** or **SD card**, then the rest of the path, and shows
how many games the app found there.

### Can I go back a step, or stop in the middle of the setup?

Yes. The back arrow at the top of each step goes to the step before, and so does B on a controller. With a controller,
the D-pad moves between the step's choices and A chooses.

If you close the app during the setup, it opens again on the step you were on.

### Why are my games listed without covers, or not at all, before I add keys?

Without keys the app cannot read inside NSP, XCI, NSZ and XCZ files. Until you add them it lists such a file only when
its name contains the game's 16-digit title ID, and then without its cover, its real name or its version. `.nup` files
and dump folders are listed without keys.

When you add your keys, the app reads your folders again by itself. Settings › Library › **Rescan** does the same at
any time.

### Will I see the setup again?

Only when the app has no game folder and lists no games, for example after you remove every game folder in
Settings › Library. Everything the setup asks for is in Settings too: the game, update and DLC folders in
Settings › Library, the keys and the firmware in Settings › Console.

## Basics

### What is Peanuts Native, and is it an emulator?

It runs your own Nintendo Switch game dumps on an Android device. When you add a game, the app builds it once on the
device: it rewrites the game's ARM64 code to run directly on the device's processor and translates its shaders, and
the game's graphics are replayed on Vulkan. After that the game runs directly.

It is not an emulator in the usual sense: it does not emulate the console's hardware while you play. The price is the
build, once per game, and that each game needs its own profile in the app. A game without one reads
**Not Supported Yet** on its cover. The games that have one are listed in the
[README](../../../README.md#supported-games).

### Which devices does it run on?

An Android device with a 64-bit ARM processor, Android 13 or newer, and a GPU with a Vulkan 1.3 driver. The project asks
for a Snapdragon (Adreno) GPU and recommends 12 GB of memory ([What you need](../../../README.md#what-you-need)). It is
developed and tested on the AYN Thor, a dual-screen handheld.

- **Your device:** Settings › Help › **Readiness check** checks whether this device can run your games: Android,
  memory, file access, the GPU and its driver, and each game's needs.
- **Android 12:** the app installs and opens, and the library, settings, imports and saves work, but games need
  Android 13. Starting a game shows **Not ready for this game** and says what can help on that device.
- **Older than Android 12, or not 64-bit ARM:** the app does not install.
- **One screen:** games run. A game's companion, the page that shows its map, items or stats on a second screen, can
  share the screen beside the game while a controller is connected, or open from the in-game menu. See
  [Companions](companions.md).
- **An Arm GPU (Mali, Immortalis):** the device's own driver cannot draw the games, and the screen stays black. Games
  need a PanVK driver build that has placed memory maps; the notice at a game's start says so. See
  [GPU drivers](gpu-drivers.md).

### How much RAM do I need?

12 GB or more is recommended, not required: if a game runs fine on your device with less, that is fine. On a device
with less, builds still run, more slowly: the app runs fewer build workers when the device has less memory in total or
little free memory when the build starts, and halves them again each time Android ended the build's process. Some games
have been played normally on 8 GB phones; large games may run out of memory there, and then 12 GB is the answer. Where
a game was tested with more memory than this device has, the Readiness check says so as a warning.

Settings › Help › **Readiness check** shows the memory as Android reports it, which is less than the number on the
box: a 16 GB device reports about 14.5 to 15.5 GiB.

### How much storage do I need?

Plan for the size of the game plus a few GB. Before a build, the **Space** row of the game page (its Build area, under
**Where and how**) says how much the build needs and how much is free, as a rough estimate. When space looks short the
row turns red and says where it is short, in the game folder or on the device, followed by
"Build still works, but it may run out of space part way." The warning never stops **Build**.

A game compressed as a solid `.nsz` needs room for an unpacked copy while it is imported; the row says how much of the
estimate that is ("only while the compressed game is unpacked").

The app also keeps what each build made, so that the next build of the game after an update, a new DLC or an import
again makes only what changed: at most 4 GB for every game together, the games built longest ago going first, and none
that would leave less than 2 GB free. Settings › Library › **Storage** lists it under **Build caches**, where you can
remove it; that game's next build then takes as long as its first. Freeing space is explained in
[Library](library.md).

### What do I need from my own console?

- Your own game dumps: NSP, XCI, NSZ or XCZ files, `.nup` files or dump folders, with their updates and DLC if you use
  them.
- Your own `prod.keys`.
- Your own firmware dump, as a folder or a `.zip`.

You dump your own games, keys and firmware from your own console. The app ships with none of them, never downloads any
and does not link to places that offer them ([Your keys and games](../../../README.md#your-keys-and-games)).

### Where do my files go?

- **Your dumps** stay where they are, in the game folders you added. The app reads them there. It deletes the original
  dump of a built game only when you ask it to, with Settings › Library › **Free up space**.
- **Builds:** an NSP, XCI, NSZ or XCZ game is first imported into one `.nup` file, in a folder named after the game
  inside its game folder, and its build (its pack) goes into the app's own storage. With Settings › Library ›
  **Load NSP / XCI directly** on, an uncompressed NSP or XCI is built from the file as it is, without the `.nup` copy.
  With a build folder (Settings › Library › **Add folder** › **Builds**), new builds go there instead, the `.nup` and
  the pack together, one folder for each game. The first build folder is the default; a game page's **Destination**
  row picks another for that game.
- **Keys:** your `prod.keys` is copied into the app's own storage. **Firmware:** the app keeps only the fonts and the
  other parts it takes from it, also in its own storage, not the whole dump.
- **Saves** are in the app's own storage, unless you pick a **Save folder** for a game. Settings › Library ›
  **Folders** shows, for one game, where its game files, its pack and its saves are. See
  [Saves and users](saves-and-users.md).

The setup's first screen says it plainly: **Keys, firmware and folders stay on this device.**

### Is it legal to use with my own dumps?

The app runs only dumps you made from your own console, and it contains no game code, firmware or keys. Whether
dumping is allowed depends on where you live. This is not legal advice. Do not share built games or their shaders:
both are made from your game's files.

### Can I play online?

Not in 0.2.0: Nextendo has shut down its servers, so the Nextendo provider is switched off for now. See [Multiplayer](multiplayer.md#can-i-play-over-the-internet).
Peanuts Local plays a game's local wireless mode between devices on the same Wi-Fi: a game that has it shows a
**Peanuts Local** tile on its page. See [Multiplayer](multiplayer.md).
