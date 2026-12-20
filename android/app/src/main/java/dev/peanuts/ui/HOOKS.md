# dev.peanuts.ui — the library inside Banana's Home

Banana's Home (`dev.nxnative.android.MainActivity`) is the one home: its game box is filled by `Library.fill`, its Settings page starts with `LibrarySettings.add`,
its pickers' results pass through `LibrarySettings.result`, a game's page has a Build area (`GameSheet`) and Home's place shows the Builds page while it is open (`BuildsPage`). The look comes from `PUi`, a verbatim copy of
upstream's package-private `Ui` on the same `R.color`/`R.drawable` resources (`diff Ui.java PUi.java | grep -v '^[<>] *\(package\|import dev\|public\)'` is the
drift check; re-copy when upstream changes `Ui.java`). The five `dev.peanuts.ui.Feel` lines of `Ui.java` (marked `PEANUTS`) are not copied: Peanuts' screens
call `Haptics` themselves, and both would play.

## Upstream hooks (each one line, tagged `PEANUTS`)

| File | Hook |
|---|---|
| `MainActivity.build()` | `Ui.page(this, frame, 900)` — 640 → 900 dp: four covers per row on a handheld |
| `MainActivity.buildSettings()` | `dev.peanuts.ui.LibrarySettings.add(this, content);` before the Updates section |
| `MainActivity.buildSettings()` | `dev.peanuts.ui.SettingsPage.lay(this, content);` last: the rows into the ten sections (`SettingsSections`), a sidebar of them, or first tiles or cards of them |
| `MainActivity.onResumeViews()` | `dev.peanuts.ui.SettingsPage.glancesNow();` after `refreshSettings()`: a phone's cards say what they are set to again |
| `MainActivity.refresh()` | `dev.peanuts.ui.Library.fill(this, gameBox, games, Ondevice.cardView(), Ondevice::shows, this::gameCard, this::manage, this::refresh);` in place of the "Your games" block |
| `MainActivity.build()` | `else if (dev.peanuts.ui.BuildsPage.lay(this, content)) { ... }` before `buildHome`: the Builds page in Home's place while it is open |
| `MainActivity.fromIntent()` | `dev.peanuts.ui.BuildsPage.fromIntent(this, i);` a build's notification opens the Builds page |
| `MainActivity.onActivityResult()` | `if (dev.peanuts.ui.LibrarySettings.result(this, request, result, data)) return;` first (requests 60–66) |
| `AndroidManifest.xml` | `CatalogActivity` under `@style/Theme.Banana`; no Peanuts launcher entry (MainActivity keeps LAUNCHER) |
| `src/ondevice/AndroidManifest.xml` | the `BuildService` line (import → Prepare → companion) |

`gameCard`, `manage`, `refresh` stay private in MainActivity: the hook passes them as method references (`addGame` stays in MainActivity, unused by Home since SPEC3).

## Pieces

- `HomeViews`, `HomeShelf`, `HomeDock`, `CoverMarks`, `Hammer` — Home's five views (Grid, Row, Compact, Carousel, Covers), Row's and Carousel's strip, the
  phone's dock (Find's field, the pinned tabs, the view's name, Covers' name bar), the covers' marks (the building pill with the hammer, the NO SUPPORT
  tape). `MainActivity.buildHome`'s Peanuts block takes `Library.headerTools` (`HomeBar`, one bar: Find, Sort, View, Build all, the app's update) and
  adds FAQ, Settings and `users.ProfileButton` to it.
- `Library` — Home's game box (SPEC3): the filter row (All · Building · Ready · Build needed · Not Supported Yet, Find; Building only while a build or
  upstream's Prepare runs, its count in banana), then one cover grid (PUi.tile at cell size with the NACP icon, four columns on a handheld, the state on the cover,
  the name under it; Building → Ready by last played → Build needed A–Z → Not Supported Yet A–Z, no sections). Tap = Play (`Upstream.launch`, Banana's
  `MainActivity.launch` by reflection) for a ready listed game, the sheet otherwise; long press / Y = Banana's Manage (listed) or the sheet (scanned); L/R shoulders
  = previous/next filter. The Building filter holds the full cards (the build card, upstream's Ondevice card) two per row; in All the building game is a cover with
  a progress strip and a `Building · N %` chip that opens that filter. The first-run setup (`SetupPage`, `SetupPeanut`) in place of the library until a game folder is set and the setup ended; the scan (`LibraryScanner`) and the catalog
  (`CompanionPort`) off the main thread; a scanned game that is ready goes into upstream's list (`Upstream.addToList`) so Play and Manage are Banana's own.
- `GameSheet` — a game's build: the Build area of its page (`GamePage`, `GameAreas.BUILD`): what happens now (its build with step, percent and time left;
  its place in the queue; how its last build stopped and what helps), keys and firmware first, an update found and Rebuild for a built game, the game files as
  cards (base, update with whether this app knows it, DLC), destination, space, companion and time, and the quiet ways with their reasons (Build anyway, Import
  again…, Import pack…). The page's one yellow button of a game without a build (`primary`: Build, Add to queue with its place, or the setup step) sits where
  Play does. What goes in (which update or none, which DLC) is the Update and DLC cards' choosers (`dev.peanuts.build.FileChoice`, issue #867); their file pickers come back
  through `LibrarySettings.result` (requests 65, 66). A game the scan found but that has no build gets a
  page of its own (`dev.nxnative.android.GamePagePort.openBuild`): Build, Files and Help.
- `BuildsPage` — everything about building in Home's place: Now (the build that runs with its steps, why the queue waits, Pause, Stop; Up next with Build next,
  Move up, Move down, Remove), History (`dev.peanuts.build.BuildHistory`: what ended, why one stopped and what helps), Screens off and Settings in its header.
  `BuildSteps` holds the step names, the live numbers and the causes in words for both.
- `LibrarySettings` — Settings › Library: folders (`LibraryFolders`, the kinds in `dev.peanuts.folders`), keys, firmware, Rescan, Haptics (System / Off),
  Motion (System / Reduced), Companions; the pickers (also the first-run setup's and the sheet's).
- `SettingsPage`, `SettingsSections`, `Icons` — Settings in ten sections: the table of which row goes where (by title; a row it does not know goes to
  the section of its old heading, under More), the page that shows one section (a sidebar on a window 600 dp wide or more; on a tablet or an upright phone the sections first, as tiles or as cards of what each is set to, and Back to them), and the
  Peanuts icons (`pi_*` drawables, their two colours from a style; found by name, so a build without the Peanuts resources keeps its emoji).
- `SettingsHelp` — what each Settings row does and its app default, for the second display's explanation of the row the focus is on
  (`BottomScreen.explain`, `BottomPanel`'s explanation page).
- `AboutPage`, `AboutData`, `Cracked`, `CrackedCount`, `CrackedPeanut`, `Crack`, `PeanutArt` — Settings › About and Peanuts cracked: the four tabs, the
  count and its rules (upstream's tap counter plus builds, shaders, play time and firsts), the app's peanut (PrepareCover's, shared), cracked open on About
  and on a tapped background peanut (`BananaBackgroundView.drawBanana`'s one PEANUTS line).
- `SettingsSearch`, `AdvancedPort` — Settings' one search: the matching and order (Advanced's rule over every row), and Advanced's own search and page
  reached by reflection (`AdvancedSettings.table`, `AdvancedTable.visible`, `MainActivity.openAdvanced`).
- `Haptics`, `Motion`: the launcher's feedback, six haptic words (TICK, CLICK, HEAVY, EDGE, DONE, REJECT) and six motion tokens (SNAP, FOCUS, ENTER, EXIT,
  EMPHASIS, PROGRESS), called from `Library`, `GameSheet`, `LibrarySettings` and `CompanionVersions`, never from inside `PUi` (it stays a verbatim copy). No
  upstream hook: the D-pad's focus haptic rides on the key listeners the library's own views have, the app-in-front flag and the focus after a game on
  activity lifecycle callbacks `Library.fill` registers, and the sheet and launch animations are resources in `src/peanuts/res` found by name. Animations
  write alpha, translation and scale only, and none runs while a direction is held. `Library.render` skips a rebuild that would show the same thing, and a
  rebuild keeps the focus (by title ID) and the scroll position.
- `Feel`: the same words and tokens for the pages upstream draws (a game's page, held cover; Settings and Home's cards through the same widgets), called from
  marked one-line hooks in upstream's `Ui`, `PadFocus`, `MainActivity` and `GameSettings` and from `dev.peanuts.settings`. The table: `dev/peanuts/settings/HOOKS.md`,
  section 4. `Haptics` and `Motion` themselves still take no upstream hook.
- `LibraryScanner`, `Upstream`, `CompanionPort`, `ImporterPort` — as before (reflection into upstream and the sibling Peanuts packages).
- `Themes`, `ThemeStart`, `Backdrop`, `ThemePage`, `ThemeRing` — Settings › App › Look › Theme. `Themes` holds the chosen theme and puts its
  `PeanutsColors.*` style (src/peanuts/res/values/peanuts_themes.xml) on a theme; `ThemeStart` (a provider per process) does it for every activity
  before its views, the Peanuts presentations call `Themes.apply` themselves. Banana's `bn_*` colours are theme colour lists in the overlay, so the colours
  need no code in `Ui` and `PUi`; their surfaces ask `ThemeParts` (below) with the same calls in both files, so the drift check above still holds
  (its only new line is `Ui`'s import of `ThemeParts`, which `PUi` shares a package with). `Backdrop` draws the theme's background in `BananaBackgroundView` (four PEANUTS lines) as one field over both screens
  (`BackgroundFlow.place`); `ThemePage` is the page of cards (the bottom screen stays with it, `AppScreens`, and is made again in a chosen theme,
  `BottomScreen.restyle`); `ThemeRing` the frame round a starting game's cover, in the cover's rounded square (StartView). `peanuts/tests/test_themes.py`.
- `ThemeParts`, `Glass`, `FocusGlide`, `Slide`, `GlassSwitch`, `Toasts`, `Spring` — a theme's components ([THEMES.md](../../../../../../../../peanuts-docs/players/THEMES.md), the
  component contract). `ThemeParts` holds each theme's look (materials, corners, focus, press, motion) and is what the shared builders ask for every
  surface: `Ui`, `PUi`, `Strip`, `PadFocus`, `Motion`, and the few pages that draw a card of their own (`GamePage`, `GameSheet`, `SettingsPage`,
  `HomeDock`, `BottomPanel`); as built (every theme with the Glass switch off, and Custom with solid panels, standard corners and the frame) each
  call returns the builder's own drawable. `Glass` makes the frost, gloss, rim and ring drawables and the slab that bends the background (a
  RuntimeShader from Android 13) and draws it again only when it or the background moved; `FocusGlide` is the one gliding ring per window that `PadFocus.watch` hands the focus to; `Toasts` is every screen's short note
  (Android's Toast, or a glass note); `Slide` the picked mark of a segmented choice and of Settings' sidebar that slides from choice to choice;
  `GlassSwitch` the switch of the frosted and glass looks (named by its drawables); `Spring` the spring Motion and the ring move on. The platform widgets take `PeanutsParts.*`
  (`src/peanuts/res/values/peanuts_parts.xml`), which `Themes.parts` puts on after the colours.
- `GameArt`, `CustomTheme`, `Shade`, `GamePictures` — the Game art and Custom themes and a game's own pictures. `GameArt` hears the focused cover from
  `BottomScreen.focus` (else the game played last, `RecentGames.latest`) and gives `Backdrop` its blurred, dimmed picture; `CustomTheme` keeps Custom's
  picture or colour, ground, accent, dim and both-screens switch (its own preferences, `peanuts_custom`), and `Themes.colours` puts its ground and accent
  styles on (`PeanutsGround.*`, `PeanutsAccent.*`); `Shade` reads, blurs and measures the pictures (quiet text 4.5 : 1 on every part). `GamePictures` is
  Game options › Pictures (`GamePage`, Game options area): a chosen cover takes the place of `files/icons/<title ID>.png`, the game's own kept beside
  it; its picker results come back through `LibrarySettings.result` (88, 89). One upstream line: `InGamePanel` keeps a chosen cover over the game's own icon.
- `Winter`, `ThemeUnlock` — Winter, the limited theme. `ThemeUnlock` reads the file Theme › Import takes (a zip with `peanuts-unlock.txt`, made by
  `peanuts/scripts/theme_unlock.py`) and checks its code against the SHA-256 in `KNOWN`; `Themes.unlock` keeps it (`peanuts_unlocks`) and `Themes.shown`
  puts the unlocked theme first on the Theme page. `Winter` draws its snowy night for `Backdrop` (and a puff of snow at a tap, `Backdrop.taps`), its
  wreath for `ThemeRing` and its candy-cane fill for `Strip`.

## Launching a Ready game

Upstream's own card (Play → `MainActivity.launch`). `GameEnv.ensureDefaults`/`ensureBuildId` run for every ready game after each scan, so the env is set before Play.
