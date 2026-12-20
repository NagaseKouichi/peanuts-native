# GPU drivers

The GPU driver draws every game's picture. This page covers which driver to use, how to add, pick and remove one for
all games or for one game, and how to check which one a game ran on. A picture that looks wrong, objects that are black
or missing, and a hot device are on [Graphics problems](../troubleshooting/graphics.md) and
[Performance and audio](../troubleshooting/performance-and-audio.md).

## About drivers

### What is a GPU driver here, and do I need a custom one?

The GPU driver is the Vulkan driver that draws the game's picture. Your device has one of its own, which the app calls
**System**. A custom driver is one you install into the app: the app loads it for games only, and nothing on the device
changes. Most custom drivers are Turnip, the open Mesa driver for Snapdragon (Adreno) GPUs.

You need a custom driver when the device's own driver lacks something games need. Games need Vulkan 1.3 and placed
memory maps, among other things. When one is missing, the check before a game starts says so (**Not ready for this
game**, with the missing items by name), and Settings › Help › **Readiness check** shows it too. On a Mali or Immortalis
GPU this is always the case: see [Can a Mali or other non-Adreno device use a custom
driver?](#can-a-mali-or-other-non-adreno-device-use-a-custom-driver)

Try one when a game is slow, draws wrongly or stops on the driver you use now. A driver can make one game better and
another worse, so a game can have a driver of its own ([how](#how-do-i-pick-a-driver-for-all-games-or-for-one-game)).

### Which driver is recommended?

On a Snapdragon (Adreno) GPU, Turnip: the app says so when a game is about to start on the system driver (next
question), and the [list of what you need](../../../README.md#what-you-need) recommends it too. The app's lists do not
mark one build as the best. To choose one:

- open a source under **Add a driver**. The line above the sources names your GPU and the family to look for, for
  example "This phone's GPU is Adreno 740. Look for drivers made for Adreno 7xx." Each file says which GPUs it is made
  for, and a file made for another family says **Not made for this phone's** GPU;
- leave out a build the app marks as broken on your device ([below](#why-does-the-app-say-a-driver-draws-broken-on-this-phone));
- on a Mali or Immortalis GPU, take a PanVK build with placed memory maps
  ([below](#can-a-mali-or-other-non-adreno-device-use-a-custom-driver)).

Whichever you use, name it when you report a bug: the issue forms ask for it.

### Why does the app ask about Turnip before a game starts?

When a game is about to start on the system driver of a Snapdragon GPU (or of a GPU the app has not checked yet), the
app asks first: **Turnip recommended**, "You're about to play with the system GPU driver. We recommend Turnip for better
game compatibility and stability."

- **Choose driver** opens the game's page and its **GPU driver** page, where the driver you pick is for this game.
- **Play anyway** starts the game on the system driver this time. The question comes again at the next start on the
  system driver.
- **Cancel** stays on Home.

The question does not come once the game starts on a custom driver. If it adds "An extra driver setting is forcing the
system driver", a driver is picked, but a driver line elsewhere makes the game start on the system driver: in Settings ›
Developer › **Advanced**, in the game's **Advanced** area (its switches or its **Extra environment**), or in an
`env.txt` file. Change that line to use the driver you picked.

### Why does the app say a driver draws broken on this phone?

Some driver builds are known to draw wrongly on some GPUs. The app marks such a driver and asks before a game starts
with it, but blocks nothing.

The one known so far is **Turnip v27.0.0-R3** on Adreno 7xx GPUs, such as the AYN Thor's Adreno 740: the game's
picture is striped, and the app's own screens (the stats page, the in-game menus) blink or break. Turnip 27.0.0-R2 or
another driver works.

- On both GPU driver pages, the driver's row has a line in red: "Turnip v27.0.0-R3: draws broken on this phone (striped
  picture, broken menus). Use another driver."
- At each start of a game with it, the app asks: **GPU driver problem**, "This GPU driver draws broken on this phone:
  the picture and the app's own screens can be striped or blink. Turnip 27.0.0-R2 or another driver works." **Change
  driver** opens the game's GPU driver page, **Play anyway** starts the game with it, **Cancel** stays on Home.
- The game's log gets a line that starts with `[RED] GPU driver:` and names the build.

The app knows the build by what the driver reports about itself, not by the name of its zip or its folder, so a
renamed copy is marked too.

## Installing a driver

### How do I install a driver from the app's Download list?

You need an internet connection. The app reads nothing from the internet until you open a source.

1. Open the GPU driver page: Settings › Graphics › **GPU driver**. For one game only: hold the game's cover, then
   **Graphics** › **GPU driver**.
2. Under **Add a driver**, tap a source. Its page lists its GitHub releases, newest first, eight at a time (**Show
   older releases** shows more). Each release shows its name and date ("Pre-release" before the date of one its
   source marks so), and **Notes** opens its release notes.
3. Each file shows its size and the GPUs it is made for. Tap **Install** on the one you want.
4. The progress shows the megabytes loaded, then **Installing**.

When it is done, the file says "Installed and picked" with the driver's name, and "It applies from the next game
start." On a game's page the line ends in "for this game": the driver is picked for that game only.

A file you installed before says **Installed from this file**, and its button reads **Install again**. A file made for
another GPU family says **Not made for this phone's** GPU; its **Install** asks first, since games may not start with
it.

The sources, with the line the app shows for each:

| Source | What the app says about it |
|---|---|
| **Mr. Purple Turnip** | Turnip, the open Mesa driver, in one build for Adreno 6xx, 7xx and 8xx. |
| **KIMCHI Turnip** | Turnip builds, and Qualcomm's own drivers taken from other devices. |
| **whitebelyash Turnip CI** | Turnip test builds aimed at Adreno 8xx. Its author calls them unstable. |
| **Weab-chan Freedreno CI** | Turnip built from Mesa every two weeks, with builds for some phones' quirks. |
| **GameHub Adreno 8xx** | Qualcomm's drivers from GameHub, for Adreno 8xx (Snapdragon 8 Elite). |
| **StevenMXZ Turnip and Qualcomm** | Turnip builds and Qualcomm's own drivers, most of them for Adreno 8xx. |
| **Balemuni Turnip** | Turnip builds for Adreno, including an edition tuned for Snapdragon 8 Gen 2. |
| **PanVK for Mali** | Mesa PanVK builds for supported Mali and Immortalis GPUs with Arm's kbase kernel driver. |
| **PanVK faux123** | PanVK builds for Mali-G57, G77, G610 and G710. From v1.1.5 with placed memory maps on G57 and G77. |

If a source does not load, its page says "The releases did not load:" and why, with **Try again**:

- "no connection to GitHub" or "GitHub did not answer in time": check the connection and try again.
- "GitHub's limit for this hour is reached": GitHub limits how often a device may ask. Wait, then try again.

If an install fails, the file says "Not installed:" and why, then "The drivers and your choice are as they were."

### How do I install a driver from a zip I already have?

1. Open the GPU driver page (Settings › Graphics › **GPU driver**, or the game's own).
2. Under **From a file**, tap **Pick a zip file**.
3. Pick the zip in Android's file picker.

The line under the section says "Installed and picked" with the driver's name, or "Not installed:" and why. The zip
must be a driver package in the layout other Android emulators use: the driver's library, and a `meta.json` that names
it.

Zips you copy into the app's own `gpu_drivers` folder (in `Android/data`, in the app's folder, under `files`) are
listed under **From a file** by name ("In the app's driver folder."), each with **Install**.

A driver whose name is the same as an installed one replaces it, once the new one has passed its checks. The zip itself
stays where it is.

### Can a Mali or other non-Adreno device use a custom driver?

Turnip and Qualcomm's drivers are for Adreno GPUs only. A Mali or Immortalis GPU can use PanVK, the Mesa driver for Arm
GPUs, from **PanVK for Mali** or **PanVK faux123** under **Add a driver**. An Xclipse GPU (Samsung Exynos, AMD's RDNA
design) can use RADV, the Mesa driver for AMD GPUs, as a zip under **From a file** (no source here offers it): on a
Galaxy S25 FE (Exynos 2400, Xclipse 940, Android 17)
a RADV Xclipse build (Mesa 27.0.0-devel, `cc87fdf`) passed the app's readiness check on release 0.1.11 and
ran Crash Bandicoot N. Sane Trilogy at 60 fps (log median) and The Legend of Zelda: Breath of the Wild 1.6.0 in handheld
mode at 48 fps: 60 for its first minute, then 40 to 58 as the phone grew hot and lowered its clocks. On a PowerVR GPU the
system driver is the only one.

On a Mali or Immortalis GPU, the device's own driver has no placed memory maps. Games need them to show their picture:
without them the screen stays black while the game runs. So on these devices **System** is no way out, and not every
PanVK build has them either. Under **Add a driver** the app says so: "Games need a PanVK build with placed memory maps,
and not every build has them. Check the release notes for your GPU model." **PanVK faux123** says its builds have them
on Mali-G57 and G77 from v1.1.5.

The check before a game starts tells you which case you are in (**Not ready for this game**):

- with **System**: the phone's own Mali driver has no placed memory maps;
- with a PanVK build that did not load: the phone's own Mali driver ran instead;
- with a PanVK build that loaded but lacks them: pick another PanVK build.

Its button **Start anyway (black screen)** starts the game anyway.

After you install a PanVK build, open Settings › Help › **Readiness check**. The line **GPU and driver** must end in
"custom driver" and the driver's name. If it ends in "the system's driver", the build did not load on this device.

Mali devices are not among the devices the app is tested on, so a report helps: the Readiness check's **Copy report**
and the game's log.

## Picking and removing

### How do I pick a driver for all games, or for one game?

For all games:

1. Open Settings › Graphics › **GPU driver**.
2. Under **On this phone**, tap **System** or an installed driver, then go back.

The **GPU driver** row in Settings shows **System**, or the driver's name and version.

For one game:

1. Hold the game's cover to open its page, then open **Graphics** › **GPU driver**. The page's title has the game's
   name under it.
2. Tap a driver. The first row follows the app: **Default** with the driver it follows in brackets, or **Recommended**
   with a driver in brackets when the game recommends one for this device and you have it. Then **System** and each
   installed driver.

A game's own choice wins over Settings. The change applies the next time the game starts, not to a game that runs. The
**GPU driver** row on the game's page shows the driver the game starts with.

A driver installed from a game's page is picked for that game only. **Choose driver** and **Change driver**, in the
questions before a start, open this page for the game too.

### How do I go back to the system driver, or remove a driver?

Go back: Settings › Graphics › **GPU driver** › **System**. For one game, set its own **GPU driver** page to the first
row (**Default** or **Recommended**) to follow the app again, or to **System**.

Remove:

1. On either GPU driver page, tap **Remove** beside the driver.
2. Read what goes and what stays: the app's copy of the driver is deleted; the zip you installed it from, your games,
   packs and saves are kept.
3. Confirm with **Remove driver**.

This removes the driver from the whole app, also when you do it on a game's page. Games that used it start on
**System**.

## Checking a driver

### How do I check which driver a game really used?

- The game's page: its **GPU driver** row (in **Graphics**) shows the driver the game starts with.
- While it plays: the overlay's **GPU driver** item, and on a second screen the stats page, show the driver's name.
  Both show the driver that was picked.
- The Readiness check: Settings › Help › **Readiness check**, section **GPU**. The line **GPU and driver** names the
  GPU, its Vulkan version and the driver that loaded, and ends in "the system's driver" or "custom driver" and its
  name. **GPU driver picked** shows the driver picked in Settings. This screen checks that driver only: a game with a
  driver of its own has a line **Its own GPU driver**, which says when the game's driver is not the one checked.
- The game's log, from **Share log** ([what the log is](../troubleshooting/README.md)): near its start, a line
  `GPU driver: system`, or `GPU driver:` with the driver's name and version, followed by `(picked in the launcher; …)`.
  The line that starts with `[vk] driver:` names the driver that really ran. A line that starts with `[RED] vk:` and ends
  in `the system driver is used` means the custom driver could not be loaded, and the system driver ran instead.

### Why does the phone's own driver run when a custom driver is picked?

A custom driver is picked, yet the game says **Not ready for this game**, or it starts and looks as it does on
**System**, while the overlay and the **GPU driver** rows still name the picked driver. The driver that really
answered shows in two places ([where they are](#how-do-i-check-which-driver-a-game-really-used)):

- The line **GPU and driver** in Settings › Help › **Readiness check**, and the GPU line in the **Details** of **Not
  ready for this game**: they still end in "custom driver" and the picked driver's name, but the Vulkan version and
  the driver before that are the phone's own. In the two reports below they read "Vulkan 1.1.128; driver ?" and
  "Vulkan 1.3.128; driver Qualcomm Technologies Inc. Adreno Vulkan Driver". When T30 or T31 loaded, they named PurpleVK.
- When the game runs, the log's line that starts with `[vk] driver:` names Qualcomm's driver, though it ends in
  `custom (DM_VK_DRIVER)`.

The cause found so far: a driver package that needs a newer Android than the phone runs. Android cannot load it, and
the part of the app that loads custom drivers then opens the phone's own driver instead without telling the app. So
no message shows, and the log has no line that ends in `the system driver is used`.

Known so far: T29 and T31v1 from **Mr. Purple Turnip**, which need Android 16. On Android 15 and older, pick T31
instead of T31v1, and T30 instead of T29, then check the line again.

Found from the packages' files and two reports (2026-12-11), not run on a device. The driver libraries in T29 and
T31v1 use three system functions that came with Android 16; those in T30 and T31 use none newer than Android 11. Both
phones run Android 13: on a realme RMX3708, T29 and T31v1 gave the phone's own driver and T30 loaded; on an AYN Thor,
T31v1 gave it and T31 loaded.

### What do the Readiness check and the Graphics self-test tell me?

Settings › Help › **Readiness check** ("Can this phone run your games?") checks the device (Android, memory, file
access, free storage, battery restrictions, how the last game ended), the GPU with the driver picked in Settings, and
each game's needs on that driver. Its verdict is **Ready**, **Ready, with limits** or **Not ready**.

- Tap a line to open it. Failures and warnings are open from the start, and some have a button for the fix: **Pick a
  GPU driver** opens the GPU driver page, **Allow file access** and **Open the app's settings** open Android's settings.
- **Run again** checks again. **Share** and **Copy report** give the whole report, for a bug report.
- If you change the driver while the screen is open, it says "The GPU driver was changed while this screen was open:
  leave it and open it again to check the new one."

Before each game starts, the app runs the same check for that game on the game's own driver. If something required is
missing you see **Not ready for this game** with what is missing, and **Try anyway** (or **Start anyway (black
screen)** when placed memory maps are missing), **Back** and **Details**. **Details** has each item, the GPU and
driver, and **Copy report**. Items that only limit the game do not stop the start: the game's log notes them.

Settings › Help › **Graphics self-test** ("Needs no game") draws a test picture for about 10 seconds, a square on a
colour that changes, on the driver picked in Settings. It ends in **PASS** or **FAIL** with a return code. Back
returns, and **Share log** then sends the log of that run. The on-screen controls are drawn over the test picture, so
you can try their layout there too. A FAIL on **System** with a PASS on a custom driver means: use the custom one.

### A driver made things worse. What can I try?

1. Pick **System** for that game and start it again, to see whether the driver is the cause.
2. Open the driver's source under **Add a driver** and try another release.
3. Try a driver from another source.
4. If only one game is affected, give that game a driver of its own (hold its cover › **Graphics** › **GPU driver**)
   and leave the others as they are.
5. Run Settings › Help › **Readiness check** and **Graphics self-test** on the new driver.

Each custom driver keeps a pipeline cache of its own, so the first start on a new driver builds it again and can
stutter or show objects late. Judge a driver on its second start.

If the game closes with "The GPU driver stopped responding, so the game had to close.", that driver does not work for
this game: pick another ([a game that stops](../troubleshooting/start-and-crashes.md)). For a wrong picture, black or
missing objects and "% of draws skipped", see [Graphics problems](../troubleshooting/graphics.md).
