<!-- PEANUTS begin: Android bring-up profile. -->
# DRAGON BALL FIGHTERZ

## Status

On the release list from 0.1.10 (`peanuts/release-titles.txt`, so in the default APK), with no readiness row. <!-- PEANUTS: on the 0.1.10 release list -->

Playable offline on Android via the title screen's **Play offline** option. Title, opening movie, Offline Lobby, Training, and 1v1 Local Battle run at 60 FPS with no missing shaders or failed pipelines on Xiaomi POCO F7 (Snapdragon 8s Gen 4 / Adreno 825) with Mainline Turnip v32. Story Mode currently stalls on its "Now Loading" screen after the initial loading transition.

## Build and content

- Title `0100A250097F0000`, base version `1.0.0` (`v0`) only; later title updates are not yet profiled.
- Main `af996c8a822d1e8b902d91ed4019852d`, `subsdk0` (`NintendoSDK_movie`) `303578054faefc2198114b62e408c498`, `sdk` `e01ad5381c948c4ec3b0bb210b08d5c8`, Nintendo SDK 4, Unreal Engine 4.18 (Arc System Works RED) on NVN.
- `sys_resource = 0x0` and `mem_used = 0x8000000` accommodate the ~78 MB rewritten module and `.bss` footprint on a `0xCD500000` app pool. UE4 CPU-written textures: the profile set `tex_flush_upload` and `tex_dirty_upload` until 0.1.11; since then the replay's [texture follow](../../../peanuts-docs/reference/nvn-objects.md#cpu-written-textures-followed-for-every-game-texture-follow-android) takes them for every game on Android (not run on a phone since the rows went; the Metal host reads only the keys).
- `shader_split.py` extracts 10,679 shaders (7,858 pixel, 2,546 vertex, 272 compute, 3 geometry) and 2,546 vertex/pixel variation pairs from `RED/Content/Paks/pakchunk0-Switch.pak`.

## Device and drivers tested

- **Xiaomi POCO F7 (Snapdragon 8s Gen 4 / Adreno 825, 12 GB RAM) — Mainline Turnip v32 (`Mesa 26.3.0-devel`, `git-9c7e022677`):** Boots through the opening movie (`2,154` video frames decoded), Offline Lobby, and full 1v1 Local Battle / Training matches through KO and the victory results screen (`172` graphics + `6` compute pipelines built, `0` failed, `2,546` profile variation pairs prepared).
- **System driver:** Not tested.

## Network and offline behaviour

- **Offline play works without network connectivity:** The title menu offers a dedicated **Play offline** choice alongside **Play online** (an earlier draft noted offline mode as broken by mistake). Selecting **Play offline** enters the Offline Lobby directly without requiring Wi-Fi or online sign-in, giving access to Local Battle and Training.
- **Play online** requires Nintendo network services and is unsupported.

## Frame rate behaviour

- Runs at **59.9–60.1 FPS** (`16.6–16.7 ms` frame time, `6.1–7.3 ms` GPU busy) in menus, Offline Lobby, and 1v1 matches at the 60 FPS cap on POCO F7 with Mainline Turnip v32.

<!-- PEANUTS end -->

## Update 1.33 (v1703936) and picture shapes

From Banana Native (PR #651 there): update 1.33 played from a dump folder on a Retroid Pocket Nova, with every picture shape. The gates below are 1.33's; 1.0.0 keeps the 16:9 picture.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `masked_table` jump-table form | `dm/tools/patch_nso.py` | the jump table at main+0x252b78 checks its bound on a masked copy of the index and masks the index again from the source (`and w18,w8,#0xffff; cmp w18,#0x10; b.hi …; and x18,x8,#0xffff; ldrsw x18,[x14,x18,lsl #2]`): the solver kept the bound on `w18` only, so the re-masked `x18` read as 65,536 entries and the rewrite stopped |
| `mem_fileback off` | [`game.tsv`](game.tsv) | in battle the game makes and finalizes an 8 MiB shader-code pool every few seconds. File-backed, each placement read it back from flash (2,065 major faults, 10-34 ms frames) |
| `pool_giveback async` | [`game.tsv`](game.tsv) | each finalize gave the pool back on the render thread (8-19 ms, a dropped frame each time); a worker does it now (`vka_mem.c`) |
| Turnip | Settings › GPU driver | the stock driver: a GPU hang at the lobby's warp |

### Picture shapes

Game settings › Aspect ratio offers 21:9, 4:3, 10:9, 1:1 and Screen shape (`aspect` rows; [Aspect ratio without a variant](../README.md#aspect-ratio-without-a-variant)). The game renders at the chosen shape itself; nothing is stretched. `dm/host/android/dbfz_aspect.c`, [`patches.tsv`](patches.tsv), two observation gates on main 1.33:

- **Window** (`OBS_DBFZ_RES` at main+0x1e63a34, right after Unreal's `r.SetRes` sink parsed `<w>x<h>`): the width becomes the shape times the height. Docked at a taller shape the height is 1440 (1920x1440 at 4:3, downsampled to the screen, GPU 7-8 ms; `DM_DBFZ_HEIGHT=1080` keeps the game's); wider keeps 1080 (2520x1080 at 21:9, GPU about 7.3 ms). The render targets and the UMG anchors follow.
- **Cameras** (`OBS_DBFZ_RES | 1 << 8` at main+0x18c87e0, in `FMinimalViewInfo::CalculateProjectionMatrixGivenView` before it reads `bConstrainAspectRatio`): the letterbox is turned off.
  - **Taller:** MaintainXFOV, so the fighters keep their horizontal reach and the view shows more above and below.
  - **Wider:** the horizontal field of view widens by the shape's factor, so the fight keeps its 16:9 framing and more of the stage shows at the sides. Walls, stage limits and the camera's limits are the game's own.
  - **The view info:** it is a fresh copy for each projection; `DM_DBFZ_CAM_LOG` shows the game's own values every frame.
- **Character select:** its backdrop is a flat 16:9 card far behind the fighters, seen by a fixed camera (location 0 800 0, yaw -90, FOV 54).
  - **Without help:** another shape sees black past the card.
  - **The fix:** the camera dollies. It backs off along its axis (`FSceneViewProjectionData::ViewOrigin`, x3) and narrows its field of view by the same factor at the fighters' depth (680). The fighters then keep their size and place, while the card (depth 3650, measured from its width at three dolly distances) grows until it covers.
  - **Taller:** the fighters keep a 1.15 zoom against 16:9 (the team's third fighter just inside the window). What is still uncovered at the bottom is closed by the view info's off-centre projection offset (+0x550).
  - **Wider:** the fighters keep their 16:9 framing.
- **UI:** every screen is laid out on a fixed 3840x2160 frame in the middle of the window (a canvas slot anchored at the centre with that size), so another shape showed it as a 16:9 band: corner pieces away from the corners, dims and fades ending at the band, the dialogue box floating. Inside the frame the game's anchors are real (the Zeni counter top right, the help bar at the bottom), so the layout says where a piece belongs.
  - **The overlay:** the pack step re-anchors the game's own widget packages (`dm/tools/ue_ui_aspect.py`, game.tsv `ue_ui_layout`) into a patch pak, `zzBNUiShape_P.pak`, a RomFS overlay (`ue_ui/` in the pack) the launcher passes at any picture shape but 16:9. Unreal mounts every pak of the folder and a `_P` pak wins. 151 widget packages, about 1,600 slots; about 26 MB, 16 s on a PC.
  - **The rules:** frames are stretched over the window's height; each piece is anchored to the edge it touches at 16:9 (within a tenth), else to the near quarter's edge when it stays in that half, else to the middle. Pieces that belong together share one decision: lists and lines, grids and clusters of a size, pieces lying on a panel (a window's title). A frame-sized box set off from its frame (a slide's start, the title's bars) moves as one piece. 16:9 itself is unchanged.
  - **Both trees:** each class's own widget tree and its `WidgetArchetype`'s, the template the game instances at run time (editing only the first changed nothing).
  - **Scripts:** a script that places pieces by their slot positions keeps those pieces as they are (the functions that call a position call name them). The character select puts its cursors on the roster's icons from their positions in other widgets: it moves only whole frames, the cursors' frame with the icons' (`ue_ui_rigid`, `ue_ui_link`); re-anchoring the icons alone put the cursor beside them and nothing could be picked.
  - **Animations:** slides that animate a re-anchored slot's offsets get their keys mapped too, in the section and in the animation's precompiled evaluation template, which keeps its own copy of each curve.
  - **Pictures:** a frame-sized Image with a texture (the title's art, menu backgrounds) keeps its 16:9 size; the host's vertex hook (`vka_draw.c` `vka_vertex_hook`, Slate's 40-byte vertices) scales it about the window's centre until it covers (up to 1.1 times 16:9 tall and 1.35 times as wide: the Arcade map's field and grid). The game's own 2D layer (not Slate: the help bar, the loading icon it draws while a screen loads; 48-byte vertices) is laid out on 16:9 and drawn stretched to the window; the hook scales its draws back to 16:9 proportions. Its space is the window over 10 (192x144 at 1920x1440); taken from the widest draw seen, it grew for good once a piece slid in past the right edge in a long session, and from then on fades squeezed into partial black, the pause menu stayed stretched and help bars sat over the rows above them. Taller: draws whose boxes touch form a group (made from the previous frame: a menu stands still), and a group is scaled as one picture about its own centre, so a menu keeps its layout in its place (the battle's pause menu is a panel, its list's text, the highlight bar and the cursor's orb; scaled each about its own centre the bar left its row, and the list's text, one draw in one frame and pieces in the next, was stretched in one frame and scaled in the next: it trembled). The help bar (the band across the window behind the help line, its text, the button icons) is scaled about the 0.855 line the widgets above it are anchored on (`ue_ui_bottom_line`), so it keeps its 16:9 distances to them: the band left as drawn stood 4/3 as tall and lay over the character select roster's last row, and the results' Next sat on the dialogue line. A help line without a band (the battle's Attention dialog; the pause menu's text for the few frames its band has faded first) is taken by its place: centred, in the help bar's rows. A single draw over 0.3 of the height, a group over 0.7, a fade and a full-window quad are left as drawn, and so are thin strips across the window stacked against one another (a wipe). v64 anchored the layer's pieces at edges, which split lists and squeezed fades that then left gaps. Wider: each draw's width about the window's centre (the layer keeps its 16:9 band like the menus). The draw's vertices are not rewritten (the game writes its next frame's buffer before the GPU has read this one: rewritten button icons showed stretched every other frame and trembled); the hook asks `vka_draw.c` for that draw's viewport squeezed about the draw's centre (`vka_vp_adjust`).
  - **Only the vertical axis:** a wider window keeps the game's horizontal layout (menus in the middle 16:9, as the other wide games here; the battle HUD's own anchors reach the sides).
  - **Exceptions in the profile:** the help bar is drawn at 0.855 of the window's height at any shape, so pieces ending above it at 16:9 (the character select's roster) are anchored on that line (`ue_ui_bottom_line`); the Arcade course select's script puts its cursor on the list from top-left offsets, so its frame keeps its 16:9 layout against the window's top (`ue_ui_top`). The title's logo, its ink splash and the PRESS ANY BUTTON band with the copyright are placed by `ue_ui_zone` rows: the logo against the top so the game's Play online / offline menu (its own 2D layer, at the window's middle) clears it, the band and copyright on the help line so they keep their 16:9 place against the menu's help bar. Lists keep together: entries of one widget class and size under each other (the team list's rows, a bracket's names) are one group, a list of strips over the whole height keeps each strip's share, and copies of a frame set off a little (the battle's stacked info messages) move with the frame. A group spreading over most of the height around a piece at the frame's middle (READY / FIGHT) stays in the middle. The results' total score is a zero-sized point whose content sits in a frame-sized panel: the rules see only its point in the middle, so it is set at the top with the rest of the score column (`ue_ui_zone`). The loading icon (Now Loading) is a widget outside the UI folder, laid out by the rules as well (`ue_ui_also`): its centre is set at 1904 / 2160 of the height (`ue_ui_zone`), where the game draws its other loading icon, so both show in one place. Mode titles (Arcade Mode, Story Mode) are laid out from the centre of a whole frame and are given the whole window wherever they are set.
  - **Stale overlays:** `ue_ui_aspect.tsv` holds a stamp of the tool and the profile's `ue_ui` rows; the launcher's pack check asks for a Prepare when it differs (`PackCheck.uiStamp`).
- **Switches:** `DM_DBFZ_ASPECT=<w>:<h>` forces a shape; `DM_DBFZ_AXIS` picks another axis constraint; `DM_DBFZ_UI=0` (live) leaves the 16:9 pictures as they are; `DM_DBFZ_UI_LOG=<n>` logs element boxes; `DM_DBFZ_COVER`, `DM_DBFZ_CS_D1`, `DM_DBFZ_CS_D2`, `DM_DBFZ_CS_BACK` and `DM_DBFZ_CS_SHIFT` tune the character select's camera ([env_switches.tsv](../../../peanuts-docs/reference/env_switches.tsv)).

### Frame rate

60 fps in battle on Turnip V39 (59.9 presented, GPU 7-8 ms at 1920x1440).
- **Battle:** with the two memory keys above, about 3 frames drop in two minutes of battle. They fall on a super's start, a KO's next fighter and the round's end, never in neutral play (matched frame by frame against a screen recording). They come from the game making about 19 effect render targets at once, 20-45 ms on the replay thread.
- **Menus and loads:** longer pauses there, while the game loads data.
- **Tried, no change:** a larger texture streaming pool (`r.Streaming.PoolSize` through a RomFS overlay of `UE4CommandLine.txt`).

### Found on this game

- **A fixed 16:9 design frame is data, not code.** Unreal lays UMG out by its anchors; a game that sets its screens on a fixed 3840x2160 canvas gets any shape from its own packages re-anchored, with no guessing per drawn element. Edit the `WidgetArchetype` tree too, and leave alone what a script places by position.
- **Unreal's character select backdrop is a 3D card, not UI.** Widening it needs the camera, not the UI hook. A dolly with a matching field of view keeps the foreground and grows the background.
- **Unreal 4.19's `r.SetRes` sink** is a reliable place to make the whole game render at another shape. Window, targets and UMG anchors all come from `GSystemResolution`.

### Open

- **The stock Qualcomm driver:** the GPU hang at the lobby's warp is not traced.
- **Not checked:** online modes, story mode, arcade.
