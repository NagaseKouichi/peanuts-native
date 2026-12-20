# The picture is wrong

Find what you see below and try the steps in the order given: the first ones are the quickest. For a screen that stays black from the start, see [A game does not start, or stops](start-and-crashes.md#the-screen-stays-black). How to install, pick and remove GPU drivers is in [GPU drivers](../faq/gpu-drivers.md).

A game's own GPU driver is on its page: on Home, hold the game's cover › **Graphics** › **GPU driver**. The one for every game is Settings › Graphics › **GPU driver**. A game's own choice wins, and a change applies at the next start.

## "Part of the picture is not drawn on this GPU driver"

The full notice reads: "Part of the picture is not drawn on this GPU driver (… % of draws skipped). Another driver may draw it: Settings › GPU driver, or this game's Game settings. Driver now: …."

The GPU driver refused part of what the game draws (some of its shaders or pipelines, or a feature this GPU lacks), so that part is missing from the picture. The app checks this from 30 seconds after the start and shows the notice once a run, small, at the bottom; a tap closes it, and it fades after 20 seconds.

1. Pick another GPU driver for this game, and start it again. The notice names the driver in use ("Driver now").
2. Run Settings › Help › **Readiness check** on the new driver ([first steps](README.md#readiness-check)).
3. If every driver you try shows it, share the log and open a **Game problem** issue.

## "This GPU has no mesh shading"

The full notice reads: "This GPU has no mesh shading, so some models are missing from the picture (… % of draws skipped). Another GPU driver may not change this."

The game draws some of its models with mesh shaders, and this GPU, with this driver, has none. Unlike the notice above, this one gives no driver advice: the app knows of no driver that helps on this GPU.

To see neither notice: turn on Settings › App › **Smooth Experience** with its **Graphics driver notice** ("No notice when the graphics driver left out parts of the picture."), and the log still notes it. Or set the **Skipped-work notice** row of the Advanced switches to 0, which turns the check off ([Settings: Advanced](../Settings-Advanced.md)).

## "Preparing graphics" over the picture

The full notice, at the top of the picture, reads: "Preparing graphics: … pipelines left. Parts of the picture may be missing until they are ready (first run only)."

This is not an error. The GPU driver is still making the game's drawing pipelines in the background, and what needs one that is not ready is left out of the picture until it is: objects, ground or effects can be black or missing for a while. The notice counts down and goes when it reaches 0. As it says, this is for the first run; if it comes back at every start, see [below](#objects-are-black-or-missing-every-time).

Before some games start, the app shows **Preparing shaders** with a count instead: "This happens once for each graphics driver. After that the game starts right away." ([A game does not start](start-and-crashes.md#preparing-shaders-before-the-game-shows)). After a change of GPU driver both come once more, for that driver: judge a new driver on its second start.

Settings › App › **Smooth Experience** with its **Preparing graphics notice** hides this notice ("On a first run parts of the picture may be missing for a moment.").

## Objects appear a moment late

A new object or effect shows a moment after the rest, or is missing for a moment when the game first draws it.

This is **Background pipelines** at work (hold the cover › **Advanced**): "A short pop-in, not a stutter". The game's pipelines are made in the background, and what needs one is left out until it is ready. It is on by default. Turned off, each is made when first drawn instead ("Made when first drawn: may stutter"): no pop-in, but a short stop of the game each time.

## Objects are black or missing every time

When parts of the picture are black or missing at every start, not only on the first run:

1. Pick another GPU driver for this game, and start it twice: the first start on a new driver prepares its pipelines.
2. If the game's page shows **Shader update** under Play, tap it, then **Update shaders**. It makes the game's shaders again on the device, "which can take a long time for a big game: keep the phone charging."
3. After an app update, build the game again: hold its cover › **Build** › **Rebuild**.
4. Report it with the log and a screenshot ([first steps](README.md#opening-an-issue)).

## The picture is striped, or the app's own screens blink

The game's picture is striped, and the app's own screens (the stats page, the in-game panel) blink or break.

This is what a known broken driver build does on some GPUs. When a game starts with such a build, the app asks first: **GPU driver problem**, "This GPU driver draws broken on this phone: the picture and the app's own screens can be striped or blink." The GPU driver lists mark the build too: "draws broken on this phone (striped picture, broken menus). Use another driver."

The one the app knows: **Turnip v27.0.0-R3** on Adreno 7xx GPUs, such as the AYN Thor's Adreno 740. The notice names what works instead: "Turnip 27.0.0-R2 or another driver works."

1. Tap **Change driver** and pick another driver ([GPU drivers](../faq/gpu-drivers.md)).
2. If you see this with a driver the app does not mark, try another driver all the same, and report it with the driver's name and version.

## Spikes or flicker on models

Models show spikes, or flicker, with Qualcomm's own driver.

The Advanced switches have a row for it, **Mesh prepass workaround**: "Try this if the picture shows spikes or flicker on models (it is a workaround for Qualcomm's driver)". Its **Auto** is "On with Qualcomm's driver when its mesh shaders are on, else off".

1. Hold the game's cover › **Advanced** › **Advanced switches**, search **Mesh prepass workaround**, and set it **On**. It applies at the next start.
2. If it does not help, set it back to **Auto** and try another GPU driver.

## The picture is too bright

Look at the game's **Upscaler** (hold its cover › **Graphics** › **Upscaler**). When it is on "FSR 1 (sharp, fast; too bright on Qualcomm's driver in some games)", the choice says it itself: pick another one, such as "SGSR 1 (sharp, fast, one pass)" ([Settings: Performance](../Settings-Performance.md)).

If no upscaler changes it, try another GPU driver, and report it with a screenshot.

## Generated frames look wrong

With **Frame generation** on, the frames it adds can look bad when the game itself runs slowly. The Advanced switches have **Frame generation floor** for this: "generated frames look bad when the game runs slowly (raise it)". Raise it, or turn frame generation off ([Playing](../faq/playing.md)).

## Something else looks wrong

For any other wrong picture (wrong colours, broken textures, effects in the wrong place), try these in order, and start the game after each:

1. If the game's **Graphics** area shows **Recommended for this phone**, pick **Recommended**: the settings you changed that have a recommendation for this phone take it again ([Settings: Performance](../Settings-Performance.md)).
2. Pick another GPU driver for this game.
3. Tap **Shader update** if the game's page shows it, or build the game again after an app update (hold its cover › **Build** › **Rebuild**).
4. Put back what you changed: **Advanced** › **Advanced switches** › **Reset all** for this game.
5. Report it: a screenshot or a short video helps most for a wrong picture, with the log and the GPU driver's name ([first steps](README.md#opening-an-issue)).

## A driver made it worse

1. Go back to the phone's own driver: hold the game's cover › **Graphics** › **GPU driver** › **System**, and start the game again. If the problem goes away, the driver was the cause.
2. If the game's GPU driver page offers **Recommended (…)**, try that one: it is recommended for this game on this phone.
3. Under **Add a driver**, try another release of the same source, or a driver from another source ([GPU drivers](../faq/gpu-drivers.md)).
4. If only one game is affected, give that game its own driver and leave the one in Settings as it is.
5. Run Settings › Help › **Readiness check** and **Graphics self-test** on the new driver ([first steps](README.md)).

Judge a new driver on its second start: the first one prepares its pipelines ([above](#preparing-graphics-over-the-picture)). When a game closes with "The GPU driver stopped responding, so the game had to close." or one of the GPU codes (`gpu-lost`, `gpu-hang`, `crash-driver`), that driver does not work for this game: pick another ([The GPU driver](start-and-crashes.md#the-gpu-driver)).
