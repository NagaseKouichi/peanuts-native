# Keys and firmware

This page covers your `prod.keys` and your firmware dump: how to add them, what the app takes from them, what each of
their messages means, and what to do when a build or a game asks for them.

Labels in **bold** are the words the app shows. Both come from your own console: the app contains no keys and no
firmware, and it never downloads them ([Your keys and games](../../../README.md#your-keys-and-games)).

## Keys

### How do I add my keys?

Pick your `prod.keys` in any of these places. Each opens the same picker:

- The first-run setup, step 2 (**Add your keys**): **Choose prod.keys**.
- Settings › Console › **Keys**. A sheet **Firmware and keys** says "Firmware and keys should be the same version.";
  tap **Choose keys**.
- A game's page while keys are missing: its main button **Add keys**, or **Add keys…** in its Build area.

Then:

1. Android's file picker opens, with the note **Pick your prod.keys**. Pick the `prod.keys` file from your own console.
2. The app checks the file before it keeps it, and copies it into its own storage. You can move or delete your copy
   afterwards.

What you should see: the message **Keys loaded**. Settings › Console › **Keys** then reads
**prod.keys is in the app (N bytes)**, and in the setup the step reads **prod.keys added**.

### Which keys must the file have?

The app takes a `prod.keys` that has `header_key` and `key_area_key_application_00`. A file larger than 1 MB is
refused: no `prod.keys` is that large.

Each game, update and DLC also needs the keys of its own key generation (`titlekek_<nn>`, `key_area_key_application_<nn>`
and the like), and so does the firmware's font archive. A `prod.keys` that lists `master_key_<nn>` and
the key sources, as a full key dump does, also works when the keys derived from them are missing: the app derives
them.

### The app says "That file is not a prod.keys the app can read". What is wrong?

The file you picked is not a usable `prod.keys`: it lacks `header_key` or `key_area_key_application_00`, is not a keys
file at all, is larger than 1 MB, or could not be read from where it is.
Nothing was changed: keys you added before stay as they were.

The whole message is "That file is not a prod.keys the app can read. Your keys were not changed. Pick the prod.keys from
your own console, the same version as your firmware." During the first-run setup, the keys step says it instead:
**Not a prod.keys. Nothing was changed.**, with **Choose another file** and **Later**.

Pick the `prod.keys` from your own console again. If you picked it in a cloud app, copy it to the device first and pick
it there.

### A build stops with "needs a key your prod.keys does not have". What now?

The stopped build says which file and which key, for example
"… needs a key your prod.keys does not have (titlekek_0c), so … was not imported." Your keys were dumped on an older
firmware than this game, update or DLC needs, so they lack the key of its generation. A build with the same keys stops
the same way again.

1. Update your console, then dump the keys again from it.
2. Pick the new file in Settings › Console › **Keys**.
3. Tap **Retry** on the stopped build.

### A build stops with "does not open with your keys". What now?

None of the file's parts read with your keys, so the game was not imported.

- If the same keys build your other games, the file is not a dump the app can read: dump the game again from your
  console.
- If no game builds, your keys are the problem: dump them again from your console, pick them in Settings › Console ›
  **Keys**, then tap **Retry**.

More on stopped builds: [Builds](../troubleshooting/builds.md).

## Firmware

### How do I add the firmware?

1. Add your keys first: the firmware is read with them.
2. Open the firmware choice in any of these places:
   - The first-run setup, step 3 (**Add your firmware**): **A folder** or **A .zip file**.
   - Settings › Console › **Firmware**. A sheet **Firmware** asks: **Folder** or **Zip file**.
   - A game's page while the firmware is missing: its main button **Choose firmware**, or **Choose firmware…** in its
     Build area.
3. Pick your firmware dump:
   - **Folder** (**A folder** in the setup): the folder your firmware is unpacked into, with the note
     **Pick your firmware folder**. The app looks for the `.nca` files in it and in up to three folders below it. The
     folder must be on the device or its SD card.
   - **Zip file** (**A .zip file** in the setup): the firmware `.zip` with the `.nca` files inside, with the note
     **Pick your firmware zip**. A zip on the device or its SD card is read where it is. A zip from another app, a
     cloud app for example, is copied into the app first: **Copying the firmware zip, N of M MB**.
4. Settings › Console › **Firmware** reads **Reading the firmware…**; the setup shows a bar.

What you should see: Settings › Console › **Firmware** reads **Firmware added from** and the folder or zip you picked,
and in the setup the step reads **Firmware added**.

### What does the app take from the firmware?

- **The shared fonts** games draw their text with. Two must be in the firmware: FontStandard (`0100000000000811`) and
  FontNintendoExtended (`0100000000000810`), which has the button icons. The Chinese and Korean fonts are taken too.
- **The Mii parts.** Miis are drawn from them.
- **The console's own profile pictures.** A user's **Change picture** (Settings › Users) offers them under
  **Firmware**.

The app does not copy or install the rest. You can delete the firmware dump from the device afterwards. If you keep it
where you picked it, an app update that takes more from a firmware than before reads it again by itself, once;
otherwise choose the firmware again in Settings › Console › **Firmware**.

### What do the firmware messages mean?

Settings › Console › **Firmware** shows **Firmware not added:**, the reason, and "Firmware and keys should be the same
version." Most reasons start with the folder or zip you picked. During the first-run setup, the firmware step shows
**Not read. Pick your own console's firmware, the same version as your keys** instead.

| What the row says | What it means | What to do |
|---|---|---|
| **add your prod.keys first (Keys, above). The firmware is read then; choose it again if it is not.** | No keys are in the app yet. In the setup: **Add your keys first: the firmware is read with them**, with **Go to keys**. | Add your keys. The app then reads the firmware you picked by itself; if the row still says this, choose the firmware again. |
| **no NCA files not found among 0 NCAs** | The folder or zip holds no `.nca` files the app could find. | Pick the folder or zip of a full firmware dump. A folder must hold the `.nca` files, or be at most three folders above them. |
| **the shared font archives were not found among N NCAs** | It is a firmware dump, but the font archives are not in it. The message says which one is missing. | Dump the firmware again, complete, and pick it again. |
| **cannot read FontStandard 0100000000000811 from the firmware: prod.keys has no key_area_key_…** (or FontNintendoExtended), then **Check that your keys match this firmware.** | The font archive is there, but your keys lack the key of its generation: the firmware is newer than your keys. | Pick keys dumped on the same firmware (Settings › Console › **Keys**), then the firmware again. Picking the same firmware with the same keys gives the same message. |
| **zip: no end-of-central-directory record found (not a zip, or truncated)** | The file is not a zip, or it was cut off when it was copied. | Copy the zip to the device again and pick the new copy. |
| **could not copy the zip** | The zip could not be read from the app it came from. | Copy the zip to the device or its SD card and pick it there. |
| **Waiting for file access: allow All files access for the app, and the firmware is read.** | You picked a folder before the app had All files access. In the setup: **Allow file access: the firmware is read then**. | Allow it: the dialog **Allow file access** has **Open settings**. The firmware is read when you come back to the app. |

Picking a cloud folder brings the dialog
"That folder is not on the phone's storage (a cloud provider, say). Pick one on the phone or its SD card." Pick a
folder on the device or its SD card. An SD card or USB drive that Android shows but the app cannot open yet brings
"That SD card or USB drive is not readable yet. Wait a moment, then pick the folder again." Some devices take a moment
after the drive is plugged in.

A firmware that cannot be read changes nothing: the fonts from a firmware you added before stay in use.

### When do I need the firmware, and why does the app ask for it?

Before the first build. Until both your keys and your firmware are in the app, a game's page has no **Build**: its main
button reads **Add keys** (with "Then the firmware, then Build" when the firmware is missing too) or
**Choose firmware** (with "Needed once, before the first build"). Its Build area says which is missing:
**Keys and firmware are needed before building.**, **Keys are needed before building.** or
**Firmware is needed before building.** A built game's **Rebuild** stays off for the same reason.

Games take their text fonts from the firmware. Android's own fonts lack characters some games need, and those games
stop at their start without the firmware's fonts: The Legend of Zelda: Echoes of Wisdom and Kirby's Return to Dream
Land Deluxe are two of them. If the app has no firmware fonts when you play one of these, Play shows the dialog
**Firmware needed** instead of starting the game:

- **Choose firmware…** opens the same **Folder** or **Zip file** choice. Add your firmware, then tap the cover again.
- **Play anyway** starts the game without the fonts. It stops at startup this way.
- **Cancel** goes back.

### Do I have to build a game again after adding the firmware?

No. A built game takes the firmware's fonts and Mii parts at its next start: the app sets them for every built game each
time it reads your folders, and again before Play.

## Both

### Do my keys and my firmware have to be the same version?

They should be: the app says "Firmware and keys should be the same version." The firmware's font archives are locked
with the key generation of that firmware, so keys dumped on an older firmware cannot read them, and newer games and
updates need newer keys too. Dump both from your console at the same time, after its last update.

### Can I replace or remove the keys or the firmware?

Replace: pick again in Settings › Console (**Keys**, **Firmware**). New keys take the place of the old ones only when
the app accepts them, and a new firmware's fonts take the place of the old ones only when they were read.

Remove: the app has no button for it. Both are kept in the app's own storage, not in your folders.

### Do my keys or my firmware leave the device?

No. The setup's first screen says **Keys, firmware and folders stay on this device.**, and a game's page that asks for
them says **They stay on this device. Nothing is uploaded.** The app reads your files with your keys on the device and
never sends the keys anywhere.

Keep it that way yourself: never attach your `prod.keys`, a key's value or your firmware to an issue or a message. The
names of keys, as the messages show them, are fine to share.
