# The Legend of Zelda: Echoes of Wisdom (`01008CF01BAAC000`)

Update 1.1.0 (v196608) over the base game, SDK 20.5.1, NintendoWare G3d / Ui2d / Vfx / Atk / Font on NVN. Modules `main`, `subsdk0` (GLSLC), `subsdk1` (NintendoSDK_movie) and `sdk`.

## Status

Playable on the Mac: title movie and logo, file selection, the opening autosave and its reload, and Link's opening Suthorn Ruins corridor through the raised door, rubble jump and upper hall. Movement, jumping, sword input and the right-stick camera work. Both Mac and iOS shader builds produce all 9,858 libraries with no unresolved bindings. An unsigned IPA was built (about 7.8 GB); iOS gameplay remains untested.

## What it needs

| Setting | Where | Why |
|---|---|---|
| 4 GB address space, 256 MB alias and stack regions, `app_pool 0xCD500000` | [`game.tsv`](game.tsv) | NPDM declares no system resource; the game sets a 3.11 GB heap inside the 3.25 GB heap region |
| `mem_used 0x6400000` | `game.tsv` | the rewritten modules need 100 MB, exceeding the default 64 MB |
| `sys_resource 0` | `game.tsv` | NPDM META +0x14 is zero: virtual address memory is disabled |
| `pad_layout full` | `game.tsv` | the right stick rotates the camera |
| `depth_mode zero` | `game.tsv` | the game selects near-zero depth; offline pipeline bases must use the same vertex entry |
| `fps_target 60` <!-- PEANUTS --> | `game.tsv` | the game's frame governor (static manager `main+0x34bd4b0`, enable byte `+0x3e4`) drops to 30 fps after one frame over 1/60 s and, measuring wall time at interval 2, never returns; the host turns it off at 60 or holds it at 30 (`hle_fpslock.c`, the "Grezzo frame governor enable" row) |

No game-specific rewriter cuts, SDK cuts or host branches are needed for the tested route. Only update 1.1.0 is registered; the base build has not been brought up.

## Rendering and shaders

**Playable on Windows ARM64 (1.1.0).** Tested on Adreno 8cx Gen 3. A fresh save ran the opening, reached Suthorn Ruins, accepted movement, jump and sword inputs, and wrote File 1's autosave. A second launch played the title movie, displayed the save and its thumbnail, and reloaded it into controllable gameplay. The tested save showed a 1970 timestamp in the menu. The Windows importer rewrites all four modules and translates 9,858 base SPIR-V modules to DXIL. The first area was tested; later areas remain unverified.

A Windows handheld reload with the corrected VI crop showed the scene and HUD across the 1280×720 window client. During gameplay, the game's WASAPI session reported a peak of 0.211 and nonzero output in 200 out of 200 samples at unity session volume.

- **Resolved: the Mac app had no shader-pair tables** ([Shader-pair tables in a Mac app](../../../docs/reference/shaders.md#shader-pair-tables-in-a-mac-app)), so the host skipped the pipeline prebuild although all 9,858 shader libraries were built. The first app had a 308.4 ms frame, 283.5 ms of it pipeline acquisition and 5.9 ms GPU work. With the tables an offline prebuild built all 7,495 bases with no failure. A player first reported audio over half a second ahead of the picture and drops to about 50 fps; after repacking, completing the prebuild and restarting the same opening, audio in sync or only slightly off and no stutter seen. This is playtest feedback, not a controlled cold-cache A/B (the learned pipeline list and the restart changed too), so neither a general synchronization fix nor hitch-free later play is established. Found by [PR #260](https://github.com/seedds/nxnative/pull/260).
- **Resolved: the bundled pipeline archive was built for the wrong depth mode** ([GitHub issue #758](https://github.com/seedds/nxnative/issues/758)). The missing `depth_mode` defaulted to `gl`, despite the near-zero NVN calls recorded below. The profile now declares `zero`; the [general mismatch check](../../../docs/reference/shaders.md#offline-pipeline-archive-and-profile-depth-disagree) compares the profile with runtime observations. The reporter verified rejection before the correction and acceptance of all 16 probed bases after rebuilding the archive. Their 150-second opening run did not cover the castle, so its improved fps samples do not establish castle or later-scene performance.
- **Archive validation (Mac):** both depth modes built all 7,495 bases. The same cached `157e1b96c8da` shaders and matching host revision `f8389959` rejected the GL archive and accepted the corrected archive (16/16 probes). This isolates archive selection on the opening route, rather than validating the latest chain or castle performance; reruns can reuse device caches, so their fps is not a cold-cache comparison. The scripts, archive-build logs, route logs, screenshots and `summary.json` are in `01008CF01BAAC000-work/issue758/` beside the NSPs. This key does not change the shader-library input digest: rebuild the archive and repack the app.
- **Open: short dips below 50 fps on entering the castle or changing scenes** (a later playtest, not sustained slow movement). A nearby foreground frame took 212.0 ms (189.7 ms submit/present, 7.1 ms GPU) with six new pipelines, 46 new shader libraries, 134.3 ms of pipeline and library acquisition and 34.0 MB of first texture uploads (6.7 ms); 145 hybrid draws, so the prebuilt stand-ins were in use. This does not isolate compiler CPU time, and other long transition frames had little or no pipeline work. Castle-entry timing with the corrected archive remains unvalidated: no castle save or repeatable input route was available for issue #758. Background-window timing is excluded.
- **Current:** lower-left window origin and near-zero depth, both selected from the game's NVN calls. The existing host handling used by [Link's Awakening](../01006BB00C6F0000/README.md#rendering) applies.
- **Resolved: a false red cube/2D warning at the first raised-door transition.** The particle fragment shader `aca252efc381a89d` (`region_common/effect/Common.ptcl`, BNSH at `0x59bc000`, variation 3868) chooses reflection cube slot 14 only when the first integer in uniform slot 13 is positive; otherwise it samples cube slot 13. The captured failing draw has that integer equal to zero and a valid 64×64 cube in slot 13. Slot 14 retains a 1408×792 2D depth-stencil texture (ID 272), so it is unused by this draw. The NVN descriptor itself is 2D: no cube view was lost. The existing zero-cube binding is valid; reporting the binding as a rendering error was wrong. Its [general handling](../../../docs/reference/rendering.md#a-2d-texture-in-a-cube-slot-binds-the-zero-cube) now reports an informational fallback. The particle shader and rendered output require no workaround.
- **Warning validation:** the isolated replay first reproduced the red line in 52.6 s; tracing captured the conditional input and selector. After the fix, the same fallback and the following room render without red lines (63.3 s through frame 3600). The GPU regression has 42 checks under Metal API validation: all pass, versus six false diagnostic failures before the fix. Reproduction scripts, isolated saves, logs and the room screenshot remain under the game's work folder in `cube-repro/`. The unsigned IPA was rebuilt with the fix.
- 9,858 unique shaders: 5,268 vertex, 4,553 pixel and 37 compute; 7,495 variation pairs. The split finds 9,818 in RomFS containers and 40 in `main`. No unbuilt shader and no undecoded binding in the full Mac build.
- **Current:** 281 prewarm entries in [`pso_manifest.tsv`](pso_manifest.tsv), recorded through the title, menus, save reload and opening corridor. The final Mac check loaded 144 shaders, 129 render pipelines and eight compute pipelines in 0.37 s of background work, with no unmatched shader keys.
- Files: models and maps in `region_common/actor` and `region_common/map`, shared BNTX textures in `region_common/sharedtexture`, 96 `.bfsha` archives under `region_common/shader`, six `.ptcl` effect files, and SARC `.arc` UI archives. Nineteen WebM movies; NintendoWare sound in `region_common/audio/edward.bfsar` and `.bfstm` streams.

## Audio and memory

<!-- PEANUTS: Android shared-font report, investigated 2026-11-13. -->
- **Open: startup crash without firmware fonts (Android).** A Peanuts test build `4319fcf` on an AYN Thor with Turnip 26.0.0 R8 loads all 9,858 shaders, falls back to Android's `RobotoStatic-Regular.ttf` (305,656 bytes), and crashes at `main+0x8b37c`, address `0x38`, with a null pointer and `0x25a1` in the registers. The same-sized font read from a Thor loads in FreeType but has no U+25A1 (white square); the owner's firmware standard and extended fonts both have that glyph. This supports a missing fallback glyph as the cause, but a controlled boot with and without firmware fonts remains untested. The host already contains the `ScalableFontEngine::LoadFont` BFTTF-to-TTF correction, so the crash address alone does not establish a regression in that correction. Configure the owner's firmware fonts through Settings before retesting; no additional host workaround is justified yet.

- **Current:** the SDK audio renderer runs at 48 kHz, 240 samples per frame, 96 voices and a six-input DeviceSink. The Mac callback reports non-silent output and no underruns in the tested route.
- The first dungeon corridor settles around 1.7–1.8 GB resident with 1.3 GB allocated by Metal. Level transitions change the footprint; the seven-minute repeat ends at 1,831 MB resident / 1,261 MB Metal, with a stable 490-pool count and no continuing growth in the stationary corridor windows.
- The corridor runs at the game's 60 fps when the Mac window is presenting. Missing shader-pair tables and an archive built for the wrong depth caused first-use pipeline hitches (see [Rendering and shaders](#rendering-and-shaders)). Window-inactive timing is not a gameplay frame-rate measurement.
- **Validation:** four-minute and seven-minute repeats through the opening corridor, followed by an 85-second run of the finalized profile with prewarming enabled. The final run has no red line. Timed runs end deliberately with SIGALRM (`CRASH sig=14`), rather than a game crash. The unsigned IPA's ZIP CRC check passed; it contains all 9,858 base shader libraries and no signing entries.

<!-- PEANUTS begin: picture shapes -->
## Picture shapes (Android)

**Untested.** Game settings › Display offers **Fill the screen** on 1.1.0 through 2 `aspect_plan` rows that nobody has seen on a device (the game is not in `peanuts/aspect-tested.tsv`, and the Fill choice says so). They are every place this build's main has the packed 1920x1080 sizes in code and the 16/9 float words, from a scan of the code on 2026-11-21 with each expected word read on the pack; no community patch stands behind them. With Fill the 3D view may follow the screen, the HUD and menus may not, or the game may draw wrongly or not start. Fit and Stretch are unchanged. Open: every screen, at any shape.

<!-- PEANUTS end -->

## Mac routes

The development build is `01008CF01BAAC000_build/` beside the NSPs, with runs and diagnostic saves in `01008CF01BAAC000-work/run/`. Set `DM_ROMFS` to the build's `extract/v196608/RomFS`, `DM_MSL_DIR` to `shader/cache`, and `DM_NVN_SHMAP` to this profile's `shader_map.tsv`.

- A fresh save starts the opening prologue and creates File 1's Suthorn Ruins autosave. Subsequent starts show the title.
- From that save, `DM_KEYS="f600:L+R~0.5,f720:A,f840:A,f960:Up,f1080:A"` selects File 1, the autosave, then Yes (the confirmation initially selects No).
- In the opening corridor, `LUp~5` reaches the first raised door platform; `LUp+B~1.2` jumps onto it and triggers the opening. In the next room, jump over the low rubble with B, then walk up the stairs. The right stick rotates the view; Y swings the sword.
- `DM_CTL=<file>` accepts live inputs and `shot <absolute PNG path>` as described in [debugging](../../../docs/agents/05-debugging.md#scripted-input-and-thread-scheduling).

## Open

- Later gameplay and iOS runtime validation remain open.

## Found on this game

- Save-slot deletion and returning to the title screen exercise [Windows save directory cleanup](../../../docs/reference/services.md#cleaning-a-save-directory-on-windows) and [the applet's idle policy](../../../docs/reference/services.md#applet-idle-time-detection-on-windows).
- The 1.1.0 main module imports directory iteration, Npad swapping, and the controller applet. [Windows save directory enumeration](../../../docs/reference/services.md#directory-enumeration-and-entry-changes-in-windows-saves) and [Windows controller assignment and controller support](../../../docs/reference/services.md#windows-controller-assignment-and-controller-support).
- The SDK's startup trace requests [APM](../../../docs/reference/services.md#application-performance-sessions-on-windows) and [PCTL](../../../docs/reference/services.md#offline-application-pctl-sessions-on-windows) directly.
- Deleting a slot invokes `IFileSystem::Commit` after cleaning the directory. [Recoverable save commits on Windows](../../../docs/reference/services.md#recoverable-save-commits-on-windows).
- The game also has a call to the direct PCM SDK interface. [Direct PCM output on Windows](../../../docs/reference/audio.md#direct-pcm-output-on-windows).
- The main module imports the Amiibo service family. [Optional virtual Amiibo on Windows](../../../docs/reference/services.md#optional-virtual-amiibo-on-windows).
- Windows SDK 20.5.1 reads the Joy-Con orientation from HID shared memory and requests dual assignment. [Windows Npad hold orientation and dual assignment](../../../docs/reference/services.md#windows-npad-hold-orientation-and-dual-assignment).
- Windows display setup uses `nn::vi::SetLayerCrop` before the first frame. [VI layer crop on Windows](../../../docs/reference/services.md#vi-layer-crop-on-windows).
- The Windows CPU audio renderer uses the Span generator with an SDK 20 command header. [SDK 20 Span commands keep the audio header magic on Windows](../../../docs/reference/audio.md#sdk-20-span-commands-keep-the-audio-header-magic-on-windows).
- The first NVN submission clears a packed-float image before binding it. [A guest clears a texture before binding draw attachments on Windows](../../../docs/reference/rendering.md#a-guest-clears-a-texture-before-binding-draw-attachments-on-windows).
- The scene copies a packed-float image into an sRGB scanout texture. [An NVN image copy scales into the Windows swap chain](../../../docs/reference/rendering.md#an-nvn-image-copy-scales-into-the-windows-swap-chain).
- Initialization binds writable image slots from `main+0x27d080c` and queries an aliased texture's dimensions. One of the two compute shaders writes six image subresources. [Writable NVN images in Windows compute dispatches](../../../docs/reference/rendering.md#writable-nvn-images-in-windows-compute-dispatches).
- It samples one layer as 2D and six aligned array layers as a cube. [NVN array slice and cube views on Windows](../../../docs/reference/rendering.md#nvn-array-slice-and-cube-views-on-windows).
- The render queue copies a whole D24S8 image and scales a depth attachment. [Depth and stencil image copies on Windows](../../../docs/reference/rendering.md#depth-and-stencil-image-copies-on-windows).
- The two-sided stencil pass uses different references, with an unconditional test and no replace on the back face. [Compatible front and back stencil references on Windows](../../../docs/reference/rendering.md#compatible-front-and-back-stencil-references-on-windows).
- The autosave copies a texture to a buffer from `main+0x3270d8`. Restarting with that save calls the inverse transfer from `main+0x326ee8`. [NVN texture and guest buffer transfers on Windows](../../../docs/reference/rendering.md#nvn-texture-and-guest-buffer-transfers-on-windows).
- The game samples packed RGB565 textures, including its heart masks. [NVN RGB565 sampling on Windows](../../../docs/reference/rendering.md#nvn-rgb565-sampling-on-windows).
- The saved-game title's movie thread calls the SDK's `WaitAny` from `main+0x18900e4`. [Empty wait sets and cancellation on Windows](../../../docs/reference/threads.md#empty-wait-sets-and-cancellation-on-windows).
- The saved-game title decodes `rd000_Title.webm` as VP9 into a 1920×1080 NVN texture. [Windows playback of VP8, VP9 and Vorbis](../../../docs/reference/movies.md#windows-playback-of-vp8-vp9-and-vorbis).
- The save menu's `Keep.arc` UI shaders use alpha testing. [NVN alpha test in DXIL on Windows](../../../docs/reference/rendering.md#nvn-alpha-test-in-dxil-on-windows).
- **The stick stopped on the load screen:** [The built-in controller's stick stops after the game disconnects its npads](../../../docs/reference/services.md#the-built-in-controllers-stick-stops-after-the-game-disconnects-its-npads). <!-- PEANUTS(upstream-candidate): #872 -->
- **Mac app pair tables:** [Shader-pair tables in a Mac app](../../../docs/reference/shaders.md#shader-pair-tables-in-a-mac-app).
- **An archive built for the profile's default GL depth was rejected at runtime:** [Offline pipeline archive and profile depth disagree](../../../docs/reference/shaders.md#offline-pipeline-archive-and-profile-depth-disagree).
- **Unused conditional cube inputs are not rendering errors:** [A 2D texture in a cube slot binds the zero cube](../../../docs/reference/rendering.md#a-2d-texture-in-a-cube-slot-binds-the-zero-cube).
- **A stale `DM_ROMFS` crashed the game 0.3 s after `nnMain`:** [A stale `DM_ROMFS` path crashes the game soon after `nnMain`](../../../docs/reference/packing.md#a-stale-dm_romfs-path-crashes-the-game-soon-after-nnmain).

- <!-- PEANUTS --> The [targeted shader split](../../../android/SHADERS.md#targeted-split) uses [154 observed RomFS files](shader_files.tsv) out of 10,965 on 1.1.0. A full split took 6.9 s and the targeted one 2.3 s on a PC; the targeted tables match the full scan's and the profile's byte for byte.

## Windows service audit

The 1.1.0 SDK reaches the application APM and PCTL services during startup. The tested paths cover the title, loading gameplay, returning to the title, reloading, and deleting a slot on a save copy. The main module's imports also expose paths that this run did not exercise.

| Status | Path | Evidence and remaining work |
| --- | --- | --- |
| Tested | Save filesystem and applet idle policy | The title return and save-slot deletion called the commands in the entries above. ARM64 self-test also exercises directory enumeration, entry changes and space queries. |
| Tested by self-test | Controller assignments and support | The game imports both APIs. Windows uses the currently connected controllers. Android's interactive join screen has no Windows counterpart. |
| Tested | Save commit durability | Windows publishes a staged save on commit and recovers interrupted publication on the next mount. The self-test covers recovery and the game commits the cleared test save. |
| Tested by self-test | Direct PCM output | Windows plays PCM and releases buffers through the separate SDK AudioOut path. The tested gameplay opened `audren:u`. |
| Tested by self-test | Amiibo | Windows can queue a descriptor on the shared virtual reader. The self-test exercises synthetic tag detection. The game menu and a real tag have not been exercised with this path. |

## Engine frame-limit row (`fps_lock`)

`fps_lock 9f221e1afa65ba5443e955158ab97da8 extra_vsyncs_u8 @0x34bd894` (1.1.0, v196608; until 2026-12 a row of `hle_fpslock.c`'s `k_locks`): Grezzo's frame governor, rewritten
since Link's Awakening (no least / most bytes: the clamp pattern is not in this main). The game manager is a static object at `main+0x34bd4b0` (bss; made at `main+0x33b1e4`, handed to its
per-frame task object {vtable `main+0x3085020`, manager} at `main+0x3432d4`); its frame task `main+0x345da0` (vtable +0x78; the governor from `+0x346b8c`) takes this frame's cost as the
larger of the CPU time since the last frame less the acquire wait (manager `+0x3a8`, `main+0x3472d0`) and the GPU time (`[gfx+0xbd88]` ns, gfx = `[[main+0x34cadd0]+8]`), and runs a
two-state machine: mode `+0x3b0` (0 = 60, 1 = 30), one frame at or over 1/60 s (`+0x3e5`, the "last frame slow" byte, or the `+0x3e0` count reaching 1) enters mode 1 for a hold of 12
frames (`+0x3d8`), renewed while any held frame ran slow (`+0x3dc`, never cleared here), and the present interval request `[gfx+0xbcc8]` gets (int)(60 / rate + 0.5): 2 at the entry
(`main+0x346d38`), 1 on the way back (`main+0x346e00`), applied by the presenter `main+0x3610c4` (nvnWindowSetPresentInterval through `main+0x32ca34`). The byte before all that, `+0x3e4`,
is the governor's enable: the scene code sets it 1 entering play (`main+0x1685dc8`) and 0 leaving (`main+0x167bc0c`, `main+0x168a760`); with it 0 the task's other branch (`main+0x346d50`)
writes interval 1 and clears the mode and counts. So the row's two bytes are `+0x3e4` enable and `+0x3e5` last-frame-slow: cap 60 writes 0, 0 (governor off: the game itself asks for
interval 1 every frame, as in menus), 30 writes 1, 1 (governor on and "slow": mode 1, interval 2, held). Re-asserted at every present because the scene code sets the enable again. On the
Thor the game saw 1.3 ms of CPU and 4.4 ms of GPU yet sat at 30: a frame once over 1/60 s puts it there, and at interval 2 every frame measures over 1/60 s, so the hold renews itself for
good. Found 2026-11-12 from main 9f221e1a.
