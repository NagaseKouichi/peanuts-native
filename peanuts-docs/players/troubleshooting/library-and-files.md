# A game is missing, or its files are

Find what Home or the game's page shows below, then try the steps in order, cheapest first. Where the app looks for games, what the labels on a cover mean and how versions work is in [Your library](../faq/library.md); this page is for when something goes wrong.

## "No games found in …"

Home found no game in your game folders. The full line reads "No games found in …. Put NSP, NSZ, XCI, XCZ, .nup files or dump folders there, then Rescan (Settings › Library)."

1. Put your game files in the folder the line names, or add the folder they are in: Settings › Library › **Add folder** › **Games**.
2. Tap Settings › Library › **Rescan**.
3. Still nothing? Go through [A game you added is not on Home](#a-game-you-added-is-not-on-home).

## Home shows "Allow file access"

The app may not read your folders. It needs Android's All files access to read dump folders and the games in your folders where they are; a `.nup` picked with the file picker does not need it.

1. Tap **Allow file access** on Home. Android's settings open at the app.
2. Allow access to all files, then come back to the app. If a game is still missing, tap Settings › Library › **Rescan**.

Settings › Help › **Readiness check** shows the same under **All files access**, with an **Allow file access** button. A message such as "… cannot be read. Check that All files access is on." means the same.

## A game you added is not on Home

The scan did not find it. Check, quickest first:

1. Tap Settings › Library › **Rescan**: it reads the folders again, for files you added while the app was open.
2. Is the file in a folder listed in Settings › Library? Each folder is read two folders deep. A file deeper than that is not found: move it up, or add the folder it is in with **Add folder**.
3. Is it a file the app reads? `.nsp`, `.xci`, `.nsz`, `.xcz`, `.nup`, or a dump folder in a layout the app knows ([Your library](../faq/library.md)).
4. Is it in a folder the scan skips? It does not go into folders named `mods`, `load` or `atmosphere`, nor into a folder whose name starts with a dot. A folder with `exefs` at its top whose `exefs` lacks the game's `main`, `main.npdm` or `sdk` is taken for a mod, not for the game.
5. Is file access allowed? See [Home shows "Allow file access"](#home-shows-allow-file-access).
6. Are your keys added (Settings › Console › **Keys**)? Without them the app reads an NSP, XCI, NSZ or XCZ file by its name only: a file whose name has no 16-character title ID is not found, and every version reads as the base game. Add the keys, then **Rescan**.
7. Is it listed after all, as **Not Supported Yet**? A game this app version does not include has that label and a tab of its own (below).
8. Is it hidden? A built game whose storage is not there is hidden, and a button beside the tabs says how many are (see [the microSD card](#games-are-gone-after-the-microsd-card-was-removed)).

The game's page can say "These game files are not in your game folders, so the app cannot list them here. Add the folder they are in under Settings › Library › Folders to build the game again from this page." Add that folder, then **Rescan**.

## "Not Supported Yet"

This app version has no profile for the game, so it cannot build or play it. Its page says why, most often "This app version does not include …. Install an app version that includes it." Nothing in your files changes that.

1. Settings › **About** › **Games** lists every game this version includes.
2. Look for a newer app version: Settings › App › **Check for updates** ([Updates](../faq/updates.md)).
3. Some games come with the releases' build kits, without an app update, while build kit downloads are allowed ([Building games](../faq/building.md)). Such a game shows from the next start of the app.
4. If no version includes the game: requests for new games are not taken as issues. The README's [Supported games](../../../README.md#supported-games) lists what the app builds.

When the page says "These game files hold only the Switch game. This app version runs …, which they do not hold.", the app runs that game's Nintendo Switch 2 Edition: dump the game again with its upgrade, then add the new game files.

## "Wrong version" or "Untested game version"

The app supports the game, but not the version your files would build. The cover reads **Wrong version**, the version's card on the game's page is marked **Untested**, and **Build** is off with "Untested game version". A build that stops for it says "This game version is untested. To try it anyway, open the game page and tap Build anyway."

1. See which update the app builds: Settings › **About** › **Games** › the game, under **What you need**. With your files it also says "Your files have an update this app does not build" and which update to dump.
2. If you have that update, put it in a game folder or an update and DLC folder, then Settings › Library › **Rescan**. Or tap **Choose** (or **Choose another**) on the game page's **Update** card and pick it; **Pick a file…** takes one from elsewhere.
3. If the base game alone is a version the app builds, choose **No update** there.
4. Every version reads as the base game, though you have an update? Add your keys (Settings › Console › **Keys**), then **Rescan**.
5. Otherwise dump the update the app names from your own console.

When it is fixed, the card's mark reads **Recommended**, or **Supported, slower first build**, which is fine too. **Build anyway**, under **More ways** on the game's page, tries an untested version after a question; see [Your library](../faq/library.md) for what can go wrong, and say so in any report about such a game.

## "File gone" or "Game file gone"

A file of the game is no longer where the app found it: it was moved, renamed or deleted, or its microSD card was taken out. A game not built yet reads **File gone**, and its **Build** is off with "Pick the file again first". A built game asks when you start it: "Game file gone", with **Pick it again**, **Remove** and **Cancel**.

1. Put the file back, or put the card back in.
2. Tap Settings › Library › **Rescan**.
3. If you moved the whole folder, add it again with Settings › Library › **Add folder**, then open the old folder's row and remove it from the list (its files stay where they are).
4. For an update, tap **Choose another** on the **Update** card and pick the file where it is now. For a built game, tap **Pick it again**.

**Remove** asks first, then takes the game off the list only; its saves and its pack stay, and a **Rescan** that finds the file brings it back. A game read straight from its NSP or XCI files (Settings › Library › **Load NSP / XCI directly**) needs them where they are at every start: "Put the missing original NSP/XCI file back before playing or rebuilding."

## Games are gone after the microSD card was removed

A built game on the card is hidden while the card is out, and nothing is deleted. A button beside the tabs on Home says how many are hidden, with **Show**.

1. Put the card back.
2. Tap Settings › Library › **Rescan**. The games come back.

Games on the card that are not built yet are not found while it is out. Take the card out only while no build runs and no game from it is open: a build whose build folder is on the card stops with "The game's build folder cannot be reached. Connect its storage again, or pick another Build destination, then tap Retry." Put the card back and tap **Retry**, or pick another folder under the game page's **Destination**. See [Builds](builds.md) for the other build messages.

## A cover shows only a letter

The app has no cover picture for the game: a `.nup` made by an older version of the app may carry none, and its original file is gone.

1. Put the game's original NSP or XCI, or one of its updates, into a game folder once and tap Settings › Library › **Rescan**. The app then keeps the cover beside the `.nup`, and you can delete the original again.
2. Or choose a picture: hold the cover to open the game's page, then **Game options** › **Pictures** › **Cover** › **Choose a picture…**.

The game plays the same either way.

## "No base game found. Only an update or DLC is in the folder."

The app found an update or DLC of the game, but not the game itself. Put the base game's file in a game folder, then tap Settings › Library › **Rescan**. A dump folder that holds only an update (`updates/<version>/`) carries the whole game and is found as the game.

## What to send

A missing game, **Wrong version**, **File gone**, file access and storage go to the **Setup or app problem** form. Say what the cover and the game's page show, word for word, and paste the Readiness check's report (Settings › Help › **Readiness check** › **Copy report**). See [Troubleshooting](README.md) for the forms. A game this app version does not include is not a bug: see [Not Supported Yet](#not-supported-yet).
