# Playing

Starting and stopping a game, Home and a game's page, the controls, the speed and picture settings, and how the app itself feels. The two menus
over a running game have a page of their own: [The in-game menus](../Side-Panel-In-Game.md).

## Home and the game page

### How do I start a game?

Tap its cover on Home. A cover with the green check mark is ready and starts at once. The game you played last also has **Continue** at the top
of Home (a pill at the end of the tabs on a wide screen, a card over the games on a phone held upright), which starts it the same way.

- On a controller, move to the cover and press A.
- In the **Row** and **Carousel** views, the first tap chooses a cover and a tap on the chosen one starts it.
- On a tablet or an unfolded phone, Home can show the covers at the left and the chosen game at the right: the first tap chooses the game, the
  next one starts it.
- On a device with a second screen, that screen shows the game you are on with **Play** and its page (Settings › Screens › **Bottom screen**).

The game plays as the user playing now (see [Saves and users](saves-and-users.md)). A cover that is not ready opens its build instead, and a
ready game for which an update or a fix was found asks first. Building is on [Building games](building.md).

### Can I change how Home shows my games?

Yes. Press **View** at the top of Home (in the bar at the bottom on a phone held upright) for the next view, or hold it to choose one; Settings ›
App › **Home view** does the same. The views are **Grid** (covers with their names), **Row** (one row, the chosen cover large), **Compact** (a
list with each game's state and play time), **Carousel** (the chosen cover large in the middle) and **Covers** (many small covers without names).
On **Grid** and **Covers**, two fingers change how many covers fit in a row. **Find** and **Sort** are beside **View**.

### Where are a game's own settings, such as its language?

On the game's page: hold its cover (a long press, or Y on a controller). A setting on the game's page is for that game only and comes before the
same setting in Settings; one you have not changed follows Settings.

The page shows the game (its cover, version, play time and **Play**) and its areas as tiles that say what is set: **Graphics**, **Mods &
Cheats**, **Saves**, **Game options**, **Controls**, **amiibo** (for a game that uses amiibo), **Companion**, **Build**, **Files**, **Help** and
**Advanced**. A game that has no build yet has only **Build**, **Files** and **Help**. Tap a tile to open the area.

- On a wide screen (the AYN Thor's top screen, a tablet, a phone on its side) the game stays at the left and the open area is at the right.
- On a phone held upright the game is at the top of the tiles and each area is a page of its own; Back returns to the tiles.
- With a controller: A opens an area, L1 and R1 step to the area before or after it, B goes back to the tiles and from there to Home, and Y
  plays (except in **Mods & Cheats**).
- On a device with a second screen, that screen explains the row you are on: what it does, its value now, and for a switch **Off** and **On** to
  flip it by touch.

The game's language is **Game options** › **Game language** (see [Settings: Game](../Settings-Game.md#game-language)).

To put a game's settings back: when the game has settings recommended for your device, the **Graphics** area starts with **Recommended for this
phone**; choose **Recommended** there, then **Use recommended**. A changed row says **Changed** and what is recommended. A game without a
recommendation has **Reset to defaults** at the bottom of its **Advanced** area: the game then follows Settings again, and its **Extra
environment** lines are kept.

## Starting and stopping

### How do I start and stop a game, and which controls work?

Start it from Home (above). To stop it, open the game menu and choose **Stop the game**, then **Stop**: unsaved progress is lost, so save in
the game first. **Keep playing** goes back to the game.

The game menu opens with the phone's Back or a swipe in from the left edge, or on a controller with Home or by holding − and + for half a
second. On the AYN Thor, Android has the controller's Home: its Back opens the game menu instead. Held, Home (on
the Thor: Back) opens the quick menu with the settings that change while you play; a swipe in from the right edge opens it too. Every way to
open and close both menus, and what is in them, is on [The in-game menus](../Side-Panel-In-Game.md).

Games take the device's own buttons and sticks, a connected controller, and the on-screen touch controls. The [Controls](#controls) questions
below say how to set them up.

### What happens when I leave a game without stopping it?

It stays in memory, suspended, while you use another app. Opening Peanuts Native from its icon goes back to the game, not to Home. The game
then shows **Paused** until you tap the screen (or press A or Start on a controller); turn off **Pause on return** in the game's **Advanced**
area to have it run at once. A game that has not saved keeps its progress only in memory, so if Android closes it in the background, that
progress is lost.

The game menu's **Pause the game** pauses it the same way without leaving.

### Can a game start without the log lines and notices?

Yes, that is how a game starts by default: Settings › App › **Smooth Experience** is on. Three switches show under it, all on:

- **Start screen**: the game's cover and a peanut instead of the log lines, until the game shows.
- **Preparing graphics notice**: no notice while the game makes graphics in the background. On a first run, parts of the picture may be missing
  for a moment.
- **Graphics driver notice**: no notice when the graphics driver left out parts of the picture.

Turn off one of them, or Smooth Experience itself, to see that part's log lines or notice again. Errors still show: a start that fails stops the peanut and shows a card with **Share log**
and **Close**, and messages about your save show too. A hidden notice still goes into the log, so a bug report has it. The overlay has its own
switches ([below](#can-i-change-how-the-overlay-looks)), and the messages for testers are [Developer view](#what-is-developer-view)'s.

## Controls

### Which controls can I set?

The defaults for every game are in Settings › Controls:

- **Button mapping**: which button does what. **Reset to default** in it goes back to the app's mapping.
- **On-screen controller**: a page of its own for the touch controls over the game: the layout and its editor, **Show** (**Auto**,
  the default, hides them once you use a controller; **On** or **Off**), the **Show / hide button** at the top centre of the game,
  and their size, opacity and vibration. More in [Settings: Controls](../Settings-Controls.md).
- **Controller: in-game panel**: what opens the game menu on a controller: **Home, or hold − and + (half a second)**, **Home button only**,
  **Hold − and + only (half a second)** or **Off**.
- **Quick menu button**: a button of your own for the quick menu (next question).
- **Rumble**: the game's vibration, on the controller or, without one, on the phone.

A game's page has its own **Controls** area with **Rumble**, **Button mapping**, **Motion sensitivity** (how far the phone's gyro turns the
aim, from the next start) and **On-screen controller** (the same page, for that game only). The quick menu's **Controls** tab changes the on-screen controls, rumble and motion sensitivity while you play, and
says which controller is player 1. More on each row: [Settings: Controls](../Settings-Controls.md).

### Can I open the quick menu with one button?

Yes. Settings › Controls › **Quick menu button**, then press the button you want. Until you set one, the row says to hold Home (on the AYN
Thor: Back) for the quick menu. If you pick a button games use (A, a shoulder button, a stick press, the D-pad, + or −), the app warns you first:
while it opens the quick menu, games no longer get it. Once set, the game menu's **Quick menu** row names it.

## Speed

### What frame rate do games run at?

At the rate the game's **Frame rate cap** allows, as far as the game can hold it. Some games lower their own rate in heavy scenes. A few games
that run at 30 fps on the Switch run at 60 here because the app changes the game's frame step, for example OCTOPATH TRAVELER 0 and Pokémon
Sword.

You set the cap in three places: Settings › Graphics › **Frame rate cap** for every game, the game's page › **Graphics** › **Frame rate cap** for
one game, and the quick menu's **Performance** tab while the game runs, where it changes at once.

A game's list starts with its default (**Default (…)**, or **Recommended (…)** when a value is recommended for your device), then **Game
owned** (the game's own rate) and the rates in fps. A rate the game cannot run at is greyed and says "unavailable for this game"; before the
game's first run, a rate the app cannot confirm yet is greyed and says "unknown until the first run", and opens up once the game has run; a
rate above your screen's highest refresh rate is greyed and says "this screen shows up to" that rate. Rates above 60 say "(experimental)". A rate you saved
before stays saved and runs at the screen's highest rate. For some games the row is marked **Experimental**, because changing the frame rate can
change the game's speed or cause bugs.

Some games have two more rows in the same place:

- **Hold 60 fps**: on, the game never drops to 30, and runs less evenly when it cannot hold 60; off, it drops to 30 when 60 does not hold.
- **Full game speed**: on, the game keeps its normal speed when the frame rate drops; off, it slows down with the frame rate, as on the Switch.

Both change while you play in the quick menu too. More on each: [Settings: Performance](../Settings-Performance.md#frame-rate-cap).

Animal Crossing: New Horizons runs at 30 fps on the Switch. With update 3.0.3 it starts at **60 fps**: the game then runs with a 60 fps speed
fix built in, which keeps its normal speed. Nothing to install. Pick **Game owned** for the game's own 30. A change between the two applies at
the game's next start. If the game's build does not have the 60 fps part yet, the game starts at its own rate and says to build it again.

### Is there frame generation or upscaling?

Yes, both.

**Frame generation** (Settings › Graphics) adds frames between the game's own. It needs your own `Lossless.dll` from Lossless Scaling, which is
never part of the app. The app looks for it in `Documents/Emulation/bios`, `Switch2`, `Download` and its own files; **Pick Lossless.dll**
chooses it by hand. In the same sheet: **Frame generation (LSFG)** turns it on, **Target frame rate** is **Fixed**, **60**, **90** or **120**,
**Frames per game frame** (with **Fixed**) is **2x**, **3x** or **4x**, and **Motion estimation resolution (lower is faster)** goes from 25%
to 100%. The quick menu's **Performance** tab has the same rows while you play.

**Upscaler** (Settings › Graphics, and the game's **Graphics** area) is how the game's picture is scaled up to the screen: **Nearest neighbor**,
**Bilinear**, **FSR 1**, **Native** or **SGSR 1** (the default). FSR and SGSR also sharpen it; with **FSR 1**, **FSR sharpness** sets how much.
It changes at once in a running game. A game whose own upscaler the app replaces offers that game's choices instead (**GSR 2**, **FSR 1**,
**Bilinear**, **FSR 3.1**, with their own sharpness rows).

**Dynamic resolution** lets a game draw smaller while a scene is heavy, so its frame rate holds; its value is the smallest size it may go down
to, **Off** to **30%**. It shows for the games that support it.

A game with **Resolution** choices of its own sets its upscaler with them: its **Upscaler** and **Dynamic resolution** rows show only with
[Tester settings](#what-is-tester-settings) on. More on each row:
[Settings: Performance](../Settings-Performance.md#upscaler).

## Picture

### Can I choose docked or handheld mode?

Yes. **Console mode** is in Settings › Graphics and in the game's **Graphics** area. **Docked: the TV picture, up to 1080p** makes the game draw
as it does on a TV. **Handheld: up to 720p, lighter on the GPU** makes it draw as on the Switch's own screen, and the app's upscaler fills
your screen. Handheld also turns on the game's touch screen. With nothing chosen (**Each game's own** in Settings), each game uses its own mode,
which is Docked for most; a few games start in Handheld, some of them only on a phone with 12 GB of memory or less.

The row applies from the next start. To change it while you play, open the quick menu: **Console mode** is at the top of its **Performance**
tab. It changes at once, as when a Switch leaves its dock, and is kept for that game. Some games take the new picture size only at their next
scene or their next start.

A few games are fixed to Handheld because they need the touch screen or the pointer: their row says **Handheld: this game needs it (touch or
pointer)**. Games whose own **Resolution** sets the mode have no Console mode row.

### Can I make a game sharper, or lighter, than its own resolution?

Yes. **Resolution scale** is in Settings › Graphics and in the game's **Graphics** area. It draws the game's picture at a multiple of the size
the game asks for: **1.25x**, **1.5x** or **2x** is sharper and asks more of the GPU, **0.75x** or **0.5x** is lighter and the app's upscaler
fills the screen. **1x (the game's own)** is the game's own size. A game in Handheld mode draws at 720p, so 1.5x gives it a 1080p picture. The
choice applies from the next start.

It works on the app's side, so every game has it, but not every part of a picture follows it: shadow maps and similar textures stay at their
size, and an image the scale cannot handle is drawn at 1x. Some effects (a blur, an outline, anti-aliasing) are made for the game's own size and
can look a little different. If a game looks wrong with it, set it back to 1x for that game and tell us which game and which scale. Games with
their own **Resolution** and **Upscaling quality** rows do not show this one.

### What do Fit, Stretch and Fill the screen do?

They are the game's page › **Graphics** › **Display**:

- **Fit (keep aspect)**, the default, keeps the game's 16:9 picture with bars on a screen of another shape.
- **Stretch to screen** fills the screen by stretching the picture.
- **Fill the screen**, offered by some games: the game draws for your screen's shape, with nothing stretched and no bars, from its next start.
  Where nobody has tried a game that way on a device yet, the choice says it is untested and may look wrong or not start: pick **Fit** to go back.

A game without Fill says so in the same list: **Fill: not available for this game yet**, or **Fill: not available for this version of the game
yet** when only another version of the game has it. While you play, the quick menu's **Display** tab sets **Fit** or **Stretch**, the
picture's size and its position (see [The in-game menus](../Side-Panel-In-Game.md)).

### Is there a CRT look?

Yes. Settings › Graphics › **CRT filter** is **Off**, **Scanlines**, **CRT** (scanlines, a mask and a vignette), **Curved CRT**, **Dot matrix**
(a handheld LCD's dots) or **LCD3x** (an LCD's red, green and blue subpixels), for every game; each game can have its own in its **Graphics**
area. On a device with two screens, **CRT filter on the bottom screen** draws the same look on the game's companion screen too (Android 13 and
later; not on a companion beside the game). The quick menu's **Display** tab changes it while you play.

### Can I change how the overlay looks?

Yes. The switch on Settings › Graphics › **Overlay** turns it on; tap the row for its settings:

- **Style**: **Table** (the default), **Pill** or **Classic**. The table is a column of rows: the frame rate, a graph of the newest frames,
  then the phone (temperature, power, battery, memory) and the GPU driver. The pill is one line: the frame rate and the temperature, with
  more beside them in the fuller presets.
- **Preset**: **Minimal**, **Normal**, **Full** or **Custom**. With **Custom**, tap **Items** to pick each one.
- **Position**: **Top** or **Bottom**, and **Left**, **Centre** or **Right**.
- **Size**: a slider from 75% to 200%.
- **With bottom stats**: **Hide** (the default) hides the overlay while the second screen shows the game's stats; **Show** keeps both.

The quick menu's **Display** tab has the same rows while you play. More: [Settings: Performance](../Settings-Performance.md#overlay).

### Can I play on a TV or monitor?

Yes. By default Android decides what a connected TV or monitor shows, as for any other app, and Peanuts Native never puts its own pages there:
a TV is never taken for the second screen. Tap Settings › Screens › **TV and monitors** so it says **Play on the TV**: a game then starts full
screen on the TV or monitor. The screen the game left goes black while it plays there, and a companion stays on the device. Tap the row again to
follow the system.

To keep the game on the device and show its companion on the TV instead, use Settings › Screens › **Companion on a TV** (see
[Companions](companions.md)).

## Settings

### How do I find a setting?

Settings (the gear at the top of Home) has ten sections: **Library**, **Console**, **Graphics**, **Controls**, **Screens**, **Users**,
**App**, **Help**, **Developer** and **About**. On a wide screen such as the AYN Thor's they are listed on the left. On a tablet they are tiles
across the screen. On a phone held upright, Settings opens on cards of them that say what each is set to now: how many games there are, the
graphics driver and frame rate cap, the theme, whether the keys and the firmware are in, and who plays, with **About** at the top and
**Developer** at the end. Tap one, and Back returns to the tiles or the cards, then to Home.

**Search settings** at the top finds a row in any section by its name, a word of what it does, or its value, and the matching switches of
**Advanced**. Tap a result to go to it.

### What is Tester settings?

A switch in Settings › Developer, off by default. It matters only for a game that has **Resolution** choices of its own. Off, such a game shows
just those choices. On, it also shows the rows made for testing: the advanced resolution rows (the window and the 3D scene apart), **Upscaler**
and **Dynamic resolution**. What is stored keeps applying either way. Leave it off unless you are trying things out or were asked to change one
of those rows.

### What is Developer view?

A switch in Settings › Developer. On, you also see the messages only testers need, such as an environment line that was not taken, a switch
nothing reads or a command from adb that was ignored, and the in-game menus use their technical words. Off, those messages go to the log only
and the in-game menus say the same in plain words. Messages a player needs (about cheats, the frame rate cap you picked, fonts, the shader
library) show either way. On a new install it starts off; an app updated from a version without this switch starts with it on.

### Can I turn off the vibration and the animations in the app?

Yes. Settings › App has a row for each, and a tap switches it:

- **Haptics**: **System** follows Android's touch feedback setting; **Off** turns the app's own haptics off.
- **Motion**: **System** follows Android's animation setting; **Reduced** keeps only fades and progress.
- **Sounds**: off by default; on, soft sounds for each step, choice and **Play**, here and in the in-game menus. They stay silent while
  Android's touch sounds are off or the phone is on silent.

The game's own vibration is **Rumble** ([Controls](#which-controls-can-i-set)).

### What is Peanuts cracked?

The count on Settings › **About**. It grows as you use the app:

- 25 for building a version of a game you had not built before, and 1 for every 1,000 shaders that build prepared. Building the same version
  again (**Import again**, **Rebuild**) adds nothing.
- 5 for every hour you play.
- 10 for a game's first start, 5 for your first own Mii.
- 1 for each peanut you tap on the app's drifting background, with the **Classic** theme.

On a device with two screens, the second screen shows the count and the next milestone while About is open.
