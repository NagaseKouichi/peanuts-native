# Themes

Settings › App › Look › **Theme** changes the app's background, its colours and the look of its components. Games never change: the game's picture,
the overlay, the in-game menus and the touch controls keep their own look in every theme. The code is in `dev.peanuts.ui` (`Themes`, `ThemeParts`,
`Backdrop`, `ThemePage`); the screens themselves carry no theme code.

## What a theme sets

| What | Where it lives | How the screens get it |
|---|---|---|
| The 15 colours (`bn_*`) | One `PeanutsColors.*` style per theme in `src/peanuts/res/values/peanuts_themes.xml`; Custom puts a ground and an accent style on together | Every `bn_*` colour is a colour list that reads a theme attribute, and `Themes` puts the style on every activity's theme before its views are made (`ThemeStart`, one provider per process) |
| The background | `Backdrop.paint`, one field over both screens of a dual-screen device (`BackgroundFlow`) | `BananaBackgroundView` asks `Backdrop` first, wherever it is placed |
| The components | A `ThemeParts.Look` per theme, and for platform widgets a `PeanutsParts.*` style (`values/peanuts_parts.xml`) | The shared builders ask `ThemeParts` for every surface (below); `Themes` puts the parts style on after the colours |
| The app's mark, the start ring | `pn_icon_<theme>` drawables, `ThemeRing` | Home's header, the bottom screen, a game's start |

Classic follows Android's dark mode. Every other theme keeps its own ground, light or dark.

## The component contract

A theme can make each of these components its own. A component asks for its look in one place, when it is built; nothing about a component's
behaviour, size, words or TalkBack labels depends on the theme.

| Part | Components | Built by |
|---|---|---|
| `CARD` | Cards and list cards on every page, a focused card, the game page's tiles, a game's file cards, Settings' section tiles, the phone's Home dock, the bottom screen's cards, the Theme page's cards | `Ui.card`, `listCard`, `focusCard`; `PUi` the same; `GamePage`, `GameSheet`, `SettingsPage`, `HomeDock`, `ThemePage` |
| `INNER` | A card inside a card | `Ui.inner` |
| `TILE` | A list row's icon tile, the bottom screen's explanation icon | `Ui.Setting`, `SettingsPage`, `GamePage`, `GameSheet`, `BottomPanel` |
| `BUTTON` | Tonal, soft, danger and quiet buttons, a card's big action, icon buttons, the bottom screen's key buttons, the Find field's clear button | `Ui.button`, `action`, `iconButton` |
| `PRIMARY` | The primary button, the picked word of a segmented choice, the picked entry of Settings' rail, a build's state pill | the same, `Ui.Segmented`, `SettingsPage`, `BottomPanel` |
| `PILL` | Chips, pills, tags, state chips, a warning chip, a segmented choice's track, a progress bar's track | `Ui.chip`, `pill`, `tag`, `statusChip`, `warnChip`, `Segmented`; `Strip` |
| `ROW` | A list row's press, a rail entry and its selected state, a tab's press and its picked state | `Ui.Setting`, `navItem`, `tabs` |
| `TAB` | The picked tab's mark | `Ui.tabs` |
| `TOPBAR` | The strip under the status bar that scrolled cards pass under, the game page's bar of its primary button | `Ui.page`, `GamePage` |
| `FIELD` | Home's Find field | `HomeDock` |
| `PROGRESS` | Progress bars and Peanuts cracked's bar | `Strip`, `BottomPanel` |
| `COVER` | A game's cover in every Home view (Grid, Row, Compact, Carousel, Covers), on the game page and on the bottom screen | `PUi.tile`, `tileIcon`; `GamePage` |
| Focus | The controller's place | `PadFocus`; `FocusGlide` |
| Motion | The focus scale, a press's way back, rows and pages that enter, the gliding focus | `Motion` |
| Notes | The app's short notes | `Toasts` (every screen calls `Toasts.makeText` where it would call Android's `Toast`) |
| Platform widgets | Switches, sliders, check boxes, radio buttons, text fields, dialogs and their buttons | The theme's `PeanutsParts.*` style: `android:switchStyle`, `seekBarStyle`, `checkboxStyle`, `radioButtonStyle`, `editTextStyle`, `alertDialogTheme` |
| Dialogs | Every dialog's layout inside the theme's panel: the title, one side edge (24 dp) for text, rows, a list's items and the buttons' words, a column that scrolls, 20 dp between groups, 6 dp under a heading and over a helper text, rows without a gap, the buttons' row; B as Back | `Sheet` (`Ui.sheet`, `PUi.sheet`, `explain` and `confirmDanger` build on it; its blocks `Sheet.Body`, `tabs`, `slider`, `heading`) |

A screen built from these takes a theme's parts without a line of its own, and so does a screen added later. A surface a screen draws itself with
`PUi.round` stays as it is in every theme.

### What a look sets

- **Material**, per part:
  - **Solid**: a filled shape with its edge.
  - **Gloss**: the fill as it is, a light along its top and a lit rim.
  - **Frost**: the fill laid see-through, a light along its top and a rim lit from above.
  - **Glass**: the theme's background seen through the surface. The piece of background under it is painted again for the same moment the background
    view drew and bent by a shader: the rim has a round bevel that pulls the picture in from further inside, red and blue part along the bevel (a
    coloured fringe), the rim catches more light the steeper it is (Fresnel) and most along its top, and a tint of the card's colour keeps text readable.
    Android 13 and newer; Android 12 shows the piece blurred under the tint; where no background is in the window (a dialog's own window) a glass
    surface draws as frost.
- **Corners**: a scale for every corner radius, and which parts are capsules (fully round ends).
- **Focus**: PadFocus's two-tone frame on the focused view, or one ring of glass per window that glides from the control the focus left to the one it
  reached, taking that control's corners.
- **Press**: the colour of a press's ripple.
- **Motion**: Motion's quick easing, or a soft spring that passes its end a little and settles. On the spring a pressed button, card or row dips
  deeper and bounces back, rows and pages rise further as they come in and grow into place from 97 %, the picked word of a segmented choice springs
  into place, a page opens growing from 94 % while the one under it steps back, and a dialog pops in from 86 %. The picked mark of a segmented
  choice (About's Overview, Games, Credits and Licenses among them) and of Settings' sidebar is one piece that slides from the old choice to the new
  one (`Slide`): the edge in front leads and passes its place a little, the edge behind follows, so it stretches as it goes and settles round; the
  choice plays its click as it is picked.
- **Notes**: Android's own Toast, or a note of glass at the top of the screen in front: what is behind it blurred where the device blurs behind windows
  (cross-window blur; off with battery saver), the card's colour over it, its rim lit. It takes no touch and no focus, TalkBack reads it out, it stays
  as long as Android's accessibility timeout asks, and a new note takes the place of the one showing. Notes from a game's screen keep Android's Toast.
- **Platform widgets**: a switch (`GlassSwitch`) whose capsule fills with the theme's green as its white pill crosses it; the pill slides on a spring,
  stretches while it moves and, while a finger holds it, grows into a lens of clear glass with a lit rim that lets the track show through. A frosted
  track with the accent behind a pearl thumb for a slider,
  frosted check boxes and radio buttons that fill with the accent, a frosted capsule field whose rim takes the accent with the focus, and dialogs of
  glass (the device's background blur behind them where it has one).

With the Glass switch off, every theme (Classic, Black, Aurora, Contours, Horizon, Paper, Monochrome, Liquid frost, Iridescent, Lens, Game art,
Winter) has the built look: every call returns the drawable its builder made before, so these themes look exactly as they did. Custom with solid
panels, standard corners and the frame is the built look too.

### Moving and still

A glass surface draws again only when what it shows changed: its view moved on screen (a scroll, a page coming in, drawn in that frame) or the
background under it moved (followed at most 30 times a second; the background drifts a few pixels a second). A still background and nothing moving
draw no frame, as in any theme. The gliding ring follows its control before each frame the window
draws anyway, and asks for none of its own.

Home's background, on both screens, moves while someone uses the app and stands still 15 s after the last touch, key, stick or focus change
(`Ambient`); the next input starts it again from where it stopped, and its glass with it. With Home idle the app draws no frame.

Under Motion: Reduced (the app's setting, battery saver, heat, a screen reader) or with Android's animations off, every background stands still, the
spring is not used, the gliding ring and a picked mark jump and do not fade, a switch's pill is where the switch puts it and does not grow, notes,
pages and dialogs only fade, and nothing dips or grows.

## Glass

The **Glass** switch at the top of the Theme page gives every theme with a background the glass look: glass cards and a glass strip under the status
bar, frosted controls, capsule buttons, a gliding ring of glass as the controller's focus, covers with a rim of light, the spring, glass notes and
glass dialogs. Classic (its peanuts are drawn apart from the field) and Black have no background for glass to bend, so the switch is off there. It is
off until the player sets it; choosing Lens turns it on until then. Custom keeps its own corners and focus under it.

A glass card is clear at its rim, where the picture bends the most and splits into its colours, and has the card's colour laid over its middle,
where words sit (a third of it at the rim).

## Lens

Lens is the theme made for glass: a deep ink ground with five pools of coloured light (electric blue, violet, sea teal, magenta, sky) that wander
slowly over both screens (a turn in about 70 to 110 s), thin lines of light flowing sideways and small soft points drifting up, so the glass has
something to bend; pearl primary buttons and a sky-blue focus. It drifts a few dp a second, so it draws 30 frames a second, and its pools are
painted once a frame at a quarter of a pixel per dp (soft enough to look the same) for both screens and every glass card together. The tint in the middle of its glass (`Glass.READ`) is chosen so text and quiet text
keep 4.5 : 1 over the brightest point the moving field reaches under a card, with the brightest line under every word, on a Thor's two screens, a
phone held upright and a tablet (`peanuts/tests/test_themes.py`).

## Custom

Custom is the player's own theme: a picture or a colour as the background (dimmed at least as far as quiet text needs), a ground, an accent, and its
parts. Its settings are on a page of their own: choosing Custom on the Theme page opens it, and so does choosing Custom again while it is in use.

- **Panels**: Solid, Frosted or Glass. Frosted and Glass also round the buttons into capsules and move with the spring; Glass shows the player's
  background through the panels (as the Glass switch does).
- **Corners**: Standard, Round or Square.
- **Controller focus**: Frame or Gliding ring.

**Export** (on Custom's page) writes one small file (`custom.json` and the picture) through Android's file picker; **Import** reads one back. Its parts are in the file
from version 2 on. A version 1 file imports with the parts as built; a file with a value the app does not know is refused.

## Adding a theme

1. A `PeanutsColors.<Name>` style that sets all 15 colours, readable on its ground and its cards (`test_themes.py` checks 4.5 : 1 for text).
2. Its key in `Themes` (`ALL`, `name`, `line`, `style`) and its mark `pn_icon_<key>.xml`.
3. Its background in `Backdrop.paint` (and in `Backdrop.moves` when it moves; it stands still under reduced motion), its ring in `ThemeRing`.
4. Whether glass can bend its background (`Themes.bends`), and its parts if it has its own: a `ThemeParts.Look` returned from `ThemeParts.lookOf`,
   and the platform widget style it wants from `partsStyle`.
