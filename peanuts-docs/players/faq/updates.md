# Updates

How the app updates itself, what to do when an update does not go through, what an update means for your games, saves and mods,
and how build kits and mod kits get their updates. Labels in **bold** are the words the app shows.

## Updating the app

### How do I update the app, and what happens to my games?

The app asks GitHub for a newer version once each time it starts. When there is one, its page opens once, with what the version
brings. After that, an **Update** button in Home's header and Settings › App › **App update** lead back to it. Settings › App ›
**Check for updates** (or the same button in Settings › **About**) asks again at any time.

1. On the version's page, tap **Update**. The app downloads it and checks the file.
2. When it reads **Downloaded and checked**, tap **Install**. Android asks once whether to install it; nothing is installed
   without your yes.
3. The app closes, and its next start is the new version. A pop-up says it is installed.

Games, builds, saves, mods and settings stay. Nothing is downloaded or installed on its own.

On the version's page, **Later** closes it, and **Skip** with the version number removes Home's button until a newer version
comes; Settings › App › **App update** still leads to it. Home's button shows where the update is: **Update**, the percent while it
downloads, **Paused**, or **Install** once it is downloaded.

Only the release app looks for updates. Android does not install an older version over a newer one.

### What if the download stops or the update does not install?

The page says what happened, what is kept and what to do, with the button that does it. The installed app stays as it is,
whatever happens. The most common ones:

- **Pause**, or the app closes: what is downloaded is kept, also when you close the app. **Go on** continues where it stopped.
  **Delete download** throws it away. You can leave the page while it downloads: the download goes on while the app is open.
- **This network may cost money**: you are on mobile data or another metered network. **Download now** goes on; or connect to
  Wi-Fi and go on there. Nothing of the download is lost.
- **No internet** or **GitHub did not answer**: once you are online, tap **Go on** (or **Try again**). The download goes on where
  it stopped.
- **GitHub limits downloads from this network**: GitHub allows only some requests an hour for each address, and some networks
  share one. The message says when to try again, or use another network.
- **Not enough space**: the message says how much is needed, how much is free and how much to free up. **Open storage** opens
  Android's storage settings.
- **A game is running** or **A build is running**: installing closes the app. Save in the game and close it, or wait for the
  build (or pause it in **Open Builds**), then **Install**.
- **Installing is not allowed yet**: Android asks once whether Peanuts Native may install apps. **Open Android settings** opens
  that switch. The download is kept.
- **Not installed**: you or Android closed the question. The download is kept, so you can install it any time.
- **Signed by someone else**, or **It does not fit the installed app**: the file is not from the same source as your app, and it
  was not installed. Do not uninstall the app to get around it: that can delete your games and saves.
- **The download is damaged**: it was deleted and not installed. **Download again** starts over.

### What does Beta updates do?

A new version is a pre-release on GitHub for about a day before it becomes a full release. With Settings › App › **Beta updates**
on, the app offers it already then, marked "(beta)" after its version. Off, the app offers only full releases, and a beta on
offer goes at once. A beta you have installed stays until the next update.

### Where do I see what a version brought?

Settings › App › **Changelog** shows the notes of the version you have. They come from the app's releases on GitHub once and are
kept, so they show without internet after that. A newer version's page shows its notes before you update.

### How do I tell which version I have?

Settings › **About** shows it under the app's name, for example `peanuts-native-0.2.2.1`. A test build ends in `-dev`. Every log
starts with it too, so a log you share says which version made it.

## After an update

### Do I need to rebuild my games after an update?

No, a built game keeps playing. An update can change how a game's code and shaders are made, though, and a game built by an
earlier version keeps the old result until it is built again. To see where a game stands, hold its cover, open **Build** on its
page, and read the line in the **Rebuild** card:

- "Built with this app version": nothing to do.
- "Built with" an earlier version, with a note that this app version makes shaders in a new way: the game plays with the shaders
  it has until they are made again once, with **Rebuild** or **Update shaders**.
- A warning that the game's graphics were prepared with an earlier Peanuts Native and miss the graphics fixes since then: only
  **Rebuild** brings them.

When the game's page shows **Shader update** with **Optional** beside the game, the game plays as it does now. Tap it, then
**Update shaders**: the app first tries to bring the shaders up to date in a few seconds, and otherwise opens the **Build** area,
where **Rebuild** makes them again.

**Rebuild** makes again what no longer fits this app version and keeps the game's files, and **Play** keeps working with the build
the game has until the new one is done. Your saves are not touched. It is quick when little changed; making all of a big game's
shaders again can take a long time, so keep the device charging. More in [Building](building.md).

### Will I lose my saves?

No. An update keeps the app's storage, and the saves are in it. For a game with mods that carry code, the first start of a new
build backs up the save first, so **Restore saves** in the game's **Saves** can bring back the save from before; it is listed as
"automatic, before the first start of a new build". For other games, use **Back up saves** before you update if you want a copy.

Uninstalling the app can delete your saves: Android asks whether to keep the app's data. Back them up first. More in
[Saves and users](saves-and-users.md).

### Why does Play wait for a game with mods after an update?

A game with mods that carry code plays them from its build with mods. After an app update that build may have to be made again,
and until it is ready, **Play** waits for it and says how far it is: without its mods the game could write over the save you made
with them. The build starts by itself when you open the game's page or tap **Play**. See
[What is a build with mods?](mods-and-cheats.md#what-is-a-build-with-mods)

## Build kits and mod kits

### Do my built games play after the app got smaller?

Yes. When you update from a version that carried every game's shader lists to one that downloads build kits, the games that are
built keep playing as before, without a kit and without internet. A new build needs the game's build kit, a small file from
Peanuts Native's releases on GitHub.

At the first start, **Your games stay as they are** asks once: **Download for my games** (with the size) gets the kits of your
games now, on Wi-Fi; **Ask me when I build** leaves it to each build. Nothing is downloaded before your yes, and you can change it
in Settings › App › **Build kits**. Android does not install an older version over a newer one.

### How do build kits get updated?

In an app that downloads build kits, Settings › App › **Build kits** decides when:

- **Download build kits**: off, nothing is downloaded, and a game builds only with a kit already on the device or a kit file.
- **For my games** keeps the kits of the games in your library up to date, **For all games** gets every game's kit once, and
  **Only when I build** downloads a game's kit when you build it.
- **Use mobile data** lets those downloads use mobile data too; otherwise they wait for Wi-Fi.
- **Check now** looks at once, and **Use a kit file…** takes a kit downloaded on another device, for building without internet.

A newer kit changes nothing in a game that is built. The **Build kit** row in the game's **Build** area then says "Version" with the
new number "is ready, rebuild to use it"; tap the row for **What's new in the build kit**, and tap **Rebuild** when you want it.
How a kit is used in a build: [Building](building.md).

### How do mod kits get updated?

They come with build kits in an app that downloads them, or under Settings › App › **Mod kits** in an app that brings its build
kits. A newer mod kit changes no installed mod until you tap **Update to** in the game's **Mods & Cheats**. See
[Mod kits](mods-and-cheats.md#mod-kits).
