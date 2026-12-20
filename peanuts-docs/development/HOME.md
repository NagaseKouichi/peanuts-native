# Home: how Peanuts' library looks, moves and answers

The rules of Home in one place, as the code has them (`android/app/src/main/java/dev/peanuts/ui`). A change to Home changes this page with it. Plain rules
that can be checked live in plain Java with JVM tests (`HomeViews`, `HomeOrder`, `HomeFilters`, `LibrarySort`, `PadGlyphs`); what must stay wired is
checked by reading the sources (`peanuts/tests/test_home_views.py`, `test_home_filters.py`, `test_home_more.py`); the layout on a device by
`peanuts/scripts/home_layout.py`.

## Views

| View | What it shows | Columns (by window width) |
|---|---|---|
| Grid | covers with their names | 2 under 540 dp, 3 under 700 dp, 4 from 700 dp |
| Row | the chosen cover large, its name and state beside it on a wide screen, the next covers small | a strip |
| Compact | a list: small cover, name, state, play time | 1 under 540 dp, 2 from 540 dp |
| Carousel | the chosen cover in the middle, its neighbours at the sides | a strip |
| Covers | covers only; the chosen game is named in a bar at the bottom on one screen | 4, 5, 6 |

- Two fingers pinch Grid and Covers larger or smaller, one column a step (`HomePinch`): Grid 2 to 7 (5 under 700 dp, 4 under 540 dp), Covers 3 to 10
  (7, 6). The change is kept per view. The covers glide to their new size.
- Row and Carousel stand on a stage that is exactly the room under the tabs: the page never scrolls and the header is never cut. The large cover is
  as tall as the window leaves under the stage's top, at most 36 % (Row) or 34 % (Carousel) of the width, at least 80 dp. The small covers are
  0.67 (Row) or 0.69 (Carousel) of it. Only when large type leaves no room even for the least cover does the page scroll again, so nothing is out
  of reach.
- One screen (a phone, Bottom screen off): the chosen game's state, play time and keys come with its large cover.
- Split (no second screen, not docked, a window of at least 840 by 560 dp: a tablet, an unfolded phone): Grid, Compact and Covers take the left, a
  320 dp pane at the right shows the chosen game large with A's action and its page. A tap chooses for the pane; a tap on the chosen one does its A.
  The pane stays in sight while the covers scroll.
- One bar at the top right (`HomeBar`), a capsule in the tint the buttons had: the library's (Find, Sort, View, Build all), the app's update, then
  FAQ, Settings and the user playing now (with two users or more). Each is an icon in a 44 dp cell with a thin line to the next; Find's words (while
  it filters) and the update's state (not on a phone held upright) stand beside their icons, the user's face is round, Settings carries the X glyph on its corner. Each button is a focus stop of its own;
  the one a controller reaches says its name under the bar for a moment, as a held finger does. Each shows only while it has something to do, and a
  hidden one leaves neither a gap nor a line (the bar draws its lines only between buttons that show): Find and Sort from two games on (Find also while it has
  words), Build all while it would build something: a game that needs a build or whose build stopped and that does not wait already, or a
  built game whose pack an app update left behind (read off the main thread; the button comes once that is known). A game whose sheet asks first
  (its file is gone, its version is not listed) does not count, as Build all leaves it out.
- A phone held upright: Find, Sort, View and Build all in a dock at the thumb, with the same rules: the same capsule with a line between two
  buttons, a caption under each icon; the tabs stay at the top while scrolling.

## Tabs

- The states, each only when it has games: All, Building (while something builds, its count in banana), Ready, Build needed, Not Supported Yet. No
  tab row when one state has every game.
- No other tabs: a tab is a state of the games, nothing else.
- L and R step through the tabs, round.

## The order

- Sort: Last played (the default), Name A to Z, Recently added, Play time (`LibrarySort`); Ready, Build needed and Not Supported Yet apart unless the
  player joins them. What builds comes first in All.

## A cover

- Corners 16 dp; a 3 dp banana ring 3 dp outside the cover when it has the focus (or is the split pane's game); it grows a little (Motion.focus).
- One mark at the top right, a sixth of the cover between 18 and 24 dp, a third of that in from the corner: the green check for Ready, the update
  arrow (banana while new, quiet once seen), the tool for Build needed, a folder for a file that is gone, layers for a version this app does not
  build, a stop for a build that stopped, the hammer pill with its percent while it builds, "#2" on a pale banana in the queue.
- "New" at the top left, the mark's height, banana: seen less than 14 days ago and never started (`HomeOrder.isNew`).
- Not Supported Yet: greyed under a NO SUPPORT tape (only peanuts under 72 dp).
- On a letter cover (no picture) the yellow marks get an edge in the letter's colour.

## Colour

- The `bn_*` colours only; banana for focus, marks and the accent; leaf for Ready; danger for what stopped.

## Keys and touch

| Input | Does |
|---|---|
| A, a tap | the cover's action: Play, Build…, the build card, Update… |
| Y, a long press | the game's page, at once (no menu in between); a build's Y: Stop, or Remove from queue while the bottom screen offers them |
| B | back |
| L, R | the previous or next tab |
| ZL, ZR | sorted by name: the previous or next letter (its letter shows large for a moment); otherwise a screenful back or on |
| D-pad | the focus; at an end the edge's haptic, once |
| X | Settings |

- The key bar (Row and Carousel on a wide screen with a controller) and every key glyph show the buttons of the pad in use: letters, or a
  PlayStation pad's cross, circle, square and triangle (`PadGlyphs`).
- A long list sorted by name (24 games or more) has a letter rail at the right edge for touch (`LetterRail`), when it reads A to Z: not in All
  while the sort keeps the states apart (three A to Z runs).
- Continue, the game played last: a pill at the end of the tabs on a wide screen, a card above the games on a phone held upright.
- A long press on the app's icon offers the last four games played; a game can get its own icon on the phone's home screen (its sheet).

## Motion

All of it off or a plain fade under reduced motion (`Motion.on`).

| What | How long |
|---|---|
| a press, a snap | 90 ms |
| the focus | 130 ms |
| rows entering, a fade in | 180 ms, 24 ms between rows |
| a mark popping in | 320 ms, overshoot |
| the strip settling | 150 ms (Row), 200 ms (Carousel); a flick 120 ms plus 90 ms a game, at most 320 ms |
| Home's colours | 320 ms crossfade |
| another view, a pinch | the covers glide 300 ms to their new places (`FlipCovers`) |
| a game's page | its cover flies from Home into the page, 300 ms |
| a build that ended in front of the player | the peanut cracks on its cover (1.2 s), then the check pops in |

The background on both screens stands still 15 s after the last input and moves on from there at the next one (`Ambient`, `peanuts-docs/players/THEMES.md`).

## Feel

Six feedback words (`Haptics`): TICK a step, CLICK a choice, HEAVY Play and a context menu, EDGE the end of a list, DONE a long job ended well,
REJECT a refusal. Each has a least gap (120, 60, 60, 250, 0 and 300 ms); a step right after a stronger word, and while a direction is held, is
dropped. The strip ticks once per game a finger or a flick carries it past.

## TalkBack

Every cover says its name, its state, "new" when it is, the view and its place: "Pokémon Legends: Z-A, Ready, Grid, 3 of 12". The strip says the
same for the chosen game. The type size can reach 200 % (`home_layout.py --fonts 1.0,2.0`).
