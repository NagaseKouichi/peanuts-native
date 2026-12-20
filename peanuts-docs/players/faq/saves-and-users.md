# Saves and users

Where a game's save is, how to back it up, bring it back or import one, and the users of Settings › Users: each with a save of their own, a
picture and a name, and the Miis every user shares. amiibo are in Settings › Users too, and have a page of their own: [amiibo](../AMIIBO.md).

## Saves

### Where are my saves, and can I import one?

Saves are in the app's own storage, under `saves/<title ID>`. The game's page › **Saves** shows where (**The save:** and the folder) and has
the rows for it:

- **Back up saves** copies the save into a backup you can bring back. The row says where the backups go (next question).
- **Restore saves** brings back a backup.
- **Import save** takes a save from **A .zip (from Back up saves, or a zipped save folder)** or **A save folder**.
- **Copy to another user** gives the save to another user (see [below](#how-do-a-games-saves-work-with-several-users)).
- **Delete save data** deletes the save, so the game starts from the beginning.

**Import save** also takes a Switch emulator's save folder (Eden and the like), which keeps every game's save under
`user/save/0000000000000000/<user>/<title ID>/`. Pick the game's own folder, the `<user>` folder, or the emulator's whole save folder: the app
finds this game's folder in it and copies only that. When several of the emulator's users have a save of the game, it lists them, the newest
first, each with its files, size and the time it was last saved, and you pick one. A folder that holds no save of this game, or only the
emulator's device save of it, is refused, and nothing is changed. To import another user's save as well, add a user in Settings › **Users**,
pick that user on the game's **Saves** tab, and import again.

Stop the game first: while it runs it holds its save, and these rows say so instead of working. Before a restore, an import, a copy over a
save or a delete, the app backs up the save it replaces, checked file by file, so **Restore saves** can bring it back. The app never deletes a
backup.

To keep the save somewhere else, pick a folder in the game's page › **Files** › **Folders** › **Save folder**. A save from an older version of
the app that is still beside the game is copied into the app's storage at the game's next start; the old folder is kept as it was.

### Can I keep every game's save in one folder, for a sync app?

Yes: Settings › Library › **Add folder** › **Saves**, then pick an empty folder, on the phone or an SD card (the app needs All files access for
it). Each game's save goes in a folder named after its title ID, with its device save (`<title ID>_device`) and the other users' saves
(`<title ID>_user_<user>`) beside it, so a sync app such as Syncthing, a file manager or a save editor can reach them, and they stay when the
app is uninstalled.

- **Setting it** copies every game's save there first, checks each file of the copy, and only then plays from there. Nothing is deleted: the
  saves in the app's storage stay as they were. A game whose folder there already holds a different save (one a sync app brought from another
  device, say) asks which one to keep, showing when each was saved; the one a copy goes over is backed up first.
- **Pick another** and **Turn off** (open the **Saves folder** row) copy the saves the same way, to the new folder or back into the app's
  storage, and ask the same way.
- **When the folder is not there** (an SD card that is out, a folder renamed, All files access taken back), no game starts on an older or a new
  empty save in its place: its card says **Saves folder out of reach**, and **Fix the saves folder** tries again once the folder is back. A
  folder that is gone for good can be turned off with **Turn off anyway**: each game then plays its copy in the app's storage, and setting the
  folder again later asks about each game with two different saves.
- A game with a save folder of its own (**Folders** › **Save folder**) keeps that one.

Beside each save the app keeps working files that a sync app should leave out: `*.lock`, `*.work`, `*.new`, `*.re`, `*.restore`,
`*.restore-set`, `*.old`, `*.pend1`, `*.pend2` and `.*.copying` (in Syncthing, the folder's Ignore Patterns).

### Where do backups go, and do they stay when I uninstall the app?

**Back up saves** says where under its name. When the app can write to its shared folder, the backups go there, a folder for each game, and
they stay when the app is uninstalled. Otherwise **Back up saves** makes a `.zip` in a place you pick, which stays too. The save itself is in
the app's storage, which Android removes with the app: back it up before you uninstall, or keep every save in a
[saves folder](#can-i-keep-every-games-save-in-one-folder-for-a-sync-app).

### Can I back up a save while I play?

Yes. Open the game menu and choose **Back up the save**: it copies the save the game runs on to where **Back up saves** puts its copies, and the
row shows when the newest copy was made. The save itself is only read; if the game saves during the copy, the copy is made again. See
[The in-game menus](../Side-Panel-In-Game.md#the-game-menu).

### Does the app back up my save by itself?

Yes, in two cases. Every restore, import, copy over a save and delete backs up the save it replaces first. And for a game with code mods,
the first start of another app version, another build of the game (with or without mods) or another save folder backs up the save before the
game opens it. **Restore saves** lists these with "(automatic, before a restore)" or "(automatic, before the first start of a new build)"
after their date.

## Users

### Can several people play with their own saves?

Yes. Settings › Users lists the users as cards with their pictures, up to 8. **Add a user** makes one: give a name, and the new user starts
with no saves. Each user has a save of their own in every game, so two people can play the same game without touching each other's progress.

Games show the user's name, and others see it when you play together ([Playing together](multiplayer.md)). Switch games show up to 10
characters: a longer name is kept, but a game may cut it.

Tap a user's card for what you can do with it (on a device with two screens, it shows on the second screen): **Change picture**, **Rename**,
**Remove user**, **Switch to** the user, and **Show saves**. The first user can be renamed but not removed.

### How do I choose who plays?

Every game you start in the app plays as the user playing now, whose card says **Playing now**. With two or more users, switch it in one of
these ways:

- The user's picture at the end of the bar at the top right of Home opens **Profile** (their card in Settings › Users) and **Switch profile**, which switches the
  user playing now.
- **Switch to** on a user's card in Settings › Users does the same.

To be asked, set Settings › Users › **Who's playing?** to **Ask when the app opens and before games from shortcuts or frontends** (it is
**Don't ask** until you change it). Then:

- When the app opens it asks **Who's playing?**. Pick a user and **Continue as** them; turn on **Always** that user to stop asking, which sets
  the row back to **Don't ask**.
- A game started from outside the app, from a home screen shortcut or an emulator frontend ([Launchers](../LAUNCHERS.md)), asks for itself,
  with the user who played that game last picked: **Play as** that user, or turn on **Always** that user **for this game** to stop asking for
  that game.

### How do a game's saves work with several users?

The first user's save is `saves/<title ID>`; another user's is `saves/<title ID>_user_<their ID>` beside it. With two or more users, the
game's **Saves** area shows **Whose save** with a card for each user at its top, starting at the user playing now. Tap one, and the rows work
on that user's save: a backup, a restore, an import or a delete goes to them only, and every question names them.

**Copy to another user** gives the picked user's save to another user. If that user has a save of the game, theirs is backed up first and then
replaced. The game's device save, which some games keep apart from each user's save, is every user's and stays as it is.

A removed user's saves stay on the device and show as **Removed user** on the game's **Saves** area: back them up, copy them to a user, or
delete them. Nothing can be restored or imported into them.

To see one user's saves, open their card in Settings › Users and tap **Show saves**: it lists the games they have a save of, with each save's
size. Tap one to open that game's **Saves** area with this user picked.

### How do I change a user's picture?

Settings › Users, tap the user's card, then **Change picture**. Pick one of your Miis (**Miis**) or one of the console's own pictures
(**Firmware**), choose a **Background** colour, and tap **Use this picture**. **New Mii** and **Edit this Mii** open the Mii editor and come
back with that Mii picked. The console's own pictures come from your firmware ([Keys and firmware](keys-and-firmware.md)).

## Miis

### How do I make a Mii?

Settings › Users › **Miis**, then **New Mii**. The Mii editor has tabs for **Hair**, **Eyes**, **Mouth**, **Brows**, **Nose**, **Face**,
**Extras** and **Body**; **Body** has the Mii's **Name** (up to 10 characters), **Male** or **Female**, **Height**, **Build** and its
favourite colour. **Random** makes a random Mii, **Undo** takes back the last change, and **Done** saves it. Leaving without **Done** asks
first.

Every user shares the Miis, up to 100. Games that ask for a Mii show yours first, then the six default Miis; a game started after a change sees
it. Tap a Mii on the list for **Edit**, **Duplicate** and **Delete**. A deleted Mii is gone from the games' lists, but a game that saved it
keeps its own copy.

The Miis' faces are drawn from your firmware's Mii parts. Without firmware they show as letters: add it under Console in Settings
([Keys and firmware](keys-and-firmware.md)).

### Can I bring my Miis from another emulator?

Yes. Settings › Users › **Miis** › **Import Miis** takes the Miis of Eden, yuzu or Ryujinx. Pick their Mii database, `MiiDatabase.dat`, in
`nand/system/save/8000000000000030`, a `.zip` of the emulator's exported user data, or a `.charinfo` file. The app says how many new Miis it
found and asks before it imports them; Miis you have already are left out.
