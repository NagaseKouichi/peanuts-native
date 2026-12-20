# Settings: Controls

How you play: the on-screen controls, a controller, rumble, button mapping and motion aim. Global defaults are on **Settings > Controls**; per-game values are on the game page's **Game** tab (Controls section) or in the quick menu's **Controls** tab ([The in-game menus](Side-Panel-In-Game.md)). <!-- PEANUTS: in-game menus -->

<!-- TODO screenshot: Settings page, Controls card (On-screen controller, Rumble, Button mapping) -->

## On-screen controller

**Settings > Controls > On-screen controller** is a page of its own for the touch controls over the game. Everything on it is for all games (the line under its title says so) and is kept at once.

**A game's own settings.** A game's page, **Game > Controls > On-screen controller**, opens the same page for that game only; the line under its title names the game. What you set there is kept for that game: **Show**, **Hide after no touch**, the **Show / hide button**, **Size**, **Opacity**, **Fit to screen**, **Vibrate on press**, **Touch beside the buttons**, **Left stick**, **Right stick**, **Swipe sensitivity** and **Skin**. Anything you leave alone follows the settings for all games, also when they change later. A stick's mode set there also overrides the stick's mode in the game's layout. **Edit layout** and the preview edit the game's own layout, with **Try** as on the page for all games. **Use the settings for all games** at the bottom removes what was set for the game; its own layout stays. Spacing and offset, the colours, the grid and **Share** are for all games and are not on the game's page. In a game, the quick menu's **On-screen controls** rows (Auto / On / Off, opacity and size) are that game's own too.

- **Preview** at the top: the layout a game gets on this screen, in landscape. Tap it to open the layout editor full screen over a dark grid (as **Edit layout** does). There **Try** (the first button along the top) lets you press the controls: each one lights up under your finger and a stick's knob follows it. Tap **Try** again to move them.
- **Layout**
  - **Edit layout**: opens the layout editor without a game, full screen over a dark sample picture (below). The layout is for all games. A game's own layout is edited on its game page or in the game.
  - **Games with their own layout**: how many games have a layout of their own, or **None**. A tap lists them by name. Pick one to reset it (asks first): that game uses the layout for all games again.
  - **Buttons shown**: how many controls show, for example **15 of 17**. A tap lists every control with a switch, and **Show all**. Home and Capture are off; turn them on here or in the editor's **Buttons**. **Show all** leaves Home and Capture as they are.
  - **Snap to grid** (a switch): in the layout editor, a dragged control lands on the grid. Default on. The editor's **Grid** button is the same switch.
  - **Grid size**: 8, 12, 16, 24 or 32 dp, default 16 dp.
  - **Editor background**: what the layout editor and the preview show where the game's picture goes: **The last game played** (default; a game's page shows that game), **A picture of your own** (pick one, for example a screenshot), or **None** (dark). A game's last picture is kept on your phone when you leave the game, so you place the controls over what you play.
- **Share** (below)
  - **Export layout**: saves everything of the on-screen controller as one `.pnc` file: the layout for all games and each game's own, the colours and your saved colour designs, the picture's place on each screen, the settings (the **Editor background** with your own picture when you picked one) and the skins in use.
  - **Import layout**: reads a `.pnc` file, an ARMSX2 touch profile or skin, a RetroArch overlay (`.cfg`) or a skin (`.zip`).
- **Show**
  - **Show**: **Auto** (default) hides the controls when you use a controller (its first button press, or a stick pushed past half) and brings them back when it disconnects, or at once when you touch the game screen: that touch already counts, so a finger landing on A presses A. The controller's next press hides them again (a handheld's own controller, such as the AYN Thor's, counts as a controller). A controller that is only connected does not hide them. **On** shows them with a controller too, **Off** never shows them.
  - **Hide after no touch**: **Off** (default), **5 s**, **10 s** or **30 s**. In Auto and On the controls hide when nothing touched the screen for that long, never while a finger is down. Tap the screen to bring them back: that tap only brings them back and does nothing in the game.
  - **Show / hide button** (a switch): the small button at the top centre that hides the on-screen controls. Default on. A long press on it opens the quick menu.
- **Look**
  - **Size**: 60 to 150 %, default 100 %.
  - **Opacity**: 10 to 100 %, default 70 %. An opacity you set before stays. It makes the buttons see-through; their labels and arrows stay clear down to 40 %.
  - **Fit to screen** (a switch): shrinks the controls on a short screen. Default on.
  - **Colors**: the colours of the controls, for every game (below).
  - **Skin**: pictures that restyle the controls, for all games, or on a game's page for that game (below).
  - **Spacing and offset**: for **Landscape** and **Portrait** apart. **Spacing across** moves the left and right halves apart (or closer), **Spacing up and down** the top and bottom halves, **Offset across** and **Offset up and down** move every control. Each is -20 to 20 % of the screen, default 0. A control never leaves the screen.
- **Feel**
  - **Vibrate on press** (a switch): a short tick on each press. Default on.
  - **Touch beside the buttons** (a switch): a touch on the picture that is on no control goes to the game's touch screen, as on the Switch. Default on. Off: such a touch does nothing while the controls show, so a thumb that misses a button cannot tap the game.
  - **Left stick** and **Right stick**: **Fixed** (default) tilts the stick from its drawn centre. **Floating** puts the stick where your thumb lands near it (within 2.5 times its radius of where it is drawn; a touch on a button or the D-pad stays that button), and it goes back home when you let go. **Hidden** draws the stick only under your thumb: a thumb anywhere on its half of the screen moves it from where it lands (buttons, the D-pad and L3 / R3 still work and show). **Swipe** (the right stick only) turns the camera as you swipe its half of the screen: the stick follows how far your thumb moves, not where it is, and goes back to the centre when your thumb rests. In Floating, Hidden and Swipe, a thumb that lands off the buttons and the D-pad (on a stick too) becomes the stick once it moves; a quick tap, lifted before it moves, still goes to the game's touchscreen where it landed. A drag or a hold that starts there is the stick's, so in Hidden and Swipe a game's touchscreen drags are lost on that half while the controls show; the show / hide button gives them back. In a portrait window (**Screen rotation**: Automatic) the controls sit under the picture, and a touch on the picture stays the game's unless you moved a stick onto it in the layout editor. These rows set the layout for all games; a game with its own layout keeps its own, which its editor changes (the stick's **Mode**).
  - **Swipe sensitivity**: 25 to 300 %, default 100 %. How far a swipe in Swipe mode turns the stick: at 100 % a thumb that moves one stick width in about a fifth of a second tilts it fully.
- **When to change:** Show Off if the controls get in the way and you play with a controller.

In a game, the quick menu (Controls tab) keeps **Show** (Auto, On, Off), **Opacity**, **Size**, **Edit layout** and **Show the log over the game**. The picture's **Position (this screen)** (Top, Centre, Bottom) is in its Picture rows. <!-- PEANUTS: in-game menus -->

### The layout editor

**Edit layout** opens it, in a game from the quick menu, or without a game from the page above. Every button, stick and the D-pad is placed on its own:

- Drag a control to move it. Put a second finger down to resize it.
- Tap a control for its bar: **Size** (0.5× to 4.0×), for a button **Presses** (one or more Switch buttons it presses at once, for example A and B; its label then says "A+B"), for a stick its **Mode** (a tap gives the next: Fixed, Floating, Hidden, Swipe for the right stick), for the D-pad **Round** or **Cross** (a tap gives the other: a disc, or a "+" of four arms that takes less room; it presses the same), **Look** (its own **Opacity**, 10 to 100 %, and its own **Color**, over the opacity and colours of the others, so a button can blend into a game's picture; **As the others** takes them back), **Hide**, **Reset** (its default place and size), **Cancel** (puts back what you changed in the bar) and **OK**.
- The control you hold or tapped has a yellow ring. The dashed circle around it is the area a touch reaches it in.
- A yellow line under the buttons along the top says which layout a change goes to: **Editing the layout for all games**, or **Editing this game's own layout**.
- Along the top: in a game **This game** / **All games** (below), **Undo**, **Grid** (a dragged control snaps to the grid of **Grid size**), **Buttons** (a switch for each control, and **Show all**), **Colors** (a preset or one of your designs, used at once for all games), **Top**, **Centre** and **Bottom** for the picture, **Reset** (asks first: every control back to its default) and **Done**. Back is the same as **Done**.
- Each change is kept at once. The layout is kept per screen shape, so a foldable keeps one layout per screen, and landscape and portrait have their own. Without a game the editor takes the shape a game's window gets (landscape on a phone).
- Spacing and offset still apply while you edit, so you see the controls where you play with them.

**Home, Capture and buttons of your own.** **Home** opens the game menu, as a controller's Home does. **Capture** saves a picture of the game (the picture only, without the controls) to **Pictures/Peanuts** on your phone and says **Picture saved**. Both are off by default; turn them on in **Buttons**. The editor's **Buttons** also has **Add a button**: pick what it presses (one or more buttons, the D-pad's directions too) and it appears in the middle of the screen, ready to move. A button of your own has **Remove** in its bar instead of **Hide**. A screen takes at most 24 buttons, sticks and D-pads.

**A layout for each game.** In a game the editor starts on **This game**: what you change is kept for that game only. Its first change on a screen starts from the layout for all games there, and the layout for all games stays as it was. A tap on **This game** or **All games** opens **Layout to edit**: **For all games** (the layout every game without its own uses), or one of the game's own layouts by name. A game can have several, for example **Racing** and **Menus**: pick one and the game uses it and the editor edits it. **Save as…** keeps the game's layout under a new name and goes on with that one; **Remove** takes the one in use away and uses the next (the only one stays). Export and Import carry every one of them. A screen the game has no layout of its own for uses the layout for all games. In a game, **Reset** asks which: **This game** (this screen goes back to the layout for all games) or **All games** (the layout for all games goes back to the default on this screen, and the picture to its default place; games with their own layout keep it). The picture's place is the same for every game.

### Colors

The controls are flat and bold: dark buttons with a soft shadow that lifts them off a bright picture, large bold labels, and a pressed button turns white and sinks a little. The D-pad's pressed direction gets a white dot (a cross D-pad's arm turns white), and a stick's knob turns white while you hold it. **Settings > Controls > On-screen controller > Colors** sets their colours for all games, with a preview at the top:

- **Presets**: **Default** (the dark look), **Light** (light buttons, dark labels), **App theme** (the colour of your Peanuts theme), **Red and blue** (the left side blue, the right side red) and **Four colors** (A red, B yellow, X blue, Y green, the rest dark).
- **Your designs**: **Save these colors** keeps the colours in use under a name. Tap a design to use or delete it.
- **Custom design**: **Base color** for every control, then each control its own colour or **Use base color**. Pick from the swatches or write a colour as `#RRGGBB`. Changing a colour here starts from the colours in use.

A label is white, or dark on a light colour such as yellow, so it stays readable. In a game the editor's **Colors** button picks a preset or one of your designs.

### Share

**Share** on the On-screen controller page (for all games) has **Export layout** and **Import layout**.

**Export layout** saves everything of the on-screen controller as one `.pnc` file (Peanuts Native controller): the layout for all games with its colours, each game's own layout, your saved colour designs, the picture's place on each screen (**Top**, **Centre**, **Bottom** or where you dragged it), the settings of this page for all games and each game's own, and the skins in use, pictures included. Export always writes this format. A `.pnc` from Peanuts Native 0.2.0, which holds the layout for all games with its colours, size and opacity, is still read.

**Import layout** reads the file, checks it and its skins, and asks before anything changes. You can pick several files at once, for example a profile and its skin. What the file has that Peanuts Native has no place for is named in the question, never dropped without a word. A file that cannot be used, comes from a newer version or has a wrong value changes nothing, and the message says what was wrong.

- **A `.pnc` file** replaces the layout for all games, the colours and the settings. Each game in the file gets its own layout and settings from it; other games keep theirs. Its picture places are used on the screens it has them for. Its colour designs are added to yours; one with the same name as yours replaces it, and the question names it. Its skins are kept on this device; a skin with the same name is replaced, and the question says so.
- **A touch profile or skin from another app** becomes the layout for all games on this screen (its portrait layout the portrait screen's), and its skin is kept on this device and used for all games. Its buttons go to the Switch button in the same place. Buttons the Switch does not have, and a game's own layouts kept for that app's games, are left out, and the question lists them. A profile and its skin can come as two files picked together or in one `.zip`.
- **A RetroArch overlay** (a `.cfg` file with normalized positions) becomes the layout for all games on this screen. RetroArch's buttons go to the Switch button in the same place: a, b, x and y as they are, L2 and R2 to ZL and ZR, Start to plus, Select to minus, the directions to the D-pad, the analog sticks to the sticks, the menu button to Home and the screenshot button to Capture. A button that presses several at once becomes an added button. Hotkeys and other buttons the Switch does not have are left out.
- **A skin** (`.zip`) is kept on this device and used for all games, as **Import a skin** does.

A converted layout keeps only the Peanuts format: controls the file does not have are hidden, and the colours, other screens and games with their own layout stay.

**From another device, or a newer Peanuts Native.** A layout made on a screen of another shape, a phone's on the AYN Thor for example, is used on yours when the shapes are close: the same orientation and a similar width to height. Each control keeps its place relative to the screen. A screen you placed yourself always keeps your own. A file from a newer Peanuts Native loads too: what this version does not use is kept, never used, and goes out again with **Export layout**, so nothing is lost when the file goes back to the newer version. The question says so.

### Skins

A skin restyles the on-screen controls with pictures. Only the look changes: where each control is, its size and what it presses stay as the layout says. **Look > Skin** opens the Skins page, for all games, or on a game's page for that game, where **As for all games** goes back to the skin for all games. A preview at the top shows the skin in use.

- **Default** draws the controls without a skin. Each installed skin shows its preview, its name, its author, how many pictures it has and its version. Tap one for **Use** or **Delete**. **Delete** asks first; where the skin was in use, the controls get the default look again, and a game gets the skin for all games.
- **Import a skin (.zip)** reads a skin from your device and uses it at once. If a skin with the same name is installed, it asks before it replaces it ("Replace Clean Frosted?"). Peanuts Native ships no skins and downloads none.
- In a game, a skin that cannot be read draws the controls without it.

**Making a skin.** A skin is a `.zip` with pictures (PNG, WebP or JPEG) and, if you like, a `skin.json`:

```json
{ "format": 1, "name": "Clean Frosted", "author": "you", "version": "1.1",
  "images": { "a": "cross.png", "stick_r_knob": "knob.png", "preview": "preview.png" } }
```

Every field is optional, and unknown fields are ignored. Without a name, the zip's file name is used. A picture that `images` does not list is found by its slot's name, for example `a.png`, so a zip of pictures named after their slots needs no `skin.json`. Folders in the zip are ignored.

| Slot | What it draws | Without it |
|---|---|---|
| `a`, `b`, `x`, `y`, `l`, `r`, `zl`, `zr`, `minus`, `plus`, `l3`, `r3`, `home`, `capture` | That control, its label included | `button` (`shoulder` for L, R, ZL and ZR) with the label drawn on it |
| `button`, `shoulder` | Every button or shoulder without a picture of its own, your own buttons included; the label is drawn on it | The default look |
| A slot with `_pressed`, for example `a_pressed` or `button_pressed` | That control while it is pressed | Its picture, a little smaller and brighter |
| `dpad`, then `dpad_up`, `dpad_right`, `dpad_down`, `dpad_left` | The D-pad, and over it the pressed direction's picture | The default D-pad; a dot on a pressed direction |
| `arrow_up`, `arrow_right`, `arrow_down`, `arrow_left` | A D-pad of four arrows, each in its arm, brighter while pressed (used when there is no `dpad`) | The default D-pad |
| `stick_base`, `stick_knob`, `stick_knob_pressed`, or for one stick `stick_l_base`, `stick_r_knob` and so on | A stick's ring and its knob | The default stick |
| `preview` | The skin's picture in the list | Its first picture |

A picture fills its control's square (a shoulder: 2 wide by 1.24 high) and keeps its proportions. **Opacity** applies to pictures too; **Colors** applies only to what is drawn without a picture. The limits: the zip at most 32 MB, at most 64 files, a picture at most 8 MB and 4096 x 4096 pixels (drawn at the size of its control). A file that breaks a limit, has no pictures for the controls, was made for a newer version (`format` above 1) or has a `skin.json` that names a file outside the skin changes nothing, and the message says why.

**What to expect after an update:** every player gets the new look. A screen where you moved the controls before keeps every control where it was, at the size it had. A screen where you never moved them gets the new default places: the left stick on the left with the D-pad below and inward, A B X Y on the right with the right stick below and inward, ZL, L and L3 up the left edge, ZR, R and R3 up the right edge, - and + in the bottom corners. Portrait has its own default under the picture.

### How a touch is read

- A button takes a touch on it and out to its edge; only the middle between two buttons that can be pressed together (A, B, X and Y, or neighbouring D-pad directions) reaches half a size beyond, so a touch just outside a lone button stays the game's. The D-pad and the sticks take a touch a little beyond theirs, as before.
- Once pressed, a control counts larger for that finger (a button 1.5 times, the D-pad 1.4 times), so a thumb that drifts does not let go.
- A finger slides from button to button and from the D-pad onto a button. The press moves over a little past the middle between them, and **Vibrate on press** ticks for the new button. A finger on a stick keeps the stick until it lifts.
- A touch between two buttons presses both, in the middle third of the way between them. Halfway between A and B presses A and B; a quarter of the way from A presses A alone. This works for the face buttons A, B, X and Y (and D-pad directions that sit side by side as buttons), not for shoulders, triggers, sticks' clicks or minus / plus.
- The D-pad presses a diagonal in the 40° around each diagonal and a single direction in the 50° around each straight one. The centre presses nothing.

## Screen rotation
- **What it does:** how the game screen turns. **Landscape** (default) keeps it horizontal and turns it over with the device, between both landscape sides. **Landscape (fixed)** and **Reverse landscape (fixed)** keep one landscape side each and never turn it over, for a controller with its cable or grip on one side. **Automatic** follows the device, portrait too, and Android's rotation lock decides.
- **What to expect:** which side is which depends on the device: if the game is upside down for your setup, pick the other fixed side. A foldable's inner screen and an external display keep their own orientation whatever the choice.

## Controller: in-game panel
- **What it does:** how a controller opens the in-game menus: **Home, or hold - and + (half a second)** (default), **Home button only**, **Hold - and + only (half a second)**, or **Off**. Home pressed (or - and + held) opens the game menu, Home held the quick menu ([The in-game menus](Side-Panel-In-Game.md)). On the AYN Thor, whose Home goes to Android, the controller's Back does the same. In the menus the D-pad or left stick moves the focus, A presses, B goes back.
- **What to expect:** while a menu is open no controller input reaches the game, and every button the game holds is released when it opens. <!-- PEANUTS: in-game menus -->

## Quick menu button
- **What it does:** a button of your own that opens the quick menu at once, and closes either menu. A button games use asks first, since the game no longer gets it.
- **Default:** not set. <!-- PEANUTS: in-game menus -->

## Players and controllers
Each connected gamepad is a player of its own. The quick menu's **Controllers > Player 1** (shown while a gamepad is connected) picks which one is player 1, or **Automatic**; the choice is kept for every game. <!-- PEANUTS: in-game menus -->

## Rumble
- **What it does:** the game's vibration, on the controller or on the phone when there is no controller. Per game; Settings has the default.
- **When to toggle:** off if it is too much or drains the battery faster for you (battery effect not measured yet).
- **What to expect:** in the quick menu it applies at once, including turning it on in a game that started with it off. <!-- PEANUTS: in-game menus -->
- **Default:** on.

## Button mapping
- **What it does:** one row per Switch button with the controller button that presses it. Tap a row, then press a button on the controller; it swaps with the one it replaces. **Save** stores it, **Reset to default** drops it. The on-screen controls are not changed.
- **When to toggle:** when your controller's layout differs from the game's expectation.
- **What to expect:** applies at the next start (the host reads it once). Settings has the default for every game; a game's own mapping wins.

<!-- PEANUTS: the Xbox button label swap section is gone, the setting was removed (owner 2026-11-26) -->

## Motion sensitivity
- **What it does:** how far the phone's gyro turns the aim. Steps: 10, 20, 30, 40, 50, 60, 75, 100, 125, 150 %. 100 % is the real turn, as on a console. From the next start in Game settings; the quick menu's slider applies at each step. <!-- PEANUTS: in-game menus -->
- **Default:** 50 %, because a held phone is heavier and less steady than a console.

## Sources

`MainActivity.java` (`buildSettings`), `GameSettings.java`, `TouchControls.java`, `StickFloat.java`, `TouchPage.java` and `TouchEditor.java` (the On-screen controller page and its editor), `dev/peanuts/touch/` (the layout, its defaults, the move-over, the editor and the page's settings), `PadPanel.java`, `PadMapUi.java`, `PadOrder.java`, `Prefs.java`, `android/README.md` (Controllers and players, In-game panel).
