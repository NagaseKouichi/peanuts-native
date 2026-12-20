# The session report

Every game session in Peanuts is measured while it runs: the frame rate and its 1% low, the stutters, the power, the battery, the SoC's temperature. The
quick menu's Peanuts tab shows it, and the Session report at the bottom of the tab exports it. The same report is written as files, so a tester gets it
with adb. It is the evidence for a new game's test build ([NEW-GAME.md](NEW-GAME.md#7-test-on-the-device)): how long the game ran, how smoothly it ran,
on which driver and with which settings.

## In the game

Open the quick menu (Home held, or Back held on the AYN Thor), then the Peanuts tab (the peanut at the top of the rail). At the bottom of the tab:

- **Export** writes the report now and sends its JSON file to another app (a chat, Files, a GitHub app).
- **Share** sends the report as text, ready to paste into an issue or a comment.

## With adb

The report is written every minute while the game runs, when the game leaves the screen and when it is stopped from the game menu. It lives in the
app's external files:

```sh
adb pull /sdcard/Android/data/<application ID>/files/reports/latest.json
adb pull /sdcard/Android/data/<application ID>/files/reports/latest.txt
```

The application ID is the app's: `dev.nxnative.android.peanuts` for the release app, the test app's own for a test build
([NEW-GAME.md](NEW-GAME.md#6-a-test-app)). Each session also keeps its own pair, `<title ID>-<yyyyMMdd-HHmm>.json` and `.txt` (the time the session
started), so earlier sessions stay:

```sh
adb shell ls /sdcard/Android/data/<application ID>/files/reports/
```

## What it holds

The text report is meant for people:

```
Peanuts session report
Game: <name> (<title ID>, <version>)
App: Peanuts Native <version>
Device: AYN Thor, Android 13
GPU driver: <driver>
Played: 42m
Frame rate: 29.8 fps on average, 1% low 24 fps
Stutters: 3
Power: 7.9 W on average, 5.5 Wh used
SoC: peak 61 C
Settings: 30 fps cap, Balanced, play for 2h 00m
Written: 2026-12-03 21:15
```

The JSON report is meant for tools. Its fields:

| Field | Meaning |
|---|---|
| `report` | the format's version, 1 |
| `title_id`, `name`, `version` | the game; `version` only when the game file says it |
| `app` | the app's version |
| `device`, `android` | the device's maker and model, its Android version |
| `driver` | the GPU driver the game ran on |
| `played_s` | the session's length in seconds |
| `fps_avg`, `fps_low1` | the session's frames over their time, and the frame rate of its slowest 1% of frames; -1 when there was no reading |
| `stutters` | frames that took 50 ms or more and over 2.5 times the median (`dev.peanuts.shaders.ShaderWatch`) |
| `watts_avg`, `wh_used` | the power on average while the game played and the device did not charge, and the energy used then; `watts_avg` -1 without a reading |
| `soc_peak` | the SoC's highest temperature in °C, -1 without a reading |
| `settings` | the frame rate cap, Battery target's profile and goal, the Peanuts tab's switches |
| `fps` | the frame rate over the session, up to 120 points, oldest first; each the worst of its stretch, so dips stay visible; `null` for no reading |

Nothing in the report names the player, their account or their files: only the game, the app, the device and how the session ran.

The numbers come from `dev.peanuts.ingame.Session`, sampled every 2 seconds for the whole session, whether a menu shows or not. A moment without new
frames (the game paused, or in the background) counts for nothing: not in the averages, the energy or the graph, where it is a gap. The newest 50
sessions' files are kept; older ones go when a new session writes its first report.
