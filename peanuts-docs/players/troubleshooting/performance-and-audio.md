# Slow, uneven, hot or crackling

Find what you see below, then try the steps in order, cheapest first. What each setting does is in [Settings: Performance](../Settings-Performance.md), and how to change them while you play is in [The in-game menus](../Side-Panel-In-Game.md#performance).

## First, see what the game does

The overlay shows the numbers over the game. It is on unless you turned it off: Settings › Graphics › **Overlay**, "Show the overlay over the game". Tap the row to pick its **Style** (**Table**, the default, **Pill** or **Classic**) and its **Preset** (**Full**, the default, shows the most).

- The frame rate and the frame time, with a frame time graph and the 1% low.
- The GPU's time a frame, and the CPU clock: how much of its top clock the processor may use now. A lower figure means the phone holds its processor back, as a hot phone does.
- The temperature of the hottest CPU or GPU zone: yellow from 70 °C, red from 80 °C.
- The battery's level, and its temperature once it is warm: yellow above 42 °C, red above 45 °C.
- Power draw in watts (in the **Table** style), and memory: the game's and the phone's.

In the **Pill** style a warm temperature shows in colour even when its item is off. In the **Classic** style a throttle dot sums it up: green, yellow, or red when Android reports the phone hot or the main CPU cores are held well below their top clock.

## The frame rate is low

The game runs below the rate it should. The cheapest changes come first; each one leaves the phone less to do.

1. Close the other apps, and let a hot phone cool down (see [the next symptom](#the-phone-gets-hot-and-the-frame-rate-drops-after-a-while)).
2. **Frame rate cap**: a lower cap leaves the GPU and the CPU less to do, saves battery and keeps the phone cooler. When the game cannot hold its rate anyway, a lower cap it holds is more even. It is on the game's page, **Graphics** › **Speed**, and in the quick menu, where it changes at once.
3. **Console mode** › **Handheld** draws as on the Switch's own screen, up to 720p, which is lighter than **Docked**.
4. A lower **Resolution**, or a **Resolution scale** below 1x: the game draws smaller, which is lighter. Both apply from the next start.
5. **Dynamic resolution** lets the game draw smaller while a scene is heavy, so its frame rate holds.
6. **Use fast cores** keeps the game's busiest threads off the processor's small cores. Faster, and a little warmer. Settings › Graphics › **Use fast cores**, or the game page's **Advanced** area.
7. Try the other GPU driver for the game: see [GPU drivers](../faq/gpu-drivers.md). A driver that draws wrong belongs on [The picture is wrong](graphics.md).
8. Some games have their own switches for less work, on the game page's **Game options**: for example **Full vegetation** off, or **Hidden layers off** on.

Settings › Graphics sets these for every game; the game's own page sets them for one game and comes first.

## The game runs slower than normal, in slow motion

The game runs at its normal speed only at its own frame rate. Below it, many games slow down with the frame rate, as they do on the console.

1. Bring the frame rate up (above).
2. For a game that offers it, **Full game speed** on the game's page (**Graphics** › **Speed**) keeps the game at its normal speed when the frame rate drops. The quick menu calls it **Full game speed at low frame rates**.

## The frame rate drops to 30, or swings

- A game that cannot keep 60 drops to 30, as on the console. For a game that offers it, **Hold 60 fps** keeps it at 60 when a frame is late: the frame rate is then less even, and the game runs a little slower while under 60.
- A frame rate that swings between two values is smoother with a **Frame rate cap** at the lower one.
- Short stutters the first time a scene shows: the game's page › **Advanced** › **Background pipelines** makes new pipelines on background threads, so you see a short pop-in instead of a stutter. It is on, unless the game's recommended settings or you turned it off.
- Parts of the picture missing for a moment on a first run are the same work: see [The picture is wrong](graphics.md).

## The phone gets hot and the frame rate drops after a while

That is thermal throttling. A hot phone lowers its processor's clocks to cool down, and the game slows with them. The overlay shows it: the temperatures turn yellow or red, and the CPU clock caps go down.

1. Let the phone cool. A cooler helps.
2. A lower **Frame rate cap** keeps the phone cooler. So do **Console mode** › **Handheld** and a lower **Resolution**.
3. Turn **Use fast cores** off if you turned it on: it is a little warmer.
4. Close the other apps.

For some games the app holds a rate above 30 at 30 while the phone is hot. The quick menu then says "Held at 30 fps while the phone is hot; the chosen rate comes back 30 s after it has cooled.", and the second screen's stats page reads "30 FPS (hot)". It goes back by itself.

A build also pauses for heat: see [Builds](builds.md#paused-the-phone-is-too-hot).

## The battery drains fast

A game keeps the GPU and the CPU busy. The overlay's power draw (in the **Table** style) shows what it costs.

1. A lower **Frame rate cap** saves battery.
2. **Console mode** › **Handheld**, a lower **Resolution** and **Dynamic resolution** leave the GPU less to do.
3. **Use fast cores** off.

## The sound crackles, stutters or drops out

A report with the log of that run is the way to get it fixed for that game.

1. Note where in the game it happens, and whether the frame rate drops at the same moment (the overlay shows it). Say both in the report.
2. Right after it happens, before you start the game again, share the log of that run: the game menu's **Share log** while the game runs, the game's page › **Help** › **Share log…**, or Settings › Help › **Share log**.
3. Open an issue with the **Game problem** form: the game and its version, where it happens, your device and the log. See [Troubleshooting](README.md).

## What to send

A game that runs slowly, heats up or sounds wrong goes to the **Game problem** form, with the log of that run (step 2 above). A screenshot with the overlay on helps: it shows the frame rate, the temperatures and the clocks at that moment, and its build tag names the app's build. See [Troubleshooting](README.md) for the form.
