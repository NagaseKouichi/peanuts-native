# The Legend of Zelda: Tears of the Kingdom (`0100F2C0115B6000`)

Update 1.4.3 (v720896) over the base game, SDK 20.5.22. Nintendo EPD's engine (sead / agl / gsys, NintendoWare G3d2 / Ui2d / Vfx2, Havok) on NVN. Modules `main`, `subsdk0` (the movie library) and `sdk`; `subsdk0` and `sdk` are the same builds as Breath of the Wild 1.9.0's ([01007EF00011E000](../01007EF00011E000/README.md)). Plays on the iPhone; 60 fps (30 on the Switch) through the host's frame step.

## What it needs

| Setting | Where | Why |
|---|---|---|
| Frame step, `fps_target 60` | [`patches.tsv`](patches.tsv) `FRAME_STEP`, [`game.tsv`](game.tsv) | 60 fps at normal speed; see [Frame rate](#frame-rate) |
| Node area cut 1 GB → 62 MB | `dm/tools/sdk_patches.py` SDK-wide rules, `sdk` build `574284b4…` | the resource heaps ran out of alias region (issue #70); see [Memory](#memory) |
| 5 GB guest layout: `mem_reserve 0x140000000`, `mem_alias 0x98000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | 256 MB in front + 2.375 GB alias + 256 MB stack + 2.125 GB heap region. 5 GB is the total proven on a phone (one reservation of at most 6 GB without the extended virtual addressing entitlement) |
| `render_cond` (host default) | none | the 3D scene was black: the game skips clears with conditional rendering |
| `tex_flush_upload on` | `game.tsv` | streamed textures are written by the CPU into pool memory in GPU layout and published with `nvnMemoryPoolFlushMappedRange` |
| `tex_dirty_upload on` | `game.tsv` | textures filled from the CPU with no flush at all (the magenta cave, the unlit stone blocks). On Android both keys stay with [texture follow](../../../peanuts-docs/reference/nvn-objects.md#cpu-written-textures-followed-for-every-game-texture-follow-android) on: the terrain tiles they track get the [block-linear write-back](../../../peanuts-docs/reference/nvn-objects.md#render-passes-into-textures-uploaded-from-their-storage) of their rendered mips, which the rule alone does not give (0.2.0 went without the rows: dark ground and black tiles, issues #2595 and #2556) |
| Integer output rows | [`shader_facts_manual.tsv`](shader_facts_manual.tsv) | no PC version, so the translator has no output types: agl's BC4 encoder and the Ultrahand mask (`e3fb0bb58a691e10`, R8Uint, from PR #11; the Mac route does not reach it) |
| `pad_layout full` | `game.tsv` | the 3D gamepad layout: the right stick turns the camera |

## Frame rate

- **Peanuts on Android, update 1.4.3:** The exact-build FPSLocker hooks use measured frame time throughout gameplay. The host paces presentation separately at the player's selected cap (20, 30, 40, 45, 60, 90, or 120 FPS). The default is 60 FPS. Game owned restores the original timing on restart. [FPSLocker Warehouse patch](https://github.com/masagrator/FPSLocker-Warehouse/blob/v4/SaltySD/plugins/FPSLocker/patches/0100F2C0115B6000/277178B7DBA1B6D4.yaml) <!-- PEANUTS -->
- **Current:** the game picks a present interval each frame (`main+0x2db174`: 2 = 30 fps, 3 under load) and steps its game time by 60 / fps (int fps at timing +0x50, read at `main+0x2daa54` and `main+0x3e562c`). Stubs in `patches.tsv` (sites from masagrator's FPSLocker config for this build) replace that logic with the host's frame step in whole vsyncs, as in Breath of the Wild: int fps = 60 / step, and the float fps at timing +0x24 the same. Prerendered movies hold 30, by the host's movie decoder since its own movie start and end stubs were removed ([Movies hold 30 fps under the frame step](../../../peanuts-docs/reference/frame-rate.md#movies-hold-30-fps-under-the-frame-step)). `DM_FPS_TARGET=30` saves power, `0` gives the game's own step back (every stub then runs the original instructions).
- **Current:** before the host has decided a step (the first frames), the stub steps by the measured frame time, capped at the target. Game time that ran ahead after a short frame is paid back by the next frames (the idea from OJZen/totk-mobile); frames longer than 1/15 s are not caught up.
- Measured on the Mac (M4 Pro): the opening cave holds 60 at 1.000 of real time; with 12 ms added to every frame it drops to 30 after three late frames and stays at 1.000.
- **Render scale:** `DM_RENDER_SCALE=0.5`–`1.0` multiplies the size of the 3D views (1600x896 docked) and fixes it there; the game's own dynamic resolution runs only at 1.0. The HUD keeps its resolution. The stub multiplies in the view size function (`main+0xd5c24`), unlike Breath of the Wild's, which sets the scale at the dynamic-resolution block.
- **Resolved:** the yield back-off used to start after 200 µs, which caught the main thread waiting for its workers on the frame's critical path: frames ran past 33 ms and the game dropped itself to 20 fps (9 times in 300 s on the Mac; on the iPhone the threads also stayed on efficiency cores). From 2 ms on it never backs off ([development.md, Power](../../../peanuts-docs/development/development.md#power)).
- The spin-wait rewrite finds 843 loops in `main`; 701 of them are one inlined atomic decrement (a compare-and-swap retried after another thread changed the count), which yields only on a second retry in a row.

## Memory

- **Current (issue #147): confirmed transient upload-memory bug on the Mac; iOS validation pending.** With update 1.4.3, the corrected issue #70 SDK module, shader chain `dec5ee141a9f` and 30 fps, walking from the Great Sky Island save produced 10.70 GiB peak footprint after about 474 s; a shorter repeat reached 12.81 GiB after about 150 s. Live staging peaked at 4.48 / 5.82 GiB and the open batch at 4.41 / 5.75 GiB, then memory fell back near 4 GiB. The shorter burst logged 3,084.2 MB of uploads in one frame. A temporary 50 ms sampler and the kernel footprint-peak ledger caught peaks missed by the periodic reports and the 8 GiB sampled watchdog. With [bounded batches and upload-completion retirement](../../../peanuts-docs/reference/memory.md#upload-staging-grows-within-one-rendering-submission), the 220 s shortened route with deferred encoding enabled peaked at 4.24 GiB footprint and 216 MiB live staging, without GPU errors. A 520 s replay of the original input timings peaked at 4.23 GiB / 200 MiB, but landed differently and reached Game Over earlier, so it is not an equivalent traversal comparison. These local results do not establish the cause of the reporter's full-device reboot or rule out longer-term cache growth; the requested save/route, full logs and Jetsam/panic reports are still needed for that comparison.
- The NPDM declares 24 MB of system resource, so `IsVirtualAddressMemoryEnabled` is true and the game's memory lives in the alias region. `nninitStartup` also calls `SetHeapSize(0x86000000)` (2.1 GB of the pool as its heap; a 2 GB heap region aborts there with 0xd401). What it can map is bounded by the pool less the heap (1.1 GB).
- **Resolved (issue #70):** the resource heaps are address regions in the alias region (2.375 GB here, 64 GB on the Switch). With the SDK's ~1 GB node area at its start, the alias region was used up to +2.25 GB at the first descent from the Great Sky Island with 1.00 GB mapped. The game then took a memory shortage: its frame check (`main+0x1fd32ec`) logs `MSF`, then `R` and `Rf` (reason bits of one resource heap's object), and plays the memory-shortage Blood Moon, which puts Link back at the start. With the node area cut to 62 MB (as Fire Emblem Engage's, Hollow Knight: Silksong's and other builds have it) the high-water mark is +1.75 GB, and no shortage came in 3.7 minutes on the island (it came within a minute in 7 of 8 runs without it).

## Rendering

Game-specific findings. The general host changes they led to are listed under [Found on this game](#found-on-this-game).

- **Resolved: the 3D scene was black.** The game wraps nearly every `ClearColor` / `ClearDepthStencil` in `SetRenderEnableConditional(RENDER_IF_NOT_EQUAL, rec)` … `SetRenderEnable(true)`, each clear followed by `ReportCounter(TIMESTAMP_TOP, rec)`. The CPU sets `rec` to 1 when a target needs a clear, and `rec + 16` is never written. A timestamp report puts 0 in the counter field, so after one clear the two counters are equal and later conditional clears of that target are skipped. The host ignored the condition, so every clear ran: the first tile-lighting round, the half-resolution scene depth the light volumes test against, and the light accumulation were all cleared before the composite read them. Fixed by `render_cond`. With it, the game's scissored colour clears (50×50 tiles of a 500×400 target, about five a frame) are all skipped.
- **Resolved: the cave was magenta.** The terrain samples two 121-layer ASTC 8×8 arrays (42 MB each), created on zeroed memory and filled from the CPU with no `nvnMemoryPoolFlushMappedRange` or `FlushTexels` (its cache maintenance runs natively). They stayed GPU-only with content 0, and Metal decodes an all-zero ASTC block as (1, 0, 1). Fixed by `tex_dirty_upload`.
- **Resolved: the stone blocks and steps of the opening cave got no torch light (Mac and iPhone).** Their fragment shader `54e8c08998050e79` takes its roughness from a 5120×5120 BC4 atlas (roughness = the square root of its red, packed into the upper six bits of blue in colour target 3, which the tile-light shaders read). The game fills 1024×1024 BC4 material textures on the CPU with no flush, reads them back with `nvnTextureReadTexels` on its own threads before any draw uses them, and copies the blocks into the atlas, which it fills after first binding it. `ReadTexels` returned the never-uploaded host texture (zeros). Found by running MacNativeGames' build on the same save (their atlas held data). Traced with `DM_NVN_TEXDUMP` (roughness bits in colour target 3), the shader's MSL, `DM_NVN_TEXRAW` on the atlas and `DM_NVN_TEXINFO`, then lldb reading the atlas in their process.
- **Resolved: draws into a 32×32×32 BC4 3D texture were lost.** agl's BC4 block encoder (`0544282c162305db`, the same shader Mario Wonder ships) encodes it one depth plane per pass through an `RGBA16UI` view. It draws through the compressed-target shadow (Breath of the Wild's), with its output declared `uint` in `shader_facts_manual.tsv`. A raw dump at frame 1500 of the new-game route: all 32 planes hold encoded blocks.
- **Resolved: a draw with no render target.** An agl fragment shader that only stores to a storage buffer draws one triangle into a 1×1 viewport with no target (it samples a 64×64 cube map; the game reads the buffer back). With the attachment-less pass, the cave's rock and stone blocks get ambient light they lacked, and Zelda's bloom halo in the descent cutscene is gone.
- **Resolved: meadows lost their grass and went dark within half a minute of loading (Mac).** The terrain tiles' normal maps (260×260 RG8, 9 levels) are drawn on the GPU into textures a flush had made CPU-written; the resource defragmentation (`main+0x5bc988`) then moved them with `memcpy`, whose source held zeros on the host, and a zero normal gives every grass blade length 0. Traced from the grass vertex shader (`d351876c331ebd20`, its blade length is scaled by the ground's flatness from slot 1, the tile's normal map), host logs of the tiles' creation call chains (drawn tiles from `main+0x6dc0f4`, never-drawn ones from the defragmentation through `main+0x5bcd78`) and Ghidra. See [Render passes into textures uploaded from their storage](../../../peanuts-docs/reference/nvn-objects.md#render-passes-into-textures-uploaded-from-their-storage).
- **Resolved on Android: terrain grass disappears after load.** On an AYN Thor (Turnip 27.0.0-R2), the same ledge save lost its foreground grass by 75 seconds with Android block-linear write-back disabled. With write-back enabled the grass stayed, and a tile bound to the grass vertex shader had 67,600 nonzero base-level texels versus zero with it disabled. The dark patch beside the rock was visible with the original material in both runs. The write-back takes the tiles `tex_flush_upload` and `tex_dirty_upload` track: with the rows gone (0.2.0, texture follow alone) the ground went dark and turned into black tiles again (issues #2595, #2556), and the rows came back. See [Render passes into textures uploaded from their storage](../../../peanuts-docs/reference/nvn-objects.md#render-passes-into-textures-uploaded-from-their-storage). <!-- PEANUTS -->
- **How the tile lighting was traced:** the G-buffer class byte selects per-class half-resolution passes through a depth buffer of class values (`gl_FragDepth = mix(0.5, 1, nibble-swapped class / 255)`, then full-screen or per-tile quads with depth `EQUAL`), so `DM_NVN_DEPTHOVR` (depth test forced to `ALWAYS`) with `HILITE` tells "rejected by depth" from "never rasterized".
- **Current (issue #183): the Depths' terrain stretched into huge walls and ceilings, and its rock smeared.** Two host causes are fixed. Two 320×320 RGB5A1 / RGB565 textures with `MINIMAL_LAYOUT` sit before mesh data in one resource and take 204,800 bytes each; the host laid them out in 245,760, and `WriteTexels` overwrote the mesh ([Minimal texture layouts](../../../peanuts-docs/reference/nvn-objects.md#minimal-texture-layouts)). Initial-fill RGB565-family textures were sampled with red and blue exchanged ([RGB565-family textures in Metal's channel order](../../../peanuts-docs/reference/rendering.md#rgb565-family-textures-in-metals-channel-order); the host now keeps these formats in Metal's order in every host texture, which also fixed buffer ↔ texture copies, `ReadTexels` and clears into packaged textures, checked by the tests only). AntonZubritski found both on an M1 with 1.2.1 (replaying the wrong writes reproduced all 373,957 changed bytes of the resource); Culacco checked the same two changes on an M4 with 1.4.3 on one Depths save at frame 1800: with the layout fix the stretched surface is gone, with both the rock has its detail. Here: the unit and Metal tests only, no Depths run and no iPhone. Still open in the Depths: black patches around vegetation (the reporters' early-fragment-test candidate), flowers that sink into the ground after a few seconds (their pool-invalidation readback candidate: 260×260 RG8 terrain normal maps; that shape also has `MINIMAL_LAYOUT` and was laid out 118 KB too large, so recheck it with this fix first), and five pixel shaders whose pipelines fail on 1.4.3 with float / integer colour outputs against `R8Uint` or float targets (mekongluca's log).
- **Current: Ultrahand and Recall highlight validation pending.** The [Depth16 load-clear correction](../../../peanuts-docs/reference/rendering.md#depth16-load-clears-match-fragment-writes), ported from MacNativeGames, addresses its reported tile grid. The depth conversion mismatch is reproduced in synthetic Mac GPU tests; this game's highlights and the iPhone have not been rechecked here.
- **Resolved in the host: packaged block dimensions and linear compressed storage sizing**, from the driver probes linked under [Found on this game](#found-on-this-game). CPU layout and CPU / GPU packaged 3D deswizzle tests cover the correction; no new gameplay validation of these cases or iPhone run here.
- **Resolved: grass flattened along Link's path and the meadow around him went bare as he walked (Mac).** The grass bend map, a 256×256 RG8 window that follows Link (0.5 = upright), is advanced each frame by `ff9def5b3c418851` (GrassShader BAHS), which samples the previous map with wrap 5 (clamp-to-border) and border colour (0.5, 0.5, 0.5, 0.5). Metal has no such border colour, and the host gave the sampler transparent black, so every row and column that scrolled in read "bent all the way". Fixed in the chain and host: [Border colours Metal has no sampler state for](../../../peanuts-docs/reference/rendering.md#border-colours-metal-has-no-sampler-state-for). Measured on the Mac (M5 Max, chain `44109fcd961e`, with the storage write-back of the terrain normal maps applied), from a copy of the player's meadow save outside the Lookout Landing palisade, by dumping the map (`DM_CTL` `texdump`) three times while Link walks (`LDown~6`): with the correction cut out of the same host, 29–64 % of the map's texels were more than 8 away from 128, 47–69 % in its 16-texel edge band; with it, 2.2–2.7 % (Link's own trail near the centre) and 0.4–0.9 % in the edge band. The grass stays upright along the walk.
- The game issues a depth clear scissored to 8×8 of a 64×64 target outside a pass, which the host still clears whole (`depth-stencil clear with a scissor or partial stencil mask, cleared whole`).
- About one draw per 8-bit index widening, up to a dozen widenings a frame on the title and load screens, no pass split (log line `8-bit index GPU expansion`).
- Its 14,766 vertex shaders have no transform feedback.
- Attachment loads and stores per frame on the Mac went from 1,100 to 700 MB once an inline uniform update inside a render pass stopped ending the pass ([development.md, Power](../../../peanuts-docs/development/development.md#power)).

## Command memory

- **Resolved (issue #61): `CRASH sig=10` in `mtl_exec` after minutes of play**, the fault address equal to `x19` and shaped like `0x1000000003`. The game gives each model's prerecorded lists fixed slots of the size a recording of that list measured (`GetCommandMemoryUsed`), slot k at base + size × k, and passes `AddCommandMemory` max(size, 512) (`main+0xbb120`); its memory callback is empty. A JUMP the host wrote after a 496-byte list reached 8 bytes into the next slot. The host now never writes past what `GetCommandMemoryUsed` reported (`OP_RESERVE`, [Prerecorded lists in slots of their measured size](../../../peanuts-docs/reference/nvn-objects.md#prerecorded-lists-in-slots-of-their-measured-size)).

## Services

- SDK 20 calls it needed (each aborted in `sm::Initialize` or read a null applet proxy, one per boot): `oe::GetPreviousProgramIndex`, the hardware Opus decoder's C interface, cache storage, `fs::IsSaveDataExisting` for another title (it asks for Breath of the Wild's save: none), `MountSaveDataReadOnly`, `time::ClockSnapshot::CreateWithStandardSystemClock` ([Applet resource user ID, launch parameters and VR mode](../../../peanuts-docs/reference/services.md#applet-resource-user-id-launch-parameters-and-vr-mode), [Hardware Opus decoders](../../../peanuts-docs/reference/audio.md#hardware-opus-decoders-built-on-the-sdks-software-decoders), [Cache storage and other titles' save data](../../../peanuts-docs/reference/services.md#cache-storage-and-other-titles-save-data), [Steady clock, clock snapshots and user clocks](../../../peanuts-docs/reference/services.md#steady-clock-clock-snapshots-and-user-clocks)).
- **Resolved: clock snapshot types** ([PR #385](https://github.com/seedds/nxnative/pull/385), static SDK check). SDK build `574284b40c06cf1821a44857939083bee5716820` passes type 1 for standard snapshots (`sdk+0x441890`) and 2 for adjustable snapshots (`sdk+0x441924`); both entries first read the time-service session through `sdk+0xb6b280`. The host now sets the standard type and takes over the adjustable entry as described in [Steady clock, clock snapshots and user clocks](../../../peanuts-docs/reference/services.md#steady-clock-clock-snapshots-and-user-clocks). This verifies the ABI; gameplay was not rerun for this check.
- `main` imports `nn::ro` (it loads NRO modules at run time).
- Focus handling mode 2 (focus notifications are sent).

## Files and shaders

- **Resolved in the shader builder (#283): BAHS pipeline interfaces.** The local 1.4.3 libraries reproduce all 11 reported pairs: four vertex shaders omit `locn1` or `locn6`, which their pixel partners read. Every failing pair is in the split's 4,159 BAHS pairs; none of the profile's 20,016 other pairs has a missing output. The shared fix makes padding read both tables; see [Pixel shader inputs the vertex shader does not write](../../../peanuts-docs/reference/shaders.md#pixel-shader-inputs-the-vertex-shader-does-not-write). Targeted validation: the affected vertex sources compile for Mac and iOS, and every affected pair builds into `g13s` and `g16s` Metal archives with both depth entry points. This uses Metal 32023.921; the original TotK sources reproduce the reported rejection on that toolchain too. Full Mac rebuild: 28,669 of 28,669 shaders successful, no binding or pulling-library failures, no regressions, and no interface mismatches across all 24,175 pairs. The Mac host also rebuilt with the regenerated uniform tables. The complete `g16s` archive also succeeds: all 24,153 eligible bases, 1,306 MiB, Metal 32023.921 (2,494 s in the compiler with other builds running). The compiler peaked around 36 GB; a late sample was releasing `AIRNTDispose` / `LLVMContext` contexts. No new gameplay or iPhone run.
- **Current: prewarm capture reported in [PR #261](https://github.com/seedds/nxnative/pull/261).** The seed in `pso_manifest.tsv` contains 1,537 shader, 2,512 render-pipeline and 43 compute-pipeline rows, recorded on an M2 iPad Pro with update 1.4.3 on 2026-10-25 over about 33 minutes: boot, title, a save load and overworld exploration. The author reports no pipeline compilations in the second session's long frames with this list. This covers the recorded route, not the whole game; no new gameplay or cold-install validation here. The capture is separate from the shared deswizzle and symbol-index optimizations.
- Most RomFS files are zstd with dictionaries (`*.zs`); the dictionaries are `Pack/ZsDic.pack.zs`, which is also the profile's `romfs_marker`.
- **Reported in [PR #369](https://github.com/seedds/nxnative/pull/369):** copying the 17 GB, 304,000-file RomFS folder with `devicectl` failed with `EMFILE`; synchronous deletion of a previous copy hit the iOS launch watchdog. Its author reports a 39 s image pack, about one minute to transfer, and gameplay on an iPhone. No new timing or gameplay check of this title is claimed here. The general image implementation and validation are described in [RomFS images](../../../peanuts-docs/reference/packing.md#romfs-folder-transfers-fail-or-leave-stale-game-files).
- Shaders: `Shader/*.bfsha.zs` (BNSH; `material.bfsha` holds most) and the layout shaders in `Shader/ApplicationPackage.Nin_NX_NVN.release.sarc.zs`.
- **Resolved in the host: duplicate pipeline keys from unused colour state.** MacNativeGames commit `f3e2f66`, reported in [PR #196](https://github.com/seedds/nxnative/pull/196), found 8,479 of 24,146 recorded render pipelines (35%) differed only in unused state. The general normalization and prewarm deduplication are ported; this is the source project's measurement, with no new gameplay or prewarm-count measurement on this game here.

<!-- PEANUTS begin: picture shapes -->
## Picture shapes (Android)

**Untested.** Game settings › Display offers **Fill the screen** on 1.4.3 through 3 `aspect_plan` rows that nobody has seen on a device (the game is not in `peanuts/aspect-tested.tsv`, and the Fill choice says so). They are every place this build's main has the packed 1920x1080 sizes in code and the 16/9 float words, from a scan of the code on 2026-11-21 with each expected word read on the pack; no community patch stands behind them. With Fill the 3D view may follow the screen, the HUD and menus may not, or the game may draw wrongly or not start. Fit and Stretch are unchanged. Open: every screen, at any shape.

<!-- PEANUTS end -->

## Mac routes

- **Layered-clear review, 2026-11-01 (#808): incomplete runtime validation.** All 28,669 shaders built without failures. The baseline cave route completed at 59.8 fps with no red diagnostics. The candidate stopped at frame 1,500 immediately after focus changed to 2 and notification 15 was consumed: its main thread waited in `h_oe_PopMsg`, with GPU fences submitted/completed both 1,502 and the present queue drained. This was a focus pause, not an outstanding GPU wait. The foreground-controlled repeat was stopped at the maintainer's request during pipeline preparation, so this game is not recorded as validated for the change.
- The issue #70 save: `DM_KEYS="20:A*6/4,f2480:LUp~5"` (title, load, jump, steer into the pond).
- The issue #147 short streaming route uses a fresh copy of the issue #70 save and its corrected SDK module: `DM_FPS_TARGET=30 DM_KEYS="20:A*6/4,f2480:LUp~9,f4000:LUp~20,f4700:LRight~5,f5000:LUp~20"`, run for at least 220 s. This is a fall/respawn stress route, ending at Game Over in both short comparison runs; it is not a long surviving traversal test. The movement timings are repeatable, but the upload burst varies with streaming and CPU/GPU timing, so the deterministic staging regression complements it.
- The in-cave autosave (`run/save`): keys `f2500:A,f2800:A,f3100:A,f3600:A`, shot at frame 4500. `DM_DETCLOCK` cannot be used: the game stops at frame 1 waiting for guest time.
- `regress.py capture` records frame 2400 of [`smoke.tsv`](smoke.tsv) (Link in the cave, after the banner) for `regress.py replay`: every replay equalled the live frame (noise 0, 2026-10-29, chain `a31235713eee`). Since the early fragment tests ([Open](#open)) its replays vary: the capture of 2026-10-30 (chain `f3ceca86cac5`) gives 7 digests in 8 replays, none the live frame's, 122 to 163 pixels off (largest byte difference 12).
- Grass (2026-10-28, a save in the meadow outside the Lookout Landing palisade, Mac M5 Max): with `DM_CTL`, `A` on the title once the 3D background shows, then `A` twice to load the newest save; shots 25 s and 70 s after loading, then a walk (`LUp~3`, `LRight~3`, … ). Before the fix the grass was gone and the ground dark by the second shot.

## Android bring-up

- **Current, update 1.4.3:** A PC-built NUP and Android pack booted on the AYN Thor with Turnip v26.2.0 R5. A fresh save reached the opening cave, accepted movement input, and wrote checkpoints. Five-second frame-rate samples in the opening varied between 29.9 and 59.9 fps after startup. A later test reached the Great Sky Island pond on the same driver. <!-- PEANUTS -->
- <!-- PEANUTS --> The [targeted shader split](../../../peanuts-docs/development/android/SHADERS.md#targeted-split) uses [1,596 observed RomFS paths](shader_files.tsv) out of 304,243 files on 1.4.3. On Thor, the saved list reproduced all 28,669 profile records and matched the shader package hashes from the wider archive scan.
- **Visibility counter:** Vulkan translation now handles the 64-lane shader `1eee2726aae7493e`. The rewriter folds both ballot words and both lane-ID reads into a singleton group so that each passing vertex adds to the counter once. The full build produced 28,669 shaders and 34,822 modules validated for Vulkan 1.3. The recovered shader was the only changed library entry. The PC and Thor translators produced identical outputs in a direct test. The opening-cave runtime log did not include this shader.
- <!-- PEANUTS --> **Resolved on Android (GitHub issue #316): Depths cave walls flickered on every driver**, stretched slabs and walls gone for single frames. The cave meshes (`cave_quadmesh`, vertex shader `31721b90fff926de`) pull their vertices from a storage buffer at the address in a 0x30-byte draw record the game writes with `nvnCommandBufferUpdateUniformBuffer` before each draw (`main+0x18c92e4`); after a render pass break the replay resolved that address from guest memory that did not hold the update yet: [Uniform words read at bind time after a pass break](../../../peanuts-docs/reference/rendering.md#uniform-words-read-at-bind-time-after-a-pass-break-android). On the AYN Thor (Turnip v26.2.0-R5) at the owner's Depths cave save, changes of the per-frame cave draw count fell from 906 to 11 in about 1,300 frames; `DM_VK_RD_GW=0` gives the read before.
- **Frame-rate tests:** The opening cave held about 20, 30, and 60 FPS at those caps on Turnip v26.2.0 R5. At the 120 FPS cap, Turnip Gen8 V39 reached about 118.5 FPS at the title screen and at a light cave angle. The cave movement sample ran around 101–108 FPS over five-second intervals. The elapsed simulation clock tracked wall time within 0.3% at all four caps. The tests used 50% 3D render scale and a copy of the opening cave save.

## Windows ARM64

**Load menu dates, 1.4.3.** Each slot stores a calendar in `caption.sav`.
Fixing the [user clock](../../../peanuts-docs/reference/services.md#windows-user-clock-and-save-dates)
only corrects future saves. For this main build, `windows_save_calendar`
lists the filename, byte size and offsets of the year, month, day, hour,
minute and second. When all six fields match midnight on 1 January 1970,
the host substitutes the file's local last-write time in the guest read
buffer. Copies that lost their modification times can show the copy date.

**Clouds below the ledge, 1.4.3.** Use a copy of the second save
at the ledge outside the cave. On AC power with Snapdragon 8cx
Gen 3 and system Adreno 30.0.3611.3300, use docked 720p, no
upscaler, LSFG 2× and a 120 Hz desktop. Tilting the camera down
changed the workload from about 706 draws to 6960. The earlier
manually positioned view averaged 4992 draws. Keep these views
separate from the measurements near the sword.

Alternate four schedules within the same stationary view in blocks
of 80 frames. Exclude the first two intervals of each 20-frame
window. On frames 3201–4480 the original schedule typically spent
six slots by draw 680, followed by a gap of about 30 ms before
the next list. With [long segment scheduling](../../../peanuts-docs/reference/rendering.md#windows-gpu-waits-between-early-command-lists)
the mean sum of GPU gaps fell from 33.954 to 8.072 ms. Mean host
frame time fell from 76.513 to 57.870 ms and P95 from 82.64 to
63.11 ms. A second comparison measured 76.816 to 58.684 ms
and P95 from 84.67 to 66.58 ms. All 16 blocks improved in each
run. These probes used GPU timestamps, input and binding samples,
and CPU hitch logging. A later first submission shortens the
measured GPU span, so the gap reduction overstates the frame gain.

At this angle the retained geometry page repeatedly filled. Reducing
the minimum watched range from 16 to 4 KiB filled the 64 MiB page
every frame and raised mean time from 58.458 to 63.330 ms. In a
separate capacity sweep, the 16 KiB threshold with 96 MiB retained
about 70 MiB of geometry. It reduced uploads of inputs at least
16 KiB from 15.13 to 0.89 MiB per frame and mean frame time from
58.875 to 57.843 ms.

Repeat without GPU timestamps, hitch logging or binding samples.
Use 16 blocks of four 40-frame windows over 3201–5760 and discard
the first three intervals of each window. Clear the input cache on
policy changes and use the same backing allocation for both capacities.

| Schedule and geometry policy | Draws/frame | Mean ms | P95 ms |
|---|---:|---:|---:|
| Original, 64 MiB | 6971 | 73.003 | 77.68 |
| Spread, 64 MiB | 6968 | 54.792 | 58.91 |
| Spread, keep a full page if at least half was used | 6970 | 54.005 | 57.15 |
| Spread, 96 MiB | 6969 | 53.604 | 56.27 |

At the same spread schedule, 96 MiB saved 1.188 ms over 64 MiB
(paired standard error 0.225 ms, all 16 blocks improved).

With the new schedule, compare graphics driver constants by stage,
storage ranges and base instance before constructing the block.
Try write tracking on packed vertex sources starting at 16 KiB
instead of 64 KiB. A changed source still requires byte comparison
and a mismatch invalidates its ticket. Alternate both switches over
24 blocks of four 20-frame windows from 3201 through 5120, excluding
the first two intervals per window. Invert both switches on the repeat.

| Extra CPU changes | Mean / P95 ms | Repeat mean / P95 ms |
|---|---:|---:|
| Neither | 54.430 / 58.11 | 53.889 / 56.63 |
| Driver constants | 54.046 / 57.24 | 53.646 / 56.20 |
| Packed vertices | 55.082 / 60.20 | 52.851 / 55.09 |
| Both | 53.684 / 58.91 | 52.263 / 54.49 |

The pair reduced the mean in 20 and 24 blocks respectively. The
first run had a higher P95. Neither change alone gave a consistent
large gain. A separate trial of skipping repeated viewport, raster,
pipeline and root bindings was inconclusive under memory pressure.
Leave those calls intact.

Integrated trace on main build `277178b7dba1b6d4949a84778d4abc58`
(pack metadata, matching the listed v720896 build). Only the test
input supplied a camera tilt at presents 3060–3120. The geometry
page grew once. Over 3361–4560 at 6961 draws per frame, recording
took 42.38 ms including 10.69 ms for reflected bindings and 7.21 ms
for vertices. GPU work took 39.27 ms with 5.91 ms of list gaps.
These overlap. Guest intervals had median 54.91 ms, P95 57.38 ms
and P99 65.19 ms, with 10 of 1200 exceeding 66.67 ms. Elapsed
game time was 66.17 s in 66.31 s of wall time. The host submitted
non-silent audio. These checks do not assess perceived audio quality.

With detailed timing disabled, the integrated run completed frames
3361–5760 without a crash in 126.10 s. The 20 windows of 120 real
frames ranged from 18.48 to 19.19 FPS. The total was 2400 real plus
2356 generated frames, or 19.03 real and 37.72 displayed FPS. The
windows ending at 4200 and 4320 generated 95 and 101 frames. This
was a separate run from the alternating schedule measurements.
The unmodified input build passed the pipeline history and GPU pixel
checks, including the 3000-draw sample counter and storage readback.

**Threaded recording at the same ledge.** Repeat the second-save
camera tilt on the same device and driver. Alternate policies every
20 frames from 3201 through 5120, excluding the first two intervals
after each switch. The first worker prototype drained the queue for
large vertex arrays and texture copies. At about 8350 waits per frame
it took 69.66–70.89 ms against 52.39 ms direct. Copying those arguments
into the queue cut waits to 65–84. In a shorter 17-block run through
4560, batches of 64, 192 and 512 commands took 51.03, 51.08 and
51.10 ms against 54.00 ms direct.

With compact command storage, the worker won all 24 blocks at
50.21 ms versus 53.87 ms (P95 53.53 versus 58.00 ms). Densely
remapping the input layout saved only another 0.14 ms despite
binding about 21k used slots out of 111k supplied per frame. Keep
the existing pipeline layout and cache signatures.

Separate probes found no repeatable gain from caching adjacent
descriptor tables. Roughly 6306 of 6654 sampler tables matched, but
only 462 of 6837 view tables did. With the worker, sampler reuse
alone took 50.17 ms against 49.78 ms. Allowing converted vertex
streams into the consecutive instance check still combined only
about two draws per frame after the other safety checks.

On present 3241 the three longest 1280×720 passes had 3296, 1971
and 693 draws and took 14.79, 11.69 and 5.62 ms including list gaps.
The corresponding durations at 3481 were 13.93, 11.58 and 5.31 ms.
In all nine samples from 3241 to 5161 at 240-frame intervals, the
four longest passes shared one color attachment with nine uses in
the frame. These timings do not identify a separate cloud surface
that could be scaled independently of the scene.
In 69 long segment samples, each had pending queries and five events,
which prevent deferring publication under the current fence rules.
With GPU timestamps on, three other six-split schedules took 53.30,
53.94 and 53.17 ms against 53.24 ms. The last reduced mean gaps
from 3.71 to 3.20 ms but improved only nine of 24 frame-time blocks.

With detailed timing disabled, alternate the integrated
[recording worker](../../../peanuts-docs/reference/rendering.md#windows-d3d12-recording-worker)
and direct recording in 48 pairs of 20-frame windows. Both averaged
6960 draws. Over 864 measured intervals per policy the worker improved
45 pairs, saving 2.683 ms on average (paired standard error 0.254 ms).
Mean time fell from 52.983 to 50.300 ms (18.87 to 19.88 real FPS).
P95 fell from 55.81 to 53.43 ms. P99 rose from 62.63 to 64.34 ms
and the count over 60 ms rose from ten to eleven.
Packing graphics root state and output state into two larger commands
also gave no gain. Directly comparing those groups individually and
together gave 50.31, 50.11 and 50.37 ms against 50.07 ms.

With the worker enabled continuously on eligible segments and timing
probes off, presents 3361–5760 ran for 120.47 s without a crash.
The host logged non-silent PCM. The 2400 real and 2379 generated
frames gave 19.92 real and 39.67 output FPS. Real rates across the
20 windows of 120 frames were 19.51–20.11 FPS. One window generated
99 frames. Only the test host supplied camera input. The normal input
build passed pipeline history, GPU pixels, sample counts and storage
checks with recording enabled and disabled.

**Recovery from a display stall near the sword, measured on 1.4.3.**
The docked scene rendered at 1920×1080. The 120 Hz desktop window
and LSFG 2x output measured 1463×914 in both the 512-page baseline
and the recovery tests. During a feedback experiment, the source
stayed at 30 FPS from at least present 2640 through 3960, then returned
to 42 FPS in the same view. The measured interval included the wait
for two refreshes per output.

In 16 windows of 120 frames starting at present 2641, force two
refreshes for the first 30 frames, observe the next 80 and reset
to one for the last ten. Alternate policies with ABBA BAAB BAAB ABBA
and repeat in reverse. The original path spent 520 and 584 of 640
observed source frames per run at interval two. Requiring spare time
before [waiting another refresh](../../../peanuts-docs/reference/frame-rate.md#lsfg-on-d3d12)
reduced these counts to four and two. The second run used the guest
interval guard and logged one requested 60 Hz tick throughout.
Source FPS during recovery went from 31.39 to 38.29 and from 30.68
to 39.70. These rates measure recovery after an induced delay only.
The two Present calls together took a median below 0.2 ms even
while the display paced the source at 30 FPS.

With the display and hidden-writer changes together, the timed build
completed 4560 presents. Frames 2641–4560 averaged 41.27 game FPS
and 82.54 output FPS. Mean P95 across 120-frame windows was 25.579 ms.
Game time advanced 46.5206 seconds in 46.5219 wall seconds. Independent
launches vary, so the recovery tests above isolate the pacing effect.

After moving query history cleanup to segment start, rebuild and turn
off extra timing. Frames 2641–6480 averaged 40.77 game FPS and 81.02
output FPS, counting 3790 intermediate frames for 3840 real ones.
Dynamic LSFG generated 115 and 75 frames in the first two windows,
then 120 in each of the other 30. The slowest 120-frame average was
38.09 game FPS. Both runs submitted non-silent audio and finished
without a crash. These are submission rates, not scanout measurements.

**Early submissions near the sword, measured on 1.4.3.** On the same
route and settings as the mapped storage test below, 202 of 1920 frames
had at least 1700 draws. In 79 of those frames the sixth submission came
at draw 432. Across the 300 shortest and 300 longest measured intervals
above the 24 ms hitch threshold, GPU gaps averaged 0.87 and 5.06 ms.
Compare zero through three additional submissions in 20-frame windows
over 2641–6480. Mean host intervals were 24.678, 24.479, 24.447 and
24.455 ms. Keep [two additional submissions](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows)
when the GPU runs ahead.

In a separate run alternate the original and revised paths in 20-frame
windows, reversing the order to balance the comparison. Exclude the first
interval of each window. Over 96 pairs the mean interval between returns
from the last LSFG present per game frame fell from 25.041 to 24.762 ms
(paired standard error 0.034 ms), P95 from 28.235 to 27.225 ms and P99
from 29.477 to 28.204 ms. Among pairs with at least 1700 draws on both
sides, all 90 improved. These intervals exclude intermediate generated
frames.

With hitch timing the integrated build completed 4560 presents with
non-silent audio. Frames 2641–4560 averaged 38.78 game FPS, with
49.5101 wall and 49.5003 game seconds. The mean of the 120-frame
P95 intervals fell from 31.896 ms in the earlier 512-page run to
28.234 ms. Average FPS did not improve across these independent runs.

**Feedback near the sword, open on 1.4.3.** After the submission change,
sample every seventh frame over 2641–4560. Each of 275 samples had 28
feedback intervals. Full-resolution groups starting with
`fcd1a8d9b3189c36` and `87a1c260dcb0a94e` accounted for 0.875 and
0.618 ms per sampled frame respectively. The six RGBA8 snapshots for
`16421f996aa14fab`, `5733c5bf03d78005` and `bead5adb8a9b7f3d`
accounted for another 1.153 ms. The intervals include transitions and
predication. They do not establish which pixels changed between reads.

**Feedback query lifetime near the sword, verified on 1.4.3.** Compare
one old snapshot with its current full-resolution source every seventh
frame, rotating the selected copy. At the second three-target refresh
for `fcd1a8d9b3189c36`, all 51 sampled images matched after 18 draws.
The preceding refresh had differences in all 51 comparisons. Keep the
[GPU visibility check](../../../peanuts-docs/reference/rendering.md#occluded-draws-still-copy-full-windows-feedback-textures)
for the current frame.

An initial test exited before the first measured interval with Horizon
Break 0xcc01. The same binary completed 6480 presents on retry. Over
2641–6480, alternating 20-frame windows and excluding each first
interval, keeping the query open increased feedback resolves from
1.567 to 2 per frame. The mean interval between final LSFG returns
fell from 24.445 to 24.358 ms (paired standard error 0.061 ms). With
the order reversed the counts were 1.612 and 2, the means 25.152 and
24.952 ms (standard error 0.048 ms) and P95 28.066 and 27.632 ms.

The integrated build completed 4560 presents without a crash. With
hitch timing, frames 2641–4560 averaged 38.43 game FPS. The mean
120-frame P95 was 31.569 ms. Game time advanced 49.9601 seconds in
49.9675 wall seconds with non-silent audio. This separate launch did
not show a sustained FPS gain over the 512-page build. The paired
tests above isolate the scheduling effect.

**GPU queue timing near the sword, measured on 1.4.3.** Timestamp
game segments and both LSFG lists on the same direct queue. Of 1919
intervals from frame 2641 with a following game timestamp, 155 had
timestamps inconsistent with queue order. Exclude those intervals.
On the remaining 1764, median time from game end to LSFG start was
0.786 ms, including the presentation blit. LSFG's first and second
lists took 1.488 and 0.122 ms, with 0.010 ms between them. Median
time from the second list to the next game start was 1.890 ms.
These are independent medians.

The 177 frames with at least 1700 draws averaged 3.051 ms between
game lists, compared with 1.387 ms across all retained frames.
In 37 heavy samples, CPU recording between draws 608 and 624 took
a median 1.621 ms. In a second run with 201 heavy frames, dispatches
cost a median 0.792 ms across the same range, including 0.425 ms in
resource binding. The probe counted commands taking at least 15 µs.

Across 275 separate samples, program `7771bf658a7b0b3f` dispatched
44 times per frame. Storage preparation, binding and dispatch took
0.767 ms together in the 27 heavy samples and 0.717 ms in the other
248. The work occurs later in the heavy frames. This accounts for a
shift in submission timing, not an increase of 44 dispatches.

**First submission near the sword, measured on 1.4.3.** With 20-frame
windows over frames 2641–6480, alternate the first split among draws
128, 64, 96 and 192. Excluding first intervals, mean times between
final presents were 25.064, 24.872, 24.909 and 25.195 ms. Among
frames with at least 1700 draws, splitting at 192 saved 0.414 ms in
paired comparisons. Delaying the first split to 192 for frames with
under 512 KiB uploaded by draw 64 proved inconsistent. Over two runs
that delay affected all 388 heavy candidate frames. Their paired
means improved by 0.121 ms in one order and worsened by 0.188 ms in
the other.

Keep the original first split for light initial uploads. At 512 KiB or
more, compare first splits at 128, 64, 80 and 96. Mean intervals were
24.478, 24.360, 24.350 and 24.441 ms. A repeat at 80 saved 0.064 ms
but raised P95 by 0.366 ms. At 64 the first split advanced in 1487
of 1920 candidate frames. Mean intervals fell from 24.765 to 24.613 ms
with 77 of 96 pairs improving. P95 rose from 28.259 to 28.287 ms.
In reverse order the paired reduction was 0.098 ms (72 pairs improved)
but P95 rose from 26.711 to 26.797 ms.

**Late compute work near the sword, measured on 1.4.3.** If the first
recovery submission reaches draw 560 with at least 144 draws remaining
before the planned endpoint, compare waiting for that endpoint with
submitting after another 48, 96 or 144 draws. In 20-frame windows
over 2641–6480, among frames with at least 1700 draws, paired reductions
were 0.278, 0.099 and 0.131 ms respectively.

Alternate policies only when eligible, using ABBA BAAB BAAB ABBA
on individual occurrences, then reverse the order. Shortening the
second batch to 48 draws moved the average split from 896 to 665
and 672. In 239 pairs, the mean interval between final presents fell
from 24.964 to 24.738 ms (standard error 0.062 ms) and P95 rose from
26.140 to 26.152 ms. In 224 reverse pairs the mean fell from 25.052
to 24.856 ms (standard error 0.065 ms) and P95 from 26.272 to
26.156 ms. Including the next frame, mean savings were 0.273 and
0.237 ms. Only about one in eight frames qualified.

Enabling both scheduling changes with the 512 KiB cutoff in 96
pairs of 20-frame windows reduced the mean from 24.261 to 24.118 ms
and P99 from 27.713 to 27.644 ms. P95 was 26.789 ms in both modes.

**Selected upload threshold near the sword, verified on 1.4.3.**
In two earlier traces, advancing the first split correlated with
longer intervals at 512–768 KiB and shorter intervals at 1 MiB or
more. Test the 1 MiB cutoff independently, keeping the late compute
change enabled throughout. One launch ended before gameplay with
Horizon Break 0xcc01. The same binary completed 6480 presents on a
fresh save copy. The reverse run also completed 6480 presents.

Over frames 2641–6480, compare the original first split at 128 with
submitting at draw 64 when the segment has uploaded at least 1 MiB.
Alternate in balanced 20-frame windows and exclude the first interval
in each. In the forward run 423 of 1920 enabled frames qualified.
Among qualifying frames in each of 96 pairs, 94 pairs improved with
a mean reduction of 0.882 ms (standard error 0.043 ms). Reversing
the order, 424 frames qualified and 86 pairs improved by an average
of 0.628 ms across all pairs (standard error 0.056 ms).
Including all frames after exclusions, mean intervals fell from
23.613 to 23.426 ms and from 24.578 to 24.432 ms. P95 fell from
24.842 to 24.738 ms and from 27.520 to 27.420 ms. P99 rose from
25.394 to 25.542 ms in the first run and fell from 28.500 to
28.396 ms in the second.

The full rebuild with both scheduling changes completed 6,480
presents in 153.38 s without a crash. Over frames 2641–6480 it
averaged 41.01 real and 82.02 displayed FPS. The slowest 120-frame
window averaged 40.76 real FPS. The mean of the window P95s was
25.771 ms. Game time advanced 93.634 s in 93.639 s of wall time.
The log recorded button events and non-silent audio submissions.
Manual input feel and audio latency remain unchecked.

For the shorter comparison window (2641–4560), the baseline,
previous rebuild and this rebuild measured 38.92, 41.27 and 41.01
real FPS with mean window P95s of 31.896, 25.579 and 25.784 ms.
The independent runs show no further gain over the previous rebuild.
The estimates for each scheduling change come from the paired
measurements above. One threshold pilot stopped during startup
with Horizon Break 0xcc01. The same binary passed on retry.
The cause remains unknown.

**Queue timing after both changes near the sword, 1.4.3.** Repeat
the timestamp probe over frames 2641–4560. Of 1919 intervals with
a following timestamp, 1837 respected queue order. Gaps between
game lists averaged 1.627 ms overall and 3.043 ms for the 174 heavy
frames. The 392 frames starting with 64 draws averaged 2.497 ms
between lists, including 1.571 ms after the third list. For 210 of
these frames the third and fourth submissions came at draws 224
and 304, with a mean gap of 1.978 ms. The upload threshold selects
different workloads, so comparing these gaps with the 128-draw
group does not measure the cost of changing the first submission.

For frames starting at 64 instead of the planned 128, try submitting
the fourth list after 32 more draws. Across 96 pairs of 20-frame
windows over 2641–6480, excluding the first interval of each window,
mean time between final presents rose from 23.596 to 23.625 ms.
P95 rose from 24.909 to 24.985 ms and P99 from 25.440 to 25.694 ms.
The selected frames alone saved a paired 0.071 ms (standard error
0.054 ms) but their P99 rose from 24.555 to 25.069 ms. Keep the
existing fourth submission policy.

**Compute runs near the sword, 1.4.3.** After deferring texture
retirement, a separate GPU trace retained 1816 of 1919 intervals
with consistent timestamps. Gaps between game lists averaged
1.596 ms and reached a mean of 3.177 ms in the 185 frames with
at least 1700 draws. A run of 48 compute dispatches held the
draw count steady. In short trials, submitting after 4, 8 or 12
dispatches with at least 32 draws on the list gave means of
24.016, 23.994 and 23.987 ms against 24.254 ms without the split.

Test the 12-dispatch split in opposite orders on the same save,
native Docked 1080p with LSFG 2×. Each run paired 96 windows of
40 frames per setting across frames 2641–10320, excluding the
first interval in each window. Time between final presents fell
from 23.811 to 23.460 ms and from 24.396 to 24.066 ms. The paired
standard errors were 0.034 and 0.052 ms. P99 fell from 26.310 to
25.807 ms and from 27.666 to 27.306 ms. Eligible frames saved
0.494 and 0.521 ms on average. The second run still had 10 intervals
of at least 33.333 ms with the split against 13 without it.

The full build completed 10320 presents in 242.70 s without a crash,
with five scripted inputs and non-silent audio. Over 2641–4560 it
averaged 42.02 real and 83.07 displayed FPS with a mean window P95
of 25.339 ms. Over 2641–10320 the same measures were 41.88, 83.52
and 25.505 ms. Game time advanced 183.349 s in 183.393 s wall time.
The longest interval was 116.37 ms including 83.84 ms in address
waits at frame 2646.

Repeat with the same executable. It completed 10320 presents in
237.26 s without a crash. Frames 2641–4560 averaged 42.03 real and
83.06 displayed FPS with a mean window P95 of 25.706 ms. Over
2641–10320 the measures were 42.28, 84.30 and 25.275 ms. Game
time advanced 181.627 s in 181.664 s wall time. The longest
interval was 101.01 ms at frame 2716, including 68.41 ms in
address waits. Both runs captured nonblank 1920×1080 frames.
The captures do not establish pixel equivalence. The scripted
inputs and non-silent audio do not test feel or audio latency.

Repeat GPU timing separately. Among 1780 consistent intervals the
mean gap sum fell to 1.296 ms. The 183 frames with at least 1700
draws averaged 4.227 ms of gaps. In the two paired trials this
heavy subset saved 0.200 ± 0.172 ms and lost 0.005 ± 0.058 ms
respectively (mean difference ± standard error). There is no clear
improvement for that subset.

Across the retained intervals, the mean 24.371 ms from one game
start to the next included 19.122 ms inside game lists and 1.617 ms
inside LSFG lists. Besides the 1.296 ms between game lists, 2.337 ms
remained outside both spans, including the presentation blit.
That remainder cannot all be counted as idle time. Even the measured
game list time alone exceeded the 16.67 ms budget for 60 real FPS.

**Registration during the transition near the sword, 1.4.3.** Align
the runs by the late registration of compute program
`c5e65d5570fee294`. It occurred at frames 2558, 2646 and 2711
in three full runs, with intervals of 115.22, 116.37 and 117.79 ms.
In the main thread trace, texture finalization queued repeatedly
behind program registration. In a separate trace, 45 registrations
starting from 110 ms before to 30 ms after the marker's call began
spent 91.185 ms loading and checking shaders and 0.207 ms adding
programs to the renderer. The marker identifies the transition.
It does not identify a single expensive shader.

Compare the sum of time above 30 ms per logged frame from 20 frames
before through 35 after that registration. Two controls measured
103.06 and 21.50 ms. Serializing registration before the graphics
lock gave 100.26 and 71.42 ms between those controls. Allowing
texture retirement during shader loading gave 145.52 and 91.39 ms.
Neither consistently helped.

With separate locking for the shader cache the excess fell to
0.56–13.96 ms in three runs. The marker moved to 62.70–66.39 s
from 56.63–57.11 s in the controls. Taking the graphics lock only
when publishing the program gave 2.69 and 0 ms excess, but reached
the marker at 62.38 and 57.99 s. Retain the original locking.
Reading DXIL with CreateFileW and ReadFile while retaining the same
size and digest checks gave 65.07 and 66.10 ms excess, within the
control range. Keep the stream reader.

**Slow frames near the sword, open on 1.4.3.** On the original
mapped pool with both scheduling changes, time the 6960 intervals
between final DXGI returns over frames 2641–9600. Eleven exceeded
33.333 ms. The longest two were 78.90 and 74.93 ms. From dispatching
the preceding presentation to starting the next recording, they
spent 55.64 and 50.23 ms against a median of 0.64 ms. Recording took
13.01 and 14.33 ms and submission including completion took 9.69
and 10.05 ms.

Repeat with timestamps at the NVN bridge and Horizon service timing.
Four intervals exceeded 33.333 ms. At frames 5506 and 4131 the
presenting guest thread spent 31.53 and 16.23 ms in WaitForAddress.
The graphics lock took under 0.01 ms each time. Frame 6896 took
54.01 ms with only 0.84 ms in WaitForAddress. Recording took 43.96
ms, including 13.29 ms in bindings. There were no pipeline builds
or texture uploads in that frame.

In a third run, record presenting-thread waits lasting at least
1 ms and other threads' waits lasting at least 8 ms. All 1684
recorded address waits on the presenting thread with signal times
had the main thread as producer. Median time to signal was 3.380 ms
and median time from signal to return was 0.016 ms. For frames 3908,
4567 and 3777, time to signal was 49.786, 40.726 and 35.924 ms,
followed by 0.019, 0.010 and 0.009 ms to return. At frame 3908 a
main-thread address wait occupied only the interval from 39.62 to
49.54 ms of the 49.786 ms. The trace cannot distinguish shorter
waits, execution and preemption in the preceding gap.

All three runs completed 9600 presents without a crash and logged
non-silent audio. Real FPS over 2641–9600 was 42.23, 40.15 and 39.37
respectively with different probes. The last run advanced game time
by 176.788 s over 176.807 s wall time. Use these traces to locate
stalls, not to estimate the effect of a code change.

**Main-thread waits near the sword, 1.4.3.** Repeat the 9600-present
trace with a 0.25 ms threshold on the main thread. Clip each event
to the interval between the presenting thread queuing its address
wait and the main thread signalling it. At frame 5999 that interval
was 33.18 ms. Main-thread address waits accounted for 17.78 ms and
yield calls for 10.64 ms. At frame 6433 the corresponding times
were 23.74, 6.02 and 13.16 ms. Neither interval overlapped a recorded
graphics lock wait. All 1080 measured scheduler yields on the main
thread after frame 2640 requested mode -1. They accounted for 42%
of the three intervals above 10 ms but only 0.2% of the 1380
intervals between 3 and 5 ms. Yield duration includes time the
thread may have been off CPU.

Over frames 2641–10320, alternate the existing main thread spare
and pool settings in 96 pairs of 40-frame windows. Confirm the two
and four eligible processors respectively at each window boundary.
Excluding each first interval, mean time between final presents
went from 24.330 to 24.317 ms (paired standard error 0.020 ms).
P95 went from 27.338 to 27.343 ms. Zero and three intervals exceeded
33.333 ms respectively. Keep the existing main thread affinity.

Both progress and short polling were off in the dense launch.
Extending an existing short poll to 500 µs never triggered, so
discard that comparison. Explicitly enable the progress heuristic
and 50 µs polls on the main thread alone. Use the same 96 pairs,
then reverse the order. The main thread handed off to the scheduler
about 88 times per frame originally and 1.35 times with polling.
Mean intervals went from 23.877 to 23.830 ms, then from 24.273 to
24.299 ms. Counts over 33.333 ms went from eight to one, then zero
to four. In the second run main-thread cycles measured between the
first address signals after consecutive presents rose from 6.562 to
6.662 million per frame, excluding the first two frames per window.
Keep the original policy over main-thread-only polling.

Extending 50 µs polls to workers as well in a separate comparison
changed mean time from 23.757 to 23.779 ms and P99 from 25.946 to
26.213 ms. For positive sleep requests, 979 of the 985 main-thread
sleeps recorded before submission in the 0.25 ms trace requested
20 µs. Median observed time was 0.53 ms among those long sleeps.
Try the existing bounded short sleep option in two separate runs.
With the main thread alone, the number of requests up to 50 µs
rose from 0.75 to 1.45 per frame and their combined duration fell
from 457 to 439 µs. Mean frame time rose from 24.299 to 24.329 ms.
With all threads the mean went from 23.639 to 23.611 ms (paired
standard error 0.027 ms), with 48 of 96 pairs improving.

**Texture finalization near the sword, 1.4.3.** In the main thread
trace, all 728 graphics lock waits of at least 1 ms on that thread
after frame 2640 were for texture finalization behind queue submission.
Median wait to acquire the lock was 19.105 ms, followed by 0.012 ms
inside the lock. All 728 preceded a gap above 3 ms between dispatching
presentation and starting the next recording. Much of the lock wait
overlapped the preceding frame.

Alternate the original policy with queuing texture serials during
submission. Over 96 pairs of 40-frame windows from 2641 to 10320,
excluding each first interval, mean time fell from 24.492 to 24.020
ms. In reverse order it fell from 24.256 to 23.699 ms. The first
run included a 97.14 ms interval after retiring 32 textures.

Keep [finalization behind CPU recording](../../../peanuts-docs/reference/nvn-objects.md#windows-texture-initialization-waits-for-queue-submission).
With this guard the first run had no queued retirements. Mean time
went from 23.659 to 23.666 ms (paired standard error 0.022 ms).
With the order reversed, 853 candidate frames queued 16633
retirements. Mean time fell from 24.541 to 23.981 ms (paired
standard error 0.030 ms) and 94 pairs improved. P95 fell from
28.447 to 25.785 ms and P99 from 29.510 to 26.733 ms. Two original
and three candidate intervals exceeded 33.333 ms. Benefits depend
on overlap, and isolated stalls remain.

One pilot exited before the first policy switch with an unsupported
DXIL binding of kind 6 in vertex program `31721b90fff926de`. The
same binary completed on retry. Windows still lacks handling for
this indirect storage buffer binding.

Two full-build runs completed 10320 presents each without a crash.
Both logged non-silent audio and five scripted inputs. The 1920×1080
captures confirm the output dimensions only. Over 2641–4560 the two
runs measured 41.28 and 41.38 real FPS, 81.64 and 82.75 displayed
FPS and mean 120-frame window P95s of 25.814 and 25.481 ms. The
preceding build measured 41.01 real FPS and 25.784 ms.

Over 2641–10320 the same runs averaged 41.42 and 41.48 real FPS,
82.60 and 82.97 displayed FPS, with mean window P95s of 25.666
and 25.346 ms. Game time advanced 185.381 and 185.121 s over
185.431 and 185.128 s wall time. The first run generated 77
intermediate frames in the first 120-frame window and 120 in
each subsequent window. The second generated 120 in every window.
The longest guest intervals were 117.79 and 62.37 ms, including
84.18 and 35.38 ms in address waits respectively.

**Binding costs near the sword, 1.4.3.** Sample every eleventh
frame from 2641 through 3840 (110 samples). Graphics binding took
a median 3.631 ms per frame, including 1.292 ms for sampled views
and 0.672 ms for non-root constant buffers. The 61 dispatches per
frame took 0.415 ms for storage preparation and 0.656 ms for binding.
Of that binding time, 326 UAV bindings took 0.532 ms, including
0.232 ms to look up or create raw UAV descriptors. The corresponding
descriptor cost was also 0.232 ms in the 12 heavy samples. Timings
include nested counter reads. Neither graphics nor compute read a
texture handle from a uniform block in these samples.

Try retaining CPU UAV descriptors for the entire active range of a
mapped page, checking the resource identity and byte count. Compare
each policy with the original over 96 pairs of 20-frame windows
from 2641 through 6480, discarding the first interval of each window.
Searching the last 32 idle pages for a size match reused 144 of
347 descriptors per frame. Mean time between final presents fell
from 24.414 to 24.349 ms (paired standard error 0.050 ms), P95 from
28.869 to 28.773 ms. Reordering retired pages by acquisition order
instead reused 313 of 347. Mean time rose from 23.492 to 23.520 ms
(paired standard error 0.057 ms) and P95 from 24.905 to 25.016 ms.

Assign a fixed slot to each mapped page in allocation order instead.
With slots on both sides, retaining full-range UAVs reused 322 of
347 per frame and reduced mean time from 23.512 to 23.423 ms (paired
standard error 0.035 ms). Compare slots with retention against the
original pool and transient descriptors in two orders. In reverse
order the mean fell from 24.334 to 24.264 ms and P95 from 28.185
to 28.029 ms. In forward order the mean rose from 24.124 to 24.138
ms and P95 fell from 26.483 to 26.448 ms. The forward run includes
a candidate window averaging 6.061 ms slower than its control.
Frame 3633 took 61.36 ms with all 347 eligible views reused and
no new mapped page. The reason for the spike is unknown.

With 96 pairs of 40-frame windows through 10320, the corresponding
mean fell from 24.188 to 24.112 ms, P95 from 26.378 to 26.324 ms and
P99 from 27.550 to 27.265 ms. Pooling the three comparisons against
the original gives 7392 intervals per side. Mean time fell from
24.209 to 24.156 ms, but intervals above 33.333 ms rose from seven
to ten, including a 62.17 ms interval at frame 6603. The original
path also exceeded 50 ms in separate tests. The evidence does not
isolate a cause for those outliers. Keep the original pool given
the small change in mean time and uncertain impact on slow frames.

**Sampler tables near the sword, rejected on 1.4.3.** Compare
copying every table with reusing ordered sequences of up to 16
identical CPU descriptor handles on the same visible heap. Clear
the 128-entry cache at segment and heap changes. Over 2641–6480
the candidate reused 524 of 635 tables per frame. Sampler copies
fell from 2378 to 518 descriptors and page changes from 1 to 0.174
per frame. Over 96 pairs of 20-frame windows excluding the first
interval, mean time between final presents went from 24.666 to
24.672 ms (paired standard error 0.053 ms). P95 went from 28.268
to 28.208 ms. Among the 94 pairs with heavy frames on both sides,
heavy-frame P99 rose from 26.921 to 28.810 ms. Keep per-draw copies.

**Presentation work near the sword, rejected on 1.4.3.** Alternate
20-frame windows over frames 2641–6480 with the display recovery
and hidden-writer changes. Reusing the scaled presentation list hit
1917 of 1920 enabled frames. Over 96 pairs excluding first intervals,
mean time between final presents fell 0.047 ms (standard error
0.030 ms), but P95 rose from 27.398 to 27.441 ms. Batching LSFG
resource transitions per dispatch saved 0.030 ms (standard error
0.026 ms) with 47 pairs improving. Keep the existing paths.

An isolated attempt to replay the entire interpolation command list
failed shortly after present 2650. The matching ARM64 host dump
contained `Present NVN target failed (0x887a0005)` and a return
address at RVA `0x97448` in `Replay::Device::finish_present`.
This reports device removal without identifying the GPU command
responsible. Exclude this experiment from the renderer.

Separately, compose the resized image into the LSFG input to avoid
copying the back buffer. Mean time fell 0.064 ms, but in pairs with
at least 1700 draws on both sides the change added 0.035 ms. Repeat
with the four-way schedule reversed. In order of original, direct
capture, clearing only the black bars, and both changes, mean times
were 25.428, 25.340, 25.427 and 25.413 ms. Direct capture alone added
0.150 ms on heavy frames. Keep the normal capture path, which also
leaves a valid real frame in the back buffer if generation fails.

**Hidden feedback writers near the sword, measured on 1.4.3.**
In 81 samples there were 18 marked draws with 26,220 indices followed
by ten with 152,331 indices. Skipping marks on the latter group by
aggregate mesh size saved 0.058 ms (standard error 0.035 ms) but added
0.027 ms on heavy frames. Keep the individual size test for groups
without a reader.

For groups with readers, use a completed zero-sample count to select
the unmarked shader next frame. The current query still controls the
copy. In 96 pairs of 20-frame windows, excluding the first interval,
71 pairs improved but mean time fell only 0.008 ms during the 30 FPS
stall described above. In reverse order, 73 improved and mean time
fell from 24.168 to 24.018 ms. P95 rose from 25.580 to 25.606 ms.

With the display fix, rotate through the three targets every 31 frames.
All 64 tiled and 60 whole-image checks matched the corresponding
1920×1080 source byte for byte. Exclude the readback and five adjacent
intervals. The paired reduction was 0.121 ms (standard error 0.040 ms).
P95 fell from 27.028 to 26.912 ms and P99 rose from 27.680 to 27.887 ms.

**Two-target feedback near the sword, rejected on 1.4.3.** Lowering
the minimum number of large targets for an occlusion interval from
three to two started seven intervals per frame instead of three.
In 96 pairs of 20-frame windows over presents 2641–6480, excluding
the first interval, mean time between final presents rose from
24.160 to 24.240 ms. In the 92 pairs with at least 1700 draws on
both sides the paired increase was 0.606 ms (standard error 0.090).

In a separate run every resolved two-target interval starting with
`16421f996aa14fab` or `5733c5bf03d78005` had passing samples
(1277 and 1922 intervals respectively). The 1922 resolved intervals
starting with `fcd1a8d9b3189c36` all had zero. In 66 samples of
the original path, the union of draw scissors with enabled color
writes covered the full image for every repeated 1080p snapshot.
Scissors alone cannot narrow these copies.

**GPU work near the sword, open on 1.4.3.** With submission, layer
and upload changes, sample every 67th frame after 2640 through 4560. Take draw
timestamps and pipeline statistics in separate runs, 29 frames each.
Per-draw timing prevents affine batching, so the 1.027 ms for 348
depth draws with vertex program `7134697f0716c7e6` overstates the
normal draw count. At 1080p, lighting (`2337417158a6a0bb`) averaged
0.917 ms for 2.10 million pixel shader invocations. Draws using
`919809030d21bfc3` averaged 0.746 ms for 1.89 million pixel and
45,849 vertex invocations. The pair `ee50c30f1e2d5265` and
`d303613cf6f9338a` took 0.452 ms with 140,682 input vertices,
35,132 vertex and 1.48 million pixel invocations. Clipping emitted
8164 primitives from 46,894 inputs. Invocation counts alone cannot
justify skipping a draw or changing its depth order.

**Array layers near the sword, measured on 1.4.3.** In 275 samples
over frames 2641–4560, copying five 512×512 layers including all ten
mips took 0.161 ms per frame on the GPU. Four copies used the same
RGBA8 source in one draw. [Sharing the layer](../../../peanuts-docs/reference/rendering.md#nvn-array-slice-and-cube-views-on-windows)
removed three copies in every enabled frame in two runs.

Alternate in 20-frame windows over frames 2641–6480, then invert the
order. Excluding the first interval of each window, mean intervals
between final presents fell from 24.749 to 24.614 ms and from 24.131
to 24.014 ms (73 and 71 of 96 pairs improved). P95 fell from 27.143
to 26.954 ms and from 25.586 to 25.562 ms. For the smaller subset with
at least 1700 draws, P99 rose from 27.103 to 30.499 ms in the first
run and fell from 27.833 to 27.266 ms in the second.

**Input uploads near the sword, measured on 1.4.3.** With both submission
changes above, sampling every sixteenth frame showed 1097 vertex and
index uploads per frame (6.92 MiB, 1.558 ms of CPU time). Recording
averaged 14.644 ms including 3.546 ms for resource binding. These costs
overlap GPU execution.

Rotate the minimum watched input size through 64, 32, 16 and 8 KiB in
balanced 20-frame windows over frames 2641–6480. Excluding each first
interval, mean time between final presents was 26.265, 25.735, 25.861
and 25.954 ms. At 16 KiB the host reused another 4.07 MiB per frame.
The 64 MiB page never reset during measurement.

Repeat with only 64 and 32 KiB, keeping the original size requirements
for mesh compaction and projection. Across 96 pairs the improvement
shrank to 0.094 ms (paired standard error 0.075 ms). Among the 92 pairs
with at least 1700 draws on both sides, 32 KiB cost 0.046 ms more.

At 16 KiB, mean intervals fell from 24.335 to 24.195 ms and P95 from
25.825 to 25.667 ms. Reverse the order and enable 16 KiB from boot.
Means fell from 24.278 to 24.222 ms and P95 from 25.651 to 25.645 ms.
The smaller threshold won 67 and 62 of 96 pairs respectively. For
pairs with at least 1700 draws on both sides the paired reductions were
0.215 and 0.248 ms. Keep 16 KiB for raw inputs. Sampling page usage
every 120 frames in the reverse run showed up to 63.13 MiB with no
resets through frame 6480. A changing scene could exhaust the page.

With both upload and layer reuse integrated alongside the submission
changes, the full build passed pipeline history and GPU pixel checks
and completed 4560 presents without a crash on the same 8cx Gen 3.
At docked 1080p, frames 2641–4560 averaged 39.50 game FPS with 1920
generated frames (78.99 FPS output). The mean 120-frame P95 was
28.866 ms. Non-silent audio was submitted and game time advanced
48.6133 seconds in 48.6139 wall seconds. The earlier 512-page build
averaged 38.92 game FPS and 31.896 ms by the same method. Separate
launches include run-to-run variation.

**Mapped storage near the sword, verified on 1.4.3.** On Snapdragon 8cx
Gen 3 with the system Adreno driver 30.0.3611.3300, load a copy of the
first playable save after the cave at fixed docked 1080p with LSFG 2x.
Alternate the original and expanded [mapped storage pool](../../../peanuts-docs/reference/rendering.md#windows-stages-small-storage-uploads-on-unified-memory)
in 120-frame windows (ABBA BAAB BAAB ABBA) over frames 2641–4560.
At 317.2 uploads per frame in both modes, new storage allocations fell
from 59.85 to 0.32 per frame and upload time from 5.049 to 0.289 ms.
Game FPS rose from 29.31 to 39.89. All eight pairs improved.

The integrated build completed 4560 presents without a crash. Over the
same 1920-frame interval it averaged 38.92 game FPS, zero new storage
allocations and 0.273 ms of upload time per frame. Game time advanced
49.3256 seconds in 49.3286 wall seconds. These rates exclude generated
frames.

**Exit near the sword, resolved on Windows.** Loading the first playable
save after the cave sequence on 1.4.3 reproduced exit 42. The draw had
input mask 271, depth testing enabled, filled polygons and cull mode 3.
With [front and back polygon culling](../../../peanuts-docs/reference/rendering.md#front-and-back-polygon-culling-on-windows)
the same save reached the sword pickup, attack tutorial and the next
room at fixed 1080p docked, borderless with LSFG 2x.

**Exit on return from the lower cave movie, resolved on Windows.** The
1.4.3 transition issued a Texture2D lookup in fragment shader
`3d31c9cac6af6ef4` against a 2D array. On the old host the driver faulted
during error handling. Closing the recording before releasing attachments
exposed the original dimension error about five seconds after fixed pacing
ended, without any close request. With [implicit layer selection](../../../peanuts-docs/reference/rendering.md#nvn-array-slice-and-cube-views-on-windows)
the 1080p docked windowed LSFG 2x run left fixed pacing at present 9659,
reached 12000 presents and exited normally on request after 85 seconds
of further playback.

**Lower cave movie speed, resolved on Windows.** On 1.4.3 at 1080p docked,
the elapsed step published the movie flag but the decoder advanced from
68.233 to 136.500 seconds in roughly 34 seconds. With [fixed cinematic
pacing](../../../peanuts-docs/reference/frame-rate.md#movies-hold-30-fps-under-the-frame-step),
video timestamps 4.233 to 68.233 took 64.207 seconds without generation
and 64.206 seconds with dynamic 2x LSFG. The following 68.267 seconds took
68.268 seconds with LSFG. The first segment includes loading stalls.
These are decoder handoff times, not a measurement of speaker-to-display
offset. The LSFG run entered fixed pacing at present 2431, left it at
8839 and reached 9000. A separate driver access violation was recorded
near the earlier test's window close. The post-movie replay below reproduced
the same failure without a close request.

**Lower cave cutscene exit, resolved on Windows.** On 1.4.3, two runs
from copies of the same save exited with code 42 just after the movie
decoder returned the frame at 4.233 seconds. A WriteTexels call at mip 1
of a 2560 by 2560 level used RGTC1_UNORM at (0, 384) with extent 512 by
126. It covers 32 encoded rows of 1024 bytes starting at block row 96.
With [partial compressed regions](../../../peanuts-docs/reference/nvn-objects.md#partial-compressed-texture-regions-on-windows)
the 1080p docked, borderless LSFG 2x run passed the transition and reached
the later dialogue at present 8400 without the NVN error. A second run
in windowed mode reached present 9600 before the harness closed the game.

**Upstream sync follow-up, no sustained regression reproduced.** With
screenshots disabled, the same 720p route held the camera pan for 12 seconds
from frame 4560. Frames 4561 through 5760 in baseline, merge, merge, baseline
order measured 59.51, 59.74, 59.61 and 59.93 host FPS. Over the shorter
4201 through 4800 range the baseline still led by about 0.33 FPS on average.
One dynamic 2x HVX run each measured 59.63 vs 59.74 game FPS and 118.27 vs
119.48 presents/s, respectively. No HVX requests were late in that sample.
A bounded correction to the software presentation deadline measured 59.64
and 59.97 FPS without generation and 59.50 with HVX. It was not retained.

Use DM_HORIZON_FRAME_TRACE=1 and DM_D3D12_FRAME_INTERVALS=1 with
`dm/tools/windows_frame_timing.py <log> --host-only --first 4561 --last 5760`.
The older runs below included ten synchronous readbacks, nine between
4567 and 4670. Keep screenshots in a separate run. The readbacks affect
both versions and cannot by themselves explain the full difference.

**Upstream sync regression check, historical with captures.** On the opening cave route and
settings below, the Windows build integrating f96bf82a4 averaged 58.37 FPS
without generation over frames 4201 through 4800. Dynamic 2x HVX averaged
55.93 game FPS and 111.86 DXGI presents/s with 600 matched pairs, none late,
1.41 ms mean RPC time and 1.143 ms of GPU work. A separate back-to-back
run without generation, merged build first and bf786eef second, measured
58.99 vs 59.14 FPS over the last 600 frames and 57.91 vs 58.80 over the
last 960. These short samples leave a possible small slowdown unresolved.
The texture microbenchmark improvement has not translated into a measured
frame-rate gain on this route.

**Windows interpolation follow-up, experimental.** With three display buffers,
fixed 720p docked output to a 1920 x 1080 window, no host upscaling and
a 120 Hz display, the opening cave route used isolated saves. Frames
4201 through 4800 included a camera pan and guest screenshot readbacks.
With generation off the game averaged 59.42 FPS.
Dynamic 2x LSFG at 25% flow averaged 58.19 game FPS and 116.39 DXGI
presents/s. Dynamic 2x HVX averaged 57.51 and 114.73 respectively, with
597 matched pairs and no missed requested pairs. Mean FastRPC time was
1.41 ms. The latest five 120-capture GPU timestamp windows averaged 2.07 ms
for LSFG and 1.15 ms for HVX per captured frame. The windows lag the guest
counters because query results are read on allocator reuse. They exclude
presentation waits. The first two-buffer HVX prototype took 2.71 ms and
ran at 42.57 game FPS. Scheduling and kernel changes both affect these runs.

Offline reconstruction of guest frame 4589 from 4588 and 4590 in each
of the three runs gave mean absolute RGB errors of 4.64, 7.48 and 3.90
for LSFG versus 5.26, 7.82 and 4.59 for HVX (0 to 255). Repeating
frame 4588 gave 5.77, 7.12 and 5.34 respectively. Both methods lost to
repetition in one pan sample. Both improved on repetition for the lower
motion frame 4569 in all three runs. The fixed search radius and coarse
field can miss fine or fast motion. The samples do not cover general play.

The independent HVX field avoids consuming camera-only reprojection as
object motion. There is still no verified animated-mesh velocity field for
the scene hook. The extra queued source frame adds about 17 ms at the
observed rate. End-to-end latency and physical scanout remain unmeasured.

**LSFG, initial two-buffer experiment.** On SC8280X with a 120 Hz display, docked 720p,
windowed 1920x1080 output and no host upscaling, two isolated opening runs
followed the same camera inputs. Frames 4201 through 4800 averaged 58.94
guest FPS without interpolation. Dynamic 2x with 25% optical flow and Auto
target averaged 47.43 guest FPS and 94.87 successful DXGI presents per
second. The extra GPU work reduced the base rate in this scene. The
pacer retained a multiplier selected in a lighter scene. Display scanout,
input latency and extended play remain unmeasured.

**Windows SGSR 1, improved on 1.4.3.** On SC8280X in borderless docked
mode at fixed 720p, frames 3601 through 4440 averaged 58.48 FPS with
the game's resolve, 57.85 with the original SGSR and 58.50 with directional
SGSR. Both SGSR runs enabled RCAS. In the 1080p capture at frame 4440,
mean absolute differences between adjacent 8-bit luma samples on the left
wall were 1.64, 1.12 and 1.58 respectively. In the character crop
(x 862, y 542, width 186, height 315), pixels exceeding or falling below
all four direct neighbors by at least five codes fell from 697 to 202
between SGSR versions. Frame 4320 showed the same trend. These proxies
include real detail and lighting changes across separate runs. They do
not establish motion stability or quality on other scenes.

**SGSR 1 texture sampling follow-up, 1.4.3.** With the same setup and
interval, the scene sampler changed from 0 to -0.585 bias. Bias alone
averaged 57.83 FPS. Adding 4x AF averaged 58.96 FPS but gave no consistent
texture improvement, so it remains opt-in. The final bias and bounded
detail pass without forced AF averaged 59.10 FPS. These are single runs.
At frames 4320 and 4440, divide the mean absolute adjacent luma difference
by mean luma per crop, then average the two ratios. The left wall changed
from 3.52% to 4.00%, the pillar from 3.31% to 3.60%, the floor from
4.42% to 4.64% and the character from 7.53% to 8.20% relative to the
previous directional filter. The character crop averaged 217 isolated
extrema versus 204.5 previously and 395 with the guest resolve. The
torch moves between captures. These numbers describe local contrast and
include noise. Motion stability is still open.

**Hexagon v68 scene reconstruction, experimental on 1.4.3.** On SC8280X,
the docked fixed 720p scene produces 2560x1440 luma for a 1920x1080
resolve before the HUD. In two separate fresh-save windowed runs with
sharpening off, frames 3601 through 4440 in the opening cave averaged
26.89 ms (37.18 FPS) with HVX and 17.02 ms (58.76 FPS) with FSR 1.
These historical measurements include the cost of same-frame synchronization. Keep HVX opt-in.

**Resolved in the asynchronous host.** Repeating the same opening-cave
test on SC8280X gave 26.69 ms (37.47 FPS) with synchronous HVX and
16.89 ms (59.22 FPS) with asynchronous HVX. The adjacent counter window
(presents 3574 through 4413) used HVX on 840 of 840 attempts, including
78 repeated predictions. Of these 840 selections, 703 were one present
old and 137 two presents old. Current RGB always comes from the current
frame. On frame 4440, the output luma histogram at codes 27, 28 and 29
changed from 11471, 385303 and 10648 pixels to 58089, 56001 and 58696.
These are separate runs with animated lighting. See the [banding and
frame stall fix](../../../peanuts-docs/reference/rendering.md#banding-and-frame-stalls-with-windows-hexagon-upscaling).

**SGSR 2 scene reconstruction, experimental on 1.4.3 in docked mode.**
The same scene camera and depth inputs feed the two compute passes before
the HUD. On SC8280X, fixed 720p to 1080p with sharpening and borderless
presentation averaged 58.01 FPS over opening-cave frames 3601 through
4440. The first implementation showed a dark grid on camera pans. On
frame 4590 during a right-stick pan, isolated luma extrema in the crop
(800,563) of size 280 by 245 dropped from 4351 to 205 with the bounded
kernel. The static image was softer than directional SGSR 1. Mean adjacent
luma difference divided by mean brightness on the left wall was 2.70%
versus 4.00% with enhanced SGSR 1 across frames 4320 and 4440. Lighting
varies across runs. Object motion, particles and outdoor views need
further checks. See [SGSR 2 on Windows](../../../peanuts-docs/reference/rendering.md#sgsr-2-temporal-scene-reconstruction-on-windows).

**SGSR 2 clarity follow-up, 1.4.3.** The revised mip selection, filtering
and sharpened scene copy completed two 4800-frame runs under the same
settings. Frames 3601 through 4440 averaged 57.54 and 58.28 FPS. Across
both runs at frames 4320 and 4440 the normalized contrast measure above
rose from 2.70% to 3.27% on the left wall, 2.83% to 3.11% on the pillar,
3.47% to 4.05% on the floor and 6.21% to 7.71% on the character.
Character crop isolated extrema rose from 183.5 to 233 on average. In the
larger pan crop on frame 4590 the counts were 249 and 296. The original
grid did not reappear in those samples. Lighting and pose vary, and
independent object motion remains unverified. A discarded experiment
sharing linear scene output with history hit device hang 0x887a0006
after frame 2640. The exact cause is open. Both completed runs used
separate history and output textures.

**FSR 3.1 scene reconstruction, experimental on 1.4.3 in docked mode.**
Build the Windows host with `-SpirvCross`. The launcher checks for the
scene camera capability before offering the temporal mode. The
`windows_fsr3_scene` row identifies the last full-size scene pass with
depth and the later display resolve. Read fragment SRV 257 at the resolve,
after the intermediate colour pass. At 768 × 432 the intermediate pass
can itself write to the display. The `windows_fsr3_direct` pair identifies
that path. Require a larger output on both axes to leave the same-size
pass intact. Both the input and the destination
use R11G11B10 float. The game draws the HUD after the 1920 × 1080 resolve.
In the opening sequence the three scale factors produced 1280 × 720,
1128 × 632 and 960 × 536. The engine aligns dimensions and can change
the underlying resolution. Sharpening is independent of these factors.

The opening cave uses a float depth attachment with a zero-to-one viewport
and minus-W clip convention. Vertex uniform block 1 contains three view
rows, four view-projection rows and four projection rows. Validate their
product before associating the camera with a depth attachment. Full-size
depth-tested geometry receives a Halton viewport offset. Reproject the
unjittered clip position with the preceding camera and invert depth for
the temporal passes. Reinitialize history on frame gaps, changes of size,
large changes of view direction and long stalls. A missing camera or
unmatched resolve leaves the original draw in place.

**Verified in the opening cave.** At present 3971 while walking, the
balanced and performance runs used 1128 × 632 and 768 × 432 respectively,
with nonzero jitter and continuous history. Hearts, area titles and
controls remained visible. The performance run also switched between
960 × 536 and 768 × 432, resetting history on each transition.

**Windows FSR 3.1 timing, measured on 1.4.3.** Run fresh isolated
accounts in docked borderless mode with sharpening off and no input.
Compare presents 4441–5400 in the opening cave. A diagnostic host recorded
the viewport and colour target of the scene depth pass and timestamped
the temporal dispatch and output blit separately. The extents agreed
on all 960 frames per run. The game output was 1920 × 1080.

| Setting | Scene size in pixels (frames) | FPS | Mean frame ms | P95 ms | GPU span ms |
|---|---|---:|---:|---:|---:|
| Native | 1920 × 1080 (960) | 52.71 | 18.97 | 20.83 | 16.84 |
| Quality | 1280 × 720 (434), 1144 × 640 (1), 1024 × 576 (525) | 44.08 | 22.69 | 25.48 | 20.79 |
| Scale 0.8, original game resolve | 1280 × 720 (960) | 59.82 | 16.72 | 17.18 | 13.21 |

The quality run spent 7.32 ms on temporal processing including camera
reprojection and 0.39 ms writing the result. These GPU intervals are
part of the measured span. The eight resolution changes averaged 33.89 ms
per frame versus 22.59 ms otherwise. This baseline reallocated temporal
resources on every size change. These are single runs on one device.

**Fixed resolution and upscaling, current for Windows 1.4.3 docked.**
Turn off dynamic resolution to choose 1080p or 720p. The latter passes
`fixed:0.66666667` to the `FIXED_VIEW` stub. It scales the display dimensions
directly and bypasses the scene presets. The launcher can rewrite only
the main module in a sibling directory when an older pack needs this
capability. The 720p instrumented run reported 1280 × 720 on all 4,938
identified scene frames. For 1080p, the game already renders at the
display resolve size, so the launcher omits temporal upscaling.

The host now reuses output textures and one alternate set of input-sized
resources, resetting history on size changes. It also allows overlapping
presentation and the draw-count submission plan at lower resolutions.
Native-only feedback substitutions retain their original size checks.
For temporal accumulation at 720p without sharpening, GPU timestamp pairs
around dispatch measured a median of 4.26 ms before and about 2.81 ms
after using precomputed normalized Lanczos weights and reusing the
history RGB. The shading change pyramid showed no comparable speedup.
FSR 1 replaces the scene resolve before the HUD, and presentation skips
a second EASU pass. RCAS uses an RGB scratch texture.

In the same stationary cave interval, the release host with fixed
resolution measured 53.33 FPS at 1080p and 59.86 FPS at 720p using
the game's own resolve. At fixed 720p it reached 58.46 FPS with FSR 1
and sharpening, and 45.67 FPS with FSR 3.1 without sharpening. The
busiest colour pass matched the requested size throughout all four
960-frame samples. Each combination was run once.

**Open.** Adjacent frames show noisy edges on the running character's
arms and sword. Reprojection accounts for camera motion. No independent
velocity field has been verified for animated meshes, particles or
transparency. Check for trailing edges in these cases. Other revisions
and handheld rendering need their own capture and validation.

**Current, 1.4.3 (v720896).** The native Windows build loads all three modules listed in the profile. The test package contains 304,243 RomFS files, including 75,940 in `Banc/MainField/Merged`. All 28,669 shader modules translated to 116,450 DXIL files including variants. Use a library with linked stages and unit point size metadata.

**Current, docked.** Re-prepare older packs to enable `NATIVE_VIEW`. The scene switches between 5/6 and 2/3 of the 1920×1080 view. Multiplying both by 1.2 still permits 1536×864. At 1.5 a texture allocation can fail before the cave. The reviewed view stub uses the original view extents in native mode. `DM_RENDER_SCALE=1` restores the game's sizing. The 238-draw geometry pass and final crop both measured 1920×1080 in the cave.

**Open, performance.** Use a fresh isolated save, wait for the opening cave movement prompts, then hold the left stick forward for five seconds and release. Compare 120-present intervals with `DM_D3D12_FRAME_INTERVALS=1`. Use `DM_HORIZON_TIMING=1` and `DM_D3D12_GPU_TIMING=1` separately to attribute costs.

On Snapdragon 8cx Gen 3 (Adreno driver 30.0.3611.3300), the original host with the native view stub took about 82 ms per frame before movement. In a 5,160-present launcher run with the dense preset, the last 720 frames before input averaged 30.86 ms. The next 240 frames including movement averaged 34.93 ms with a peak interval P95 of 53.27 ms. The final 960 frames averaged 32.60 ms. In a separate clock test over 1,560 presents including movement, the elapsed stub advanced 45.63 seconds in 45.84 wall seconds. With early submission disabled, the GPU alone took about 22 ms in the cave. The 16.67 ms target remains open. A GPU-only copy of the shader-written 304-byte range caused overexposed lighting and was removed.

**Resolved in startup tests.** The SDK light limiter sometimes dereferenced a null state at `sdk+0x257774`. The SDK exports the Span command generator. Three consecutive cold starts with the shared effect update path produced non-silent audio without that fault.

Handheld mode presents a 1280×720 crop from a three-image 1920×1080 DXGI swap chain. The test reached cache index 0 and submitted non-silent SDK audio to WASAPI. A restart with an existing test save displayed the Chinese title menu and ran for 3,000 presents with no red log messages.

A fresh save reached the opening cave, the hearts and movement prompts. Sending left stick up from present 2,040 through 2,160 advanced to the next cutscene. The run ended at 2,700 presents with no red log messages. **Open:** The renderer logged a 2D placeholder in a 3D binding on shader `8cac072f6f952665` at slot 9. Its visual impact, later areas, extended play and save reload remain unverified.

**Current, geometry reuse.** In paired instrumented runs, input uploads at the cave entrance fell from 25.26 to 3.83 MiB per frame in the interval ending at present 3,480. With packed input tracking also enabled, the same launcher test averaged 29.50 ms before movement, 32.49 ms during the transition and 31.44 ms afterwards. The worst transition interval P95 fell to 46.17 ms. These measurements cover the opening cave only.

**Current, Windows pixel counters.** On 1.4.3, shader `9a5e3335514e4cbb` has four uniform-address integer sums in addition to two existing ballot counts. The 480×270 draw at frame 3,420 measured 1.586 ms before wave reduction and 0.258 ms afterwards. Separate fixed-input launcher runs measured 28.74 ms before movement, 30.19 ms during the transition and 30.21 ms afterwards with the updated shader. **Open:** One 120-frame window ending at frame 4,440 reached 48.91 ms P95 after movement. Neither eight early submissions nor explicit zero clear values consistently improved the frame time.

**Current, Windows scheduling.** In the opening cave the 304-byte copy ends a GPU segment. On frame 4,400 the next segment first submitted after 42 draws with the shorter prefix. In the 240 frames after input, the baseline hitch trace logged 23 frames over 40 ms, the same-class CPU pool alone 10, the shorter prefix alone 16 and the combination 7. Long main-thread waits still occur. Keep tracing off for final frame-rate comparisons.

**Resolved, pipeline history saturation in the cave.** The 2,048-entry history contained 1,692 nonzero slope biases. Raising the limit alone filled a 4,096-record test copy with 3,723 nonzero biases. These change across runs. The driver did not expose dynamic depth bias. Limiting speculative variants reduced the original history to 395 warmup candidates. A subsequent launch loaded 427 including newly learned states. In one earlier trace, seven native cache hits took 170.58 ms on frame 4,015.

**Windows scheduling and pipeline history measurements.** At native docked resolution over cave frames 3,241–5,160, the prior host averaged 33.72 FPS. With scheduling, submission and history changes together, two consecutive runs averaged 34.60 and 36.57 FPS. The movement interval (3,961–4,200) varied from 31.30 to 34.60 FPS against 33.13 previously. The worst 120-frame window P95 was 48.91, 49.56 and 42.29 ms respectively.

**Rejected Windows experiment, deferred event publication.** The final segment at present 3,600 had five event signals and nine occlusion queries. Resolving queries at fence completion alone left the event wait in place. A fence callback with the game's memory checks allowed all 120 final submissions per interval to return early, but CPU fence waits still averaged 13.16 ms versus 13.23 ms over frames 3,241–5,160. Without instrumentation, the event callback measured 35.73 FPS against 35.69 with the existing async switch alone. During movement it fell to 33.34 from 34.97 FPS. The experiment was removed. The mid-frame copy still waited for the GPU.

**Windows copy dependencies, resolved in the opening cave.** At frames 3,600 and 4,200 the copy reads bytes [64, 368) of a 131,584-byte shader storage buffer and replaces bytes [576, 880) of an 880-byte uniform block. The first subsequent draw uses both ranges. There were 29 and 33 uniform bindings respectively. Composing the uniform in the same list overexposed the cave. The 36.12 FPS result with that path fails the visual check. In a stationary test, changing from six to five early submissions or transitioning storage to COMMON did not correct the lighting. Submitting immediately after the copy corrected it with both five and six earlier submissions. An additional CPU wait was unnecessary.

**Windows launcher baseline with split storage copies.** Two native docked runs averaged 37.00 and 37.33 FPS over cave frames 3,241–5,160. Movement averaged 34.81 and 35.74 FPS. The worst 120-frame window P95 was 40.11 and 37.26 ms. After movement, the final 960 frames averaged 36.12 and 36.07 FPS, close to the previous best of 36.26.

**Current, Windows GPU measurements.** Sampling the 960×540 depth draw with shader `24e19d5959e8769d` every 12 frames from 3,252 to 5,160 gave 160 samples per run. Its median fell from 0.771 to 0.592 ms. The installed library has seven matching modules and twelve DXIL variants. In a separate test over frames 4,561–6,480, alternating the resource flag and copy instruction every 240 frames reduced mean feedback time from 4.35 to 4.01 ms with matching render-target flags. These are GPU component times.

**Current Windows launcher measurements.** With depth maxima and feedback layout changes together, two runs averaged 37.06 and 37.12 FPS over frames 3,241–5,160. Before movement they reached 38.75 and 38.23 FPS, below the prior 39.09 and 39.77. The movement interval reached 34.59 and 36.27 FPS, and the worst 120-frame window P95 was 39.89 and 36.10 ms. The final 960 frames improved to 36.51 and 36.54 FPS. Full-route performance was essentially unchanged. Steady 60 FPS remains open.

**Current Windows dimension queries.** Vertex shaders `068a5987b67c1df8` and `06bb37b59c9dfeb7` use only texture dimensions. The post-movement trace showed four matching feedback copies, including one 1920×1080 R32_FLOAT target. Both source and DXIL digests matched the installed manifest. With the two entries marked, repeat launcher runs over frames 3,241–5,160 averaged 38.26 and 38.94 FPS. Before movement they reached 40.13 and 39.58, during movement 36.68 and 37.30, and after movement 37.37 and 38.89. The worst 120-frame window P95 was 37.86 and 36.19 ms. The route only covers the opening cave.

**Windows upload lookup, current.** In instrumented launcher runs over frames 3,961–4,200, indexed draw counts averaged 1,208 and 1,197 per frame. The uniform update cost fell from 1.92 ms/frame to below the 0.50 ms reporting threshold. Presenting thread CPU time fell from 15.37 to 13.54 ms/frame. The post-movement camera positions differed enough to change draw counts by about 150 per frame, so those CPU timings are less comparable.

**Windows feedback batching, rejected.** On frames 4,561–6,480 the experiment alternated four configurations in 240-frame windows. Grouping single-slice copy transitions within a draw cost 3.62 ms/frame for feedback against 3.61 ms ungrouped. Also suppressing redundant global UAV barriers gave 3.59 ms. Neither change showed a convincing improvement. The three groups of draws using `fcd1a8d9b3189c36` sample three active outputs and have fragment ordering and texture invalidation barriers between groups.

**Windows launcher with bounded upload lookup.** Without GPU timing, frames 3,241–5,160 averaged 39.86 and 39.33 FPS. The two runs reached 41.55 and 42.14 before movement, 38.05 and 37.65 during movement, and 39.14 and 37.85 afterwards. The worst 120-frame window P95 fell to 34.17 and 34.85 ms. Stable 60 FPS at native docked resolution remains open.

**Windows early submissions, rejected.** In alternating 240-frame windows after movement, spacing the first six submissions 96 draws apart starting at draw 48 reduced mean frame time from 27.05 to 26.52 ms. Two full launcher tests over frames 3,241–5,160 averaged 38.25 and 39.21 FPS against 39.86 and 39.33 with the original schedule. The worst window P95 rose to 44.25 and 36.71 ms. Keep the original schedule.

**Windows masked color output, rejected.** In one frame, 521 draws with color writes disabled used `607bd409ec4ee6e4` or `af9aec1caaa04120`. Their base DXIL writes constant color, while their alpha variants can discard pixels. Omitting the base pixel stage and its bindings on these depth draws gave 27.03 versus 26.97 ms/frame in alternating 240-frame windows. With evenly spaced submissions it gave 26.39 versus 26.31 ms/frame. Keep the original pixel programs.

**Windows extended route, current.** With the bounded upload cache and original submission schedule, start a fresh isolated save at native docked resolution. Hold the left stick forward for 24 seconds from present 3,960. After the dialogue, hold forward for 45 seconds from present 6,600. In a 10,200-present launcher run, approaching the wall (6,601–6,840) averaged 39.28 FPS, climbing (6,961–8,400) averaged 50.24 FPS and the final wall view (8,761–10,200) averaged 53.41 FPS. One 120-frame climbing interval reached 56.3 FPS. The close camera limits visibility. These figures exclude the cinematic and do not establish open-world performance.

**Windows repeated state, rejected.** Across alternating windows with about 1,215 indexed draws per frame, leaving unchanged root signatures, pipeline states and root CBVs bound took 26.88 ms/frame. Reusing viewports, scissors, render targets and topology took 26.60 ms. Combining the two took 26.77 ms versus 26.75 ms originally. The gains were inconsistent between repeats.

**Windows pixel output slots, current.** The cave trace shows shader `37bb03a99ff303ae` sampling slots 6 and 7 with outputs at 0, 1, 2, 4 and 5. Shader `61315f715cdf30ed` only writes slot 0 and `8d21b03280a3cf4e` only writes depth. Across eight 240-frame windows from 4,561 to 6,480, alternating the original path and output filtering reduced feedback from 29 to 25 copies per frame and from 3.64 to 3.17 ms of GPU time. Mean frame time fell from 27.13 to 26.49 ms with GPU timing on.

**Windows output filtering in the launcher.** With GPU timing off and the same alternating sequence (off, on, on, off, on, off, off, on), mean time fell from 26.67 to 26.16 ms (37.50 to 38.23 FPS). Two runs with filtering throughout averaged 39.40 and 39.93 FPS over frames 3,241–5,160. Movement averaged 35.64 and 37.91 FPS. The final 960 frames averaged 38.91 and 38.13 FPS, close to 39.14 and 37.85 previously. Both new runs still showed the cinematic at frame 3,600 and playable movement prompts at 3,960. The full interval mixes cinematic and gameplay frames in varying proportions.

**Windows constant buffer views, current.** Over cave frames 4,201–5,160, sampled guest UBO binding costs were 1.94 ms for 4,443 bindings per frame, 1.66 ms for 4,510 after keeping the descriptor with its snapshot and 1.50 ms for 4,407 after adding recent upload lookups. In the same three instrumented runs, mean frame time was 26.50, 26.83 and 26.06 ms. The descriptor change alone did not improve the whole frame.

**Windows launcher with cached views.** Over frames 3,241–5,160, three native docked runs averaged 40.32, 39.36 and 40.13 FPS. Movement averaged 38.16, 34.58 and 38.02 FPS. The last 960 frames averaged 39.29, 38.76 and 38.85 FPS. The worst window P95 reached 33.77, 42.54 and 34.25 ms. The second run's slow interval at 4,081–4,200 remains unexplained. Stable 60 FPS remains open.

**Windows command list timing, current.** At presents 3,959 and 4,800 all five event signals came immediately before the last draw. At 4,800 that draw cost 0.31 ms. Moving all six early submissions into the first 432, 400 or 368 draws increased the mean time between GPU command lists from 2.23 ms to 2.87, 3.51 and 4.00 ms respectively. The later lists started too late. Mean frame time rose from 26.19 to 27.04, 27.66 and 27.91 ms.

**Windows extra submissions, instrumented.** Across frames 4,561–6,480, alternating schedules every 240 frames, submitting after draws 144, 200, 248, 296, 344, 400, 448, 520, 620 and 780 reduced GPU gaps from 2.27 to 1.39 ms/frame. Presenting thread CPU time rose from 12.66 to 14.03 ms. Mean frame time fell from 26.52 to 26.14 ms while the mean of the four 120-frame P95 values rose from 27.78 to 28.18 ms.

**Windows extra submissions in the launcher, rejected.** Without GPU timing the two runs averaged 39.78 and 40.55 FPS over frames 3,241–5,160. Movement averaged 36.56 and 38.38 FPS, then the last 960 frames averaged 39.28 and 39.47 FPS. The worst window P95 reached 36.94 and 33.41 ms. The difference from six submissions was within run-to-run variation. Keep six.

**Windows geometry retention threshold, rejected changes.** Over frames 4,561–6,480, alternating the minimum retained raw input size every 240 frames gave 26.12, 26.62, 26.94 and 27.09 ms/frame at 64, 16, 32 and 128 KiB respectively. Lowering the threshold from 64 to 16 KiB cut sampled uploads from 4.18 to 2.14 MiB/frame but the upload step still cost about 0.90 ms. No trial exhausted the 64 MiB page.

**Windows R32 float feedback, instrumented.** Sampling every 64th frame from 4,561 to 6,480 gave 120 full-resolution R32 copies in each run. Their mean fell from 0.337 to 0.176 ms with typeless allocations. The 300 RGBA8 copies averaged 0.145 and 0.141 ms. Total feedback time fell from 3.18 to 2.51 ms/frame. The first run also varied raw input retention, so use the individual GPU copy times for this comparison.

**Windows depth transitions, rejected.** Keeping the writable depth view for tests with writes disabled when the depth surface remained in DEPTH_WRITE after binding shader resources gave 26.31 versus 26.70 ms/frame with instrumentation. With R32 typeless allocations in both modes and instrumentation off, alternate every 240 frames from 4,561 to 8,400, reversing the order halfway. Both modes averaged 25.19 ms (39.70 FPS) across 1,920 frames each.

**Windows R32 float feedback in the launcher, current.** Two native docked runs averaged 40.42 and 42.07 FPS across frames 3,241–5,160 including the cinematic. Movement (3,961–4,200) reached 37.71 and 38.54 FPS, followed by 39.35 and 40.72 FPS over the last 960 frames. The worst 120-frame window P95 was 38.27 and 33.20 ms. Both runs showed the lit cave after movement. The 16.67 ms target remains open.

**Windows read-only UAV ordering, open.** At frame 4,800, 152 repeated UAV bindings used unmodified storage in a graphics draw with no writable or atomic storage bindings. Omitting those barriers in alternating 240-frame windows from 4,561 to 6,480 reduced GPU span from 21.98 to 21.63 ms while time between lists rose from 2.20 to 2.51 ms. Mean frame time fell from 25.41 to 25.12 ms and mean window P95 from 26.73 to 26.68 ms. This instrumented trial did not change the launcher.

**Windows UAV ordering without instrumentation.** Across frames 4,561–8,400, alternate every 240 frames and reverse the order halfway. The original and reduced barrier paths averaged 39.69 and 40.24 FPS in the first half, then 39.61 and 40.86 FPS in the second. Mean frame time fell from 25.22 to 24.66 ms. The mean window P95 fell from 26.75 to 26.66 ms but the worst window rose from 28.86 to 30.40 ms.

**Windows upload cache experiments, rejected.** With reduced UAV barriers, four alternating configurations on frames 4,561–6,480 averaged 25.01 ms with the original maps, 25.03 ms with a node pool, 24.84 ms with insertion hints from missed lookups and 25.06 ms with both. The small change from insertion hints varied between repeats.

**Windows UAV ordering in the launcher, current.** Two native docked runs averaged 41.14 and 42.65 FPS over frames 3,241–5,160 including the cinematic. During movement (3,961–4,200) they reached 38.66 and 39.86 FPS versus 37.71 and 38.54 previously. The last 960 frames averaged 39.70 and 41.35 FPS. The worst window P95 fell from 38.27 and 33.20 ms to 35.44 and 32.52 ms. The opening cave still misses the 16.67 ms target.

**Windows stone doorway route, current.** Hold forward for 24 seconds from present 3,960 in a fresh isolated account. At 6,600 walk forward for 3.1 seconds, stop at the stairway, then walk forward for two seconds. Steer diagonally left toward the lower doorway for 1.2 seconds and forward for another 2.1 seconds. Advance the dialogue with A. Wait for the save icon to disappear and exit normally. The next launch can load slot 00 by confirming Continue, the slot and Load. Use a separate copy of this checkpoint for each trial. The menu displayed 1970-01-01 for this save, an open date issue. Reloading restored the correct scene.

**Windows game speed at the stone doorway.** With host and GPU timing on at native docked resolution, the stationary camera over 960 intervals from present 3,961 to 4,921 after reloading measured 23.814 s wall and 23.783 s game time. Forward and backward movement over the next 480 intervals measured 12.299 s wall and 12.273 s game time. The corresponding presentation windows averaged 40.30 and 39.04 FPS. The window ending at 5,400 reached 50.83 ms P95 despite no new pipeline builds.

**Windows doorway hitch trace, open.** Load the isolated checkpoint with A at presents 960, 1,200 and 1,440. Walk forward and back for 2.3 seconds each at 3,120 and 3,240, repeat at 3,480 and 3,600 and move forward for six seconds at 3,960. Over 2,641–4,560, the hitch trace contained ten intervals of at least 35 ms. Frames 3,833 and 2,805 took 71.04 and 67.28 ms, including 42.12 and 44.05 ms of address waits. Neither built a pipeline. In a separate wait-chain trace all 922 yield records of at least 1 ms across the full run came from scheduler handoff attempts for mode -1. The longest presenter wait in the selected range was 48.1 ms for the main thread. Signal to return took under 0.1 ms. The trace adds overhead and does not establish that every long interval has this cause.

**Windows repeated short polls, rejected.** On the stone doorway route, give a thread another 50 microseconds of short polls once it has handed off and a millisecond has passed since the previous poll window began. Over frames 2,641–5,760 in original, trial, trial, original order, mean intervals were 24.39, 24.22, 24.00 and 24.14 ms. Each policy had 29 frames of at least 35 ms in 6,240. The worst frame rose from 77.10 to 92.40 ms. Keep the existing policy. These runs include hitch timing and periodic captures.

**Windows timed command submissions, rejected.** At the stone doorway, alternate four policies every 240 frames over frames 2,881–4,800 in order A B C D B A D C. The six existing draw thresholds averaged 23.98 ms/frame. Checking elapsed recording time every eight draws with budgets of 800, 1,050 and 1,250 microseconds averaged 23.93, 23.15 and 23.31 ms. The middle budget cut GPU gaps between lists from 2.52 to 1.01 ms. Without GPU timing in the opening cave, alternate the original and middle policies over frames 4,561–8,400, reversing the order halfway. FPS went from 40.21 to 40.09 and the worst 120-frame P95 rose from 27.16 to 30.80 ms.

**Windows binding costs, rejected changes.** With the same doorway sequence, restricting eligible attachment reads to the pixel stage for color, depth or both gave 23.86, 23.68 and 23.79 ms/frame against 23.96 ms with all stages. The original included one 24.82 ms window. In a separate trial, checking the selected DXIL variants for unused support buffers and omitting both vertex and pixel bindings where unused cut sampled root CBV calls from 3,222 to 1,185 per frame. Sampled binding cost fell from 0.51 to 0.44 ms but frame time went from 23.86 to 23.87 ms.

**Windows feedback scope, rejected changes.** At the stone doorway on frame 3,240 the two known vertex modules queried dimensions. Every other traced feedback binding had a Sample or Load in its HLSL. Across the same four-policy windows, the original, dropping targets with all channels masked, updating only dirty mip levels after a full snapshot and doing both averaged 23.68, 23.71, 23.79 and 23.67 ms/frame. All four measured 28 copies per frame. Combined feedback cost fell only from 2.795 to 2.762 ms.

**Windows draw timings, open.** On frame 3,220 during movement toward the doorway, draw 763 with fragment module `2337417158a6a0bb` took 1.118 ms. Its generated HLSL has seven Sample calls, four GatherRed calls and one SampleLevel call. Draw 773 with `ded7850ff9ae9bea` took 0.766 ms out of 0.923 ms for its 22 draws. These are single-frame measurements with GPU timestamps enabled.

**Windows recurring draw timings, rejected shader changes.** At the doorway, sample every twelfth frame from 2,881 through 4,800 and sum draws by fragment module within each sampled frame. Match the live DXIL byte for byte to the unmodified compilation before replacing it. For `ded7850ff9ae9bea`, median GPU time across the two original windows per policy was 0.151 ms for each control and 0.151 and 0.158 ms with HLSL branch flattening. The large draw was intermittent. It exceeded 0.1 ms in 59 of 160 samples with vertex module `42cd5e9e588f291a`. For `2337417158a6a0bb`, the original already used early depth tests. In a second run its median was 1.170 ms, versus 1.168 ms without the attribute at each of DXC O3, O1 and O2. The latter O2 and O3 binaries matched. Each policy had 40 samples. Keep the installed shaders.

**Windows moving camera GPU profile, open.** Load the doorway checkpoint through the launcher with GPU and hitch timing. Alternate forward and back for 2.3 s each at frames 3,120, 3,240, 3,480 and 3,600. Hold forward for 6 s at 3,960. Link passed the doorway and stopped against the right wall. From frame 2,664 time each draw on every 48th frame. Group the timestamp pairs by fragment module. The four intervals below include 10, 18, 12 and 25 sampled frames. Frame intervals use all frames. Individual GPU timestamps add overhead and include pipeline stalls, so use them to locate work only.

| Frames | Mean frame ms | Sampled GPU span ms | Draws ms | List gaps ms | Feedback ms | Draws with `607bd409ec4ee6e4` ms | Draws with `2337417158a6a0bb` ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| 2,641–3,120 | 24.93 | 22.40 | 14.58 | 2.64 | 2.92 | 1.00 | 1.17 |
| 3,121–3,960 | 25.70 | 22.75 | 15.02 | 2.54 | 3.01 | 1.28 | 1.17 |
| 3,961–4,560 | 24.57 | 22.59 | 14.16 | 2.76 | 3.38 | 1.68 | 1.13 |
| 4,561–5,760 | 25.00 | 23.47 | 14.46 | 3.34 | 3.48 | 1.86 | 1.13 |

The final interval averaged 21.26 ms GPU span over all frames. The constant-color group grew from 353 to 415 draws per sample. A change to that group needs a moving-camera check including the far side of the doorway.

**Windows feedback costs while walking, open.** On a separate doorway run, sample snapshot copies every 96 frames starting at 2,736. Group the GPU timestamp pairs by the fragment program bound at the copy. Over 13 samples through frame 3,960, copies for `fcd1a8d9b3189c36` took 1.90 of 2.86 ms/frame. Over 12 samples from 4,561 through 5,760 they took 2.30 of 3.45 ms/frame. In the latter interval these draws accounted for 96 RGBA8 and 48 R32 copies, all 1920×1080. The union of draw scissors since each previous snapshot covered the full target. Scissors alone cannot narrow those copies. The gaps after draws 192 and 300 averaged 1.31 and 1.10 ms in the first interval and 1.00 and 1.42 ms in the last.

**Windows six-list thresholds, rejected.** Repeat the four-policy doorway test. The existing schedule averaged 23.67 ms/frame. Moving the six thresholds to (64, 172, 246, 320, 400, 560), (96, 184, 258, 332, 412, 620) and (144, 216, 288, 360, 440, 680) gave 24.03, 24.41 and 24.22 ms. The last schedule reduced gaps between lists from 2.32 to 1.98 ms but delayed the first submission from 0.54 to 0.74 ms on sampled frames.

**Windows sampled descriptor cache size, rejected.** At draw 300, sampled conflicts fell from 15.81 with 512 entries to 0.06 with 4,096 entries. CPU time from segment start to this draw changed from 3.41 to 3.38 ms. Across 480 frames per policy, mean frame time was 23.96, 23.93 and 23.96 ms at 512, 1,024 and 4,096 entries, and 24.18 ms with a multiplicative hash at 4,096 entries.

**Windows descriptor tables, instrumented.** In the four-policy doorway run with 1,091 to 1,094 indexed draws per frame, reflected binding cost averaged 3.62 ms originally, 3.47 ms with precomputed table offsets, 3.45 ms with sampler table reuse added and 3.53 ms with both sampler and view table reuse. Mean frame times were 24.49, 23.76, 23.73 and 23.94 ms. The original had one 25.66 ms window, so the full difference cannot be attributed to binding. Keep testing the offsets alone.

**Windows descriptor offsets, open.** Without GPU timing, alternate the original and precomputed layouts over frames 4,561–8,400 of the opening cave using 240-frame windows in order A B B A B A A B, then invert the sequence. The original averaged 40.80 FPS and the trial 40.64. The worst 120-frame P95 rose from 29.90 to 37.78 ms. The standalone candidate passed the Windows GPU pixel and pipeline history tests. In two launcher runs it reached 39.26 and 40.06 FPS during movement and 38.22 and 41.51 FPS afterwards. The first run had a 48.22 ms P95 over frames 4,441–4,560. The second run's worst post-movement P95 was 26.34 ms. The CPU saving has no demonstrated whole-frame benefit yet. Keep the installed launcher on the previous build while investigating the hitch.

**Windows thread priority, rejected.** In an opening cave trace, 10 of 2,040 frames after 4,560 took at least 35 ms. The two longest spent 38.78 and 33.78 ms in address waits. A separate 3,840-frame trace alternated normal priority, raising the presenting thread one step, raising the main thread one step and raising both. In 240-frame windows use A B C D B A D C, then reverse that sequence. Means were 25.53, 25.63, 25.52 and 25.60 ms. There were 8, 10, 5 and 6 frames at or above 35 ms. The small variation in counts does not establish a scheduling improvement.

**Windows small sampled allocations, current.** Walk forward for five seconds at frame 3,960 in the opening cave. In two launcher runs the same 19 texture uploads landed at frame 4,028. Placing 17 eligible images on shared pages reduced allocation time from 5.70 to 2.65 ms and frame time from 40.53 to 37.86 ms. A separate run with the updated dense preset and no override placed 17 of the same 19 images at frame 4,018, spending 3.88 ms allocating them in a 38.26 ms frame. The two explicitly configured runs each had five frames of at least 35 ms through frame 4,560. The improvement is local to allocation bursts.

**Windows texture conversion, measured.** On the same 19-image burst, the host with descriptor offsets and eight-row conversion took 4.75 ms for foreground uploads with 17 placed images. The earlier host with placement took 5.42 and 5.61 ms. The new frame took 39.01 ms including other work. All three runs had the same distribution of dimensions, formats, targets and byte counts. In an isolated ARM64 test with 24 iterations per variant, converting the first level of a 4096×4096 format 70 image in the original Switch layout took 1.17 ms row by row and 0.90 ms in groups of eight rows with prefetch. The synthetic test measures CPU conversion alone.

**Windows launcher with texture and descriptor changes, current.** Two native docked runs without GPU or hitch profiling averaged 40.12 and 39.65 FPS during movement over frames 3,961–4,200 and 40.89 and 40.41 FPS over frames 4,201–5,160. Across those 2,400 frames the previous host and preset averaged 40.25 FPS and the updated combination averaged 40.49 FPS. Mean 120-frame P95 went from 27.03 to 26.89 ms and the worst window went from 33.92 to 34.66 ms. The change is small compared with run-to-run variation. Both runs showed the cave lighting after movement and logged controller input and non-silent audio. The 16.67 ms target remains open.

**Windows texture registration, measured.** Reload the stone doorway and hold the camera still. Alternate policies in 240-frame windows A B B A B A A B over frames 2,881–4,800. Overlapping only fresh non-target initialization and descriptor registration moved the mean from 23.85 to 23.72 ms. Including new color targets moved it from 24.58 to 23.57 ms. A repeat with wait tracing measured 24.88 and 24.00 ms. The presenting thread logged 12 and 4 address waits above 10 ms, respectively. GPU span remained close at 21.24 and 21.18 ms.

**Windows launcher registration test, current.** At native docked resolution, walk forward for five seconds at frame 3,960 of the opening cave. Two runs with overlapping registration reached 42.24 and 41.49 FPS during movement and 41.87 and 42.11 FPS afterwards. Across frames 3,961–5,160 of both runs the combined rate increased from 40.49 to 41.96 FPS. Mean 120-frame P95 fell from 26.89 to 26.19 ms and the worst window fell from 34.66 to 32.41 ms. The comparison uses separate launches. The earlier host ran with the old launcher log display. The 16.67 ms target remains open.

**Windows default registration preset, verified.** With no registration override, the launcher selected the native view and the dense preset. The same opening cave route reached 42.44 FPS in motion and 41.91 afterwards, averaging 42.02 FPS over frames 3,961–5,160. The mean and worst 120-frame P95 were 25.67 and 29.85 ms. The captures showed the lit scene, and the log recorded movement input and non-silent audio. This short run does not cover outdoor traversal.

**Windows feedback destination reuse, rejected.** At the stationary doorway alternate policies A B C D B A D C over 240-frame windows starting at frame 2,881. For single-slice, single-mip color snapshots compare the current CopyResource path, CopyTextureRegion, a separate destination per copy, and both changes. GPU copy times were 2.85, 2.85, 2.83 and 2.81 ms per frame. Whole-frame means were 23.32, 23.27, 23.73 and 23.28 ms. Keep the existing destination reuse.

**Windows worker handoff, rejected.** In the doorway hitch trace, during the 48.1 ms presenter wait at frame 3,554, the three workers logged 12, 13 and 9 scheduler handoffs lasting at least 1 ms. To test the handoff itself, alternate SwitchToThread and Sleep(0) for mode -1 after the existing short poll budget. At the stationary doorway repeat A B B A B A A B twice in 240-frame windows from frame 2,881 through 6,720. Mean intervals were 23.35 and 23.45 ms. Mean window P95 was 24.55 and 24.78 ms. The trial had five presenter address waits above 10 ms versus two originally, though the longest wait fell from 70.93 to 38.02 ms. Keep SwitchToThread.

**Windows counter costs, measured.** At the stationary doorway, use the four-policy feedback test sequence. The two sampled control frames reported 302 samples-passed counters, 78 top timestamps and six regular timestamps in total. As a diagnostic only, reduce the number of GPU timestamp queries while preserving the counter writes. The original, sharing adjacent same-type queries at the same draw index, sharing adjacent top timestamps within each list and sharing all adjacent same-type timestamps within each list averaged 23.48, 23.38, 23.41 and 23.50 ms. These approximations lose timing boundaries and showed no clear benefit. Keep individual queries. In a separate trace, the eight samples between 3,000 and 4,680 had 158 or 159 completed occlusion queries each. None needed a GPU predicate resolve before the segment readback.

**Windows command list gaps, measured.** On the same route sample every 16 frames from 2,880 through 4,800. Across 121 samples, the first four command lists ended after draws 64, 192, 300 and 448. Median CPU times to record each successive list were 0.52, 1.04, 1.79 and 2.25 ms, including the previous submission overhead. GPU durations were 0.59, 1.05, 1.16 and 5.50 ms, followed by gaps of 0.24, 0.91, 0.98 and 0.01 ms. Resource binding and vertex preparation took 0.51 and 0.41 ms in the third list and 0.64 and 0.34 ms in the fourth.

**Windows compiler profile, measured.** Train LLVM instrumentation on the first 5,160 frames of the opening cave, moving forward for five seconds at 3,960. Compile the D3D12 replay, graphics bridge and Horizon host with the resulting local profile. The two uninstrumented runs averaged 42.89 FPS across frames 3,961–5,160. The profile covers only the opening route. The hottest block by count ran 2,009,701,140 times during training. Its IR compared individual driver bytes in resource binding. At the stationary doorway in the four-policy sequence, original, bulk comparison, caching storage inputs and base instance, and checking that cache against regenerated bytes took 3.42, 3.25, 3.24 and 3.45 ms/frame in resource binding. The corresponding frame times were 23.15, 22.97, 23.08 and 23.44 ms. No cache mismatches occurred. Keep the simpler bulk comparison.

**Windows vertex copy widths, measured.** Repeat the four-policy test with the original code, bulk driver comparison alone, fixed-width copies for unaligned vertex attributes alone and both. Mean frame times were 23.31, 23.12, 23.21 and 23.14 ms. Vertex conversion fell from 0.365 to 0.325 ms with fixed widths alone. Keep the existing vertex copies since adding the specialization to bulk comparison did not improve overall frame time.

**Windows driver block comparison on the launcher route, open.** Two original runs around two bulk-comparison runs averaged 42.36 and 42.61 FPS respectively over frames 3,961–5,160. Movement reached 42.44 and 42.12 FPS originally and 41.71 and 40.99 with the change. After movement the rates were 41.91 and 42.86 originally and 42.79 and 43.09 with the change. Mean 120-frame P95 went from 25.31 to 25.38 ms, worst from 29.85 to 33.06 ms. Retain the previous installed binary pending stronger movement results. Separately, at the stationary doorway caching the last native pipeline per shader pair moved draw setup time from 0.834 to 0.806 ms and mean frame time from 23.12 to 23.05 ms. Leave the pipeline lookup unchanged.

**Windows recycled color clears, rejected.** Sample the first use of single-level, single-slice recycled targets every 120 frames at the stationary doorway from 2,881 through 3,361. In each sample 19 of 20 targets received a full clear, including three at 1920×1080. The remaining 240×135 target received a partial clear. Defer the initial zero until first access and elide it only on a full color clear. In 240-frame windows A B B A B A A B over 2,881–4,800, mean frame time went from 22.94 to 23.03 ms. GPU spans averaged 20.38 and 20.40 ms. Keep immediate clears and the first-copy pixel regression test.

**Windows fourth command list, measured.** At the stationary doorway hold the first three thresholds at 64, 192 and 300, and the sixth at 780. Compare fourth and fifth thresholds of (448, 520), (336, 448), (372, 448) and (408, 448) in 240-frame windows A B C D B A D C over frames 2,881–4,800. Mean frame times were 22.91, 22.67, 22.58 and 22.74 ms. The (372, 448) pair cut the median GPU gap after draw 300 from 0.93 to 0.20 ms. After crossing the doorway, the same pair added a mean 0.55 ms GPU gap after draw 448. On the moving camera route, repeat the sequence every 960 frames in 120-frame windows through 5,760. Using final three thresholds (448, 520, 780), (372, 520, 780), (372, 480, 672) and (360, 448, 608) gave 42.44, 43.10, 42.60 and 42.96 FPS with GPU profiling. Draw counts differed across windows. Test the second policy without profiling.

**Windows support buffer scale, rejected.** The host writes 1.0 to the scale rows starting at c12. Verify the unmodified shaders against the installed DXIL byte for byte, then compare replacing the corresponding scale reads with 1.0 in four pixel shaders. Alternate every 120 frames on the moving camera route from 2,881 through 5,760 and sample every sixth frame. For `ac58fc18eda5f387`, median GPU time fell from 0.5440 to 0.5311 ms. The other medians changed from 0.5916 to 0.5917 ms for `24e19d5959e8769d`, 0.4448 to 0.4506 ms for `956c2c073ac2bfd4` and 0.2539 to 0.2541 ms for `9a5e3335514e4cbb`. Each median had 240 samples. The original reached 42.99 FPS versus 42.79 for the trial. Keep the installed shaders.

**Windows fourth submission without GPU profiling, measured.** Repeat the moving camera route twice, comparing only the fourth threshold of 448 (A) or 372 (B). Use 120-frame windows in order A B B A B A A B three times over 2,881–5,760 and swap A and B on the second run. The paired means were 43.87 and 44.20 FPS. Mean window P95 fell from 24.20 to 23.85 ms and the worst window fell from 26.23 to 25.12 ms. Only 13 of 24 pairs favored B, with a median saving of 0.05 ms. Through 4,080 the rates were 43.82 and 43.85 FPS. Over 4,081–5,760 they were 43.91 and 44.46 FPS. Both captures showed the far side of the doorway.

**Windows fourth submission in the opening cave, rejected.** With the fourth threshold fixed at 372 and bulk driver comparison enabled, two uninstrumented runs through the launcher reached 42.07 and 42.77 FPS during movement and 42.47 and 42.63 afterwards. Frames 3,961–5,160 averaged 42.52 FPS versus 42.36 on the installed host. Mean window P95 rose from 25.31 to 25.55 ms and worst from 29.85 to 32.32 ms. These launches include both changes, so the difference cannot be attributed to the schedule alone. The small doorway gain did not justify changing the default.

**Windows opening cave streaming, measured.** Hold forward for five seconds at present 3,960 on the launcher route. A batch of 19 matching texture descriptions took 3.17 ms to allocate with the old page limit. With spare pages and the larger limit it took 0.65 and 0.58 ms in two instrumented runs. Upload time remained 4.83–5.36 ms. In two runs that registered the same two compute programs together, 24 pipeline hits cost 55.33 ms at frame 4,067 with live registration and 0.70 ms at frame 4,055 with history lookup at frames 327 and 335. The respective frames took 81.50 and 25.93 ms. This event varies by route. Two later 67 ms frames spent over 40 ms each in guest address waits with no pipeline hits.

**Windows compute history on the launcher route, current.** Compare two launches per configuration without hitch tracing over frames 3,961–5,160 at native docked resolution. The prior host averaged 42.36 FPS. Including both larger sampled allocations with spare pages and compute lookahead gave 41.91 FPS and raised mean window P95 from 25.31 to 26.05 ms. Revert the page changes. With compute lookahead and the earlier driver block comparison, movement reached 42.15 and 42.57 FPS and the following windows reached 43.12 and 42.84 FPS. Combined throughput was 42.85 FPS. Mean P95 across 120-frame windows fell to 25.05 ms while the highest P95 rose from 29.85 to 30.08 ms. The small average difference includes run variation and both code changes. The 16.67 ms budget remains open.

**Windows feedback transitions, rejected.** At the stationary stone doorway, 19 of 21 single-slice, single-mip color copies per sampled frame already started in render-target state. Two started in shader-read state. Alternate four policies over frames 2,881–4,800 as in the feedback destination test. Restoring the source directly to render-target state, batching both post-copy transitions, and doing both took 22.98, 23.09 and 23.34 ms/frame versus 23.38 originally. The copies themselves took 2.82–2.84 ms.

To test the difference over a longer run, let the next use transition the source out of copy-source state. Repeat A B B A B A A B twice with 240 frames per window from 2,881 through 6,720, A restoring the original state. Mean frame time fell from 23.095 to 22.987 ms but the median of window means rose from 22.953 to 23.005 ms. CPU fence waits were 11.008 and 11.019 ms. GPU spans minus the measured gaps between command lists were 18.349 and 18.303 ms. Keep the existing transitions. Even eliminating all measured list gaps would leave the GPU span over budget at this camera.

**Windows doorway vertex workload, measured.** In a diagnostic host, bracket each sampled draw with a D3D12 pipeline statistics query and resolve the results after the segment. Use invocation counts only. Per-draw queries change GPU timings. Sample every 480 frames from 2,880 through 4,800 while stationary. Of 639,757 mean vertex invocations, 307,900 used vertex module `7134697f0716c7e6` with fragment module `607bd409ec4ee6e4`. These 288 draws recorded zero pixel invocations. The vertex module consumes XYZ from one attribute and outputs position.

Repeat the moving camera GPU profile with statistics every 240 frames from 2,880 through 5,760. At frame 2,880 the same pair accounted for 307,900 of 632,579 vertex invocations. At 4,320 it accounted for 1,160,528 of 1,482,104, including 954,152 from 92 draws with a 12-byte stride. Total pixel invocations fell from 26.44 to 25.36 million. The pair still accounted for 1,160,528 vertex invocations at 5,760.

In a second walk at frames 4,320 and 4,800, compare vertex and index ranges, base vertex, index type, attachment slices and uniform prefixes on draws with at least 20,000 indices. Seven large ranges with 47,952 to 197,280 indices each appeared twice, writing depth slices 2 and 3 with different hashes of the first 176 bytes of vertex uniform slot 1. Those hashes also differed across the two frames. Geometry identity alone cannot justify skipping a draw or reusing previous depth. Any optimization of this group must preserve both projections.

**Windows position reuse after the doorway, measured.** On the moving camera route at frame 4,320, the largest three 32-bit index ranges reached indices 144,201, 83,416 and 79,618. Their distinct 12-byte positions numbered 37,514, 22,491 and 22,379. The depth vertex shader has one XYZ input and no vertex ID. In alternating 240-frame windows starting at 4,561, the six draws together still consumed 885,072 indices and produced 295,024 clipped primitives. Vertex invocations fell from 614,826 to 492,576. Per-draw queries perturb timing, so use the counts for attribution.

In the diagnostic host, preparing all three meshes at once took 5.41 ms. Spreading construction over the fence waits at frames 3,201–3,203 took 1.82, 3.01 and 1.74 ms respectively. With per-draw queries off, alternate A B B A B A A B twice over frames 4,561–8,400, A using the original inputs. Mean frame times were 23.243 and 23.063 ms, GPU spans excluding command list gaps were 18.496 and 18.382 ms, and mean 120-frame P95 values were 24.83 and 24.40 ms. A shorter repeat with shader signature and layout checks gave 23.104 and 23.061 ms. This measures the specific position-heavy view. Both depth slices remain necessary.

**Windows compact position admission, experimental.** In two launcher runs per configuration at native docked resolution, frames 3,961–5,160 averaged 42.85 FPS with compaction disabled, 41.13 when building immediately and 42.73 after requiring 80 consecutive presents. Mean P95 across 120-frame windows was 25.34, 27.81 and 25.47 ms respectively. In an instrumented opening run, immediate admission built 12 meshes and had no hits after 4,080. The later long frames cannot be attributed to compressed draws from that evidence. Leave the option off by default.

On the separate doorway walk, the admission threshold reduced builds from 15 to 11. Both modes used six compact draws per frame throughout frames 4,201–5,160. The last 120 intervals with the threshold measured 2.8022 s wall and 2.8026 s game time. The observed construction cost of about 6.6 ms per group and savings of about 0.08 ms per frame informed the 80-present threshold.

**Windows feedback coverage after the doorway, measured.** In a trace at frame 4,320, the ten draws with fragment module `fcd1a8d9b3189c36` split into groups of 3, 3, 3 and 1. Each group refreshed two RGBA8 textures and one R32 texture at 1920 by 1080. The first three groups shared a samples-passed interval with earlier draws. Split at each group and sample every 60 frames over 240-frame windows A B C D B A D C from 4,561 through 6,480. In each of the 24 samples for B, C and D, the first interval had zero samples and the other two had nonzero samples.

| Diagnostic mode | Mean frame ms | GPU span ms | Feedback ms |
|---|---:|---:|---:|
| A Original | 23.253 | 20.727 | 3.417 |
| B Split queries | 23.483 | 20.828 | 3.428 |
| C Also resolve on GPU | 23.337 | 20.802 | 3.428 |
| D Also predicate copies | 22.867 | 20.242 | 2.920 |

**Windows feedback coverage in the launcher, current.** Run the same native docked host with the switch on and then off. Over frames 2,641–5,160 of the moving camera route, enabling it raised throughput from 42.82 to 44.12 FPS. Mean feedback cost fell from 3.102 to 2.520 ms, GPU span from 20.775 to 20.080 ms and mean 120-frame P95 from 24.91 to 24.20 ms. Frames 4,201–5,160 after crossing the doorway reached 44.30 versus 42.84 FPS. The last window measured 2.7191 s wall and 2.7167 s game time with predication. The camera positions differ slightly at the wall. The synthetic test verifies the guest sample count, visible and empty draws and a subsequent clear.

On the separate opening cave launcher route, two runs without GPU tracing averaged 43.03 FPS over frames 3,961–5,160 versus 42.85 on the prior host. Movement was slower at 41.99 and 41.62 FPS versus 42.15 and 42.57. The following 960 frames reached 43.25 and 43.44 FPS versus 43.12 and 42.84. Mean window P95 rose from 25.05 to 25.12 ms and worst window P95 from 30.08 to 33.32 ms. This leaves opening movement and the 16.67 ms budget open.

**Windows descriptor copy batches, measured.** After walking through the stone doorway, keep the camera fixed over frames 4,561–6,480. Alternate A B C D B A D C every 240 frames with GPU timing. Copy reflected views and samplers after each draw or dispatch (A), after accumulating at least 64 (B) or 512 (C) descriptors, or at the end of the command list (D). Flush all batches before a texture blit, descriptor heap change or submission. The four policies averaged 23.40, 23.29, 22.67 and 23.03 ms/frame. For A and C, resource binding averaged 3.24 and 3.12 ms and gaps between GPU lists averaged 2.23 and 2.06 ms. Those differences explain only part of the observed frame time change.

Repeat A C C A C A A C and then invert the order over frames 4,561–8,400. With GPU timing, A and C reached 44.27 and 44.47 FPS. With GPU timing disabled they reached 43.76 and 43.53 FPS. In that run, C reduced mean binding time from 3.30 to 3.25 ms but the worst 120-frame P95 rose from 25.61 to 36.26 ms. C won three of eight adjacent pairs and tied one at log precision. The full interval took 87.99 s wall and 87.97 s game time. The earlier movement from frames 3,961–4,560 used A only and reached 42.77 FPS. Keep per-draw copies in the launcher.

**Windows commands between draws, measured.** On the moving camera route bracket individual non-draw commands with GPU timestamps every 60 frames from 2,640 through 5,160. Over 43 samples the mean per frame was 0.814 ms for 20.5 dispatches, 0.308 ms for 199.9 counter reports, 0.018 ms for 50.5 color clears and 0.002 ms for 13.7 depth or stencil clears. Each sample had one buffer copy. Its median was 0.020 ms. At frame 3,480 after draw 869 it measured 5.773 ms, with all other samples below 0.028 ms. Timestamps include stalls at command boundaries. The single spike does not establish a recurring copy cost.

**Windows storage transitions, measured.** On the moving camera route compare 240-frame windows A B C D B A D C after crossing the doorway over frames 4,561–6,480. With GPU timing, the original, automatic buffer decay, adding promotion for uploads, and also batching readback barriers took 22.24, 22.53, 22.28 and 22.14 ms/frame. From A to D, GPU span excluding gaps fell from 17.32 to 17.03 ms and gaps rose from 2.28 to 2.48 ms. Without GPU timing, repeat A D D A D A A D and its inverse through frame 8,400. Throughput rose from 44.62 to 44.79 FPS. D was faster in six of eight pairs. Mean 120-frame P95 fell from 23.77 to 23.61 ms and worst P95 rose from 24.95 to 25.08 ms. The 3,840 intervals took 85.891 s wall and 85.888 s game time.

In a separate four-policy run, A and D took 22.78 and 22.66 ms. Moving independent small uploads into a command list ahead of their consumers took 22.74 ms with promotion and decay, or 22.64 ms with readback batching as well. In the latter case gaps grew from D's 2.24 to 2.49 ms. Keep uploads inline.

**Windows storage transitions in the launcher, measured.** Compare two opening cave runs per build at native docked resolution without GPU timing. Moving forward over frames 3,961–4,200 reached 42.84 and 43.81 FPS versus 41.99 and 41.62 previously. Over the next 960 frames the new build reached 43.01 and 43.68 versus 43.25 and 43.44. Across both runs and both intervals throughput rose from 43.03 to 43.34 FPS, mean 120-frame P95 fell from 25.12 to 25.02 ms and worst P95 fell from 33.32 to 31.56 ms.

With GPU timing on the moving camera route from 2,641 through 5,160, throughput was 44.19 versus 44.12 FPS. Mean window P95 fell from 24.20 to 24.02 ms. Frames 3,961–4,200 reached 45.25 versus 44.15 FPS, then 4,201–5,160 reached 43.87 versus 44.30. Camera positions vary slightly. Mean GPU span was 20.07 ms including 2.21 ms between command lists. The last 120 intervals took 2.7225 s wall and 2.7227 s game time. The gains are small compared with run-to-run variation and the gap to 16.67 ms remains open.

**Windows depth draws without a pixel shader, rejected.** The ordinary DXIL for fragment module `607bd409ec4ee6e4` only stores four constant color components. The alpha-test variant can discard. Verify the ordinary module byte for byte, then alternate the original and a pipeline without a pixel shader for depth draws with all color writes disabled and no alpha test. Use 240-frame windows A B B A B A A B and the inverse from 4,561 through 8,400 after crossing the doorway. Every 480th frame in the interval had 383 eligible draws, all with zero color attachments. With GPU timing, the two policies reached 44.50 and 44.51 FPS, with GPU spans of 19.89 and 19.93 ms. Keep the original pipeline.

**Windows shadow layers, measured.** On the moving camera route at frame 4,320, draws with vertex module `7134697f0716c7e6` and 120,948, 197,280 and 124,308 indices each draw twice. They use different view transforms and layers 2 and 3 of the same 400 by 400 depth target. They have no color attachments, enable depth writes and count samples. In a separate diagnostic run, sample the first 176 bytes of the view uniform every 120 frames. The hashes for these two layers changed between each sample from 4,080 through 4,680 and then held through 5,040.

For these six draws, project the three-component positions with the model, view and projection rows in vertex uniform slots 4 and 1. At frame 4,320 each layer received 147,512 triangles. Expand each projected bounding box by 0.125 pixel on each side. On layers 2 and 3 respectively, 128,898 and 133,973 boxes contained no pixel center. At 4,800 the counts were 128,971 and 133,232. These CPU estimates alone cannot guarantee identical rasterization on the GPU.

**Windows shadow index filtering, experimental.** In an isolated host, compare the original indices (A) and the subset retained by the 0.125 pixel test (B). Preserve index order. Recheck the vertex and index data and the model and view rows read by the vertex shader. Draw the full mesh on a miss. Alternate 240-frame windows A B B A B A A B and the inverse over frames 5,041–8,880. Both policies incurred index preparation costs. With GPU timing, A and B averaged 44.13 and 44.72 FPS, with GPU spans of 20.09 and 19.79 ms. B won seven of eight pairs. Fourteen of the sixteen B samples at 120-frame intervals used all six filtered draws. Each of those two-layer depth checksums also appeared in the original path. Other draws change the same depth array, so cross-frame hashes alone cannot prove equivalence.

On a second run, use independent GPU occlusion queries on the two subsets whenever rebuilding. Draw both with depth comparison ALWAYS, no depth or stencil writes, no color attachments and face culling disabled. End the guest query first and keep the test queries out of its count. The 108 omitted subsets covered zero samples each. All 108 retained subsets covered samples, ranging from 61 to 409 per draw. Even with a stationary camera, this run rebuilt six lists 18 times from frame 4,920 through 6,240. Do not assume a stable view from the camera position alone.

**Windows shadow index preparation, open.** Repeat the two GPU coverage queries every 120 frames on the moving camera route, retaining the full original draw for the game. All 132 omitted subsets covered zero samples and all 132 retained subsets covered 20–451 samples each. Time the CPU work from clearing the retained indices through copying the input bytes, projecting the vertices and building both subsets. For all six draws together the median across 22 samples was 15.85 ms, ranging from 15.51 to 17.90 ms. This diagnostic also builds the omitted list for validation.

Track the transform rows used by the 197,280-index mesh in both layers each frame. From 3,121 through 4,200 the mesh appeared in 491 frames and the transform pair never repeated on consecutive frames. From 4,201 through 4,560 the longest identical run was 11 frames. From 4,561 through 6,240 there were 100 runs with a median length of 11 frames and a maximum of 196. The stationary throughput comparison excludes the incremental cost of preparation because both policies built indices. Keep the launcher on the full draw path. A viable implementation needs cheaper preparation and a way to verify coverage under changing transforms.

**Windows shadow projection reuse, measured.** Capture the three largest XYZ meshes and the matrix rows for both depth layers over 2,160 complete frames of the moving camera route. On the first 158 frames, ARM64 vector projection of one triangle bound at a time cost 1.25 ms for all six draws and kept 13.6% of the indices with a 0.125 pixel expansion. Groups of eight triangles cost 0.29 ms but kept 74.2%. Of the 158 complete frames from 3,961 through 4,200, none reused all six subsets within a 0.10 pixel displacement bound. All 1,324 complete frames after 4,560 could reuse the six subsets within 0.04 pixel.

Wait for stability and prepare one draw during each fence wait. Alternate the original and filtered indices in 120-frame windows A B B A B A A B and the inverse twice from 2,881 through 6,720. With the bounded projection implementation, frames 4,561–6,720 reached 44.27 and 44.96 FPS respectively. Mean window P95 fell from 24.07 to 23.82 ms. The 108 omitted-subset queries on that interval all returned zero, and the 108 retained queries returned 55–420 samples each. The moving portion did not use the subsets. In a separate offline comparison of 12,960 draws, all 566,188,988 omitted triangles missed the pixel-center grid with at least 0.04 pixel of padding under the original scalar multiply and MAD sequence. That check includes changed matrices and uses the reference projection's 0.05 pixel reserve.

**Windows shadow filtering in the launcher, measured on 1.4.3.** Read the uniforms after resource binding so the second layer uses its own transform. With GPU timing off, alternate original and filtered draws in 240-frame windows A B B A B A A B and the inverse over frames 4,801–8,640. All eight adjacent pairs improved. The steady view omitted 787,830 indices across six draws per frame. Throughput rose from 43.98 to 44.80 FPS, mean window P95 fell from 24.65 to 23.84 ms and the worst window P95 fell from 27.91 to 24.06 ms. Wall and game time advanced 86.510 and 86.511 seconds.

Two separate native 1080p launcher runs per host over frames 3,961–5,160 of the opening averaged 43.34 FPS before and 43.65 FPS after. Mean 120-frame P95 changed from 25.02 to 24.87 ms. The second run was slower than its control. The filter needs a stable view and these runs do not demonstrate a repeatable improvement during movement.

On the doorway route without GPU timestamps, frames 2,641–6,720 ran at 44.89 FPS on the control and 44.23 and 44.78 FPS on two independent candidate runs. Mean window P95 was 23.41, 24.74 and 23.96 ms respectively. The first candidate stopped using the subsets by frame 6,121. The repeat kept all six draws through the last window and advanced 91.114 game seconds in 91.117 wall seconds. The launcher enables this for the measured steady-view benefit. Overall route throughput and frame pacing remain open.

**Windows feedback damage on the moving route, measured.** For fragment module `fcd1a8d9b3189c36` compare the three 1920×1080 source textures immediately before consecutive snapshot groups. Read back the same 32-bit pixels after the segment fence every 240 frames from 2,641 through 5,041. This diagnostic adds copies, so exclude its frame times. The first refresh changed pixels on one of 11 samples (12 pixels), the second on all 11 (22,343–263,965 pixels) and the third on six of ten (310–491 pixels). Counts use the largest of the three targets per refresh. Across the 18 changed groups the bounding rectangle of the union averaged 19.44% of the screen, or 56.94%, 34.03% and 27.00% rounded out to 2×2, 4×4 and 8×8 grids. These are observations after rendering. They cannot bound future writes or justify a fixed scissor.

For the same program in a separate run, time extra region copies before the unchanged conditional copy every twelfth frame from 2,641 through 5,161. Cycle eight modes by frame number divided by twelve modulo eight. Of 211 sampled frames, 201 had three complete refreshes. For the third refresh, the medians per texture were 0.0002 ms for timestamps alone, 0.0017 ms for 128×32, 0.0653 ms for 1280×540 and 0.1758 ms for 1920×1080. Using the existing query predicate on one quadrant and the opposite predicate on the other three took 0.0467 ms, versus 0.1755 ms with all four on the original predicate. The same comparison on a 4×4 grid took 0.0203 and 0.1770 ms. These synthetic masks measure command cost only. They exclude producing tile coverage. In a third run with the original predicate, all 99 post-copy snapshots at the 11 sample points matched their sources byte for byte. Frame-to-frame and run-to-run changes preclude reusing a previous mask.

**Windows GPU feedback tiles, experimental.** In an isolated build, verify the baseline DXIL for `fcd1a8d9b3189c36` byte for byte and instrument that fragment program only. It has no discard or depth output. Use early depth and stencil, combine touched screen tiles across active wave lanes and atomically mark one 64-bit predicate slot per touched tile. Reset the slots at the start of a feedback group. Where the whole-image predicate would apply, predicate one CopyTextureRegion per tile and target. The 4×4 version matched all 99 source images in a separate readback run at the sample points above. This checks snapshots against their current sources, not equivalence of every shader output to the original.

With readbacks removed, compare separate launcher runs with GPU timing on the moving doorway route, frames 2,641–5,160. The control measured 44.89 FPS, 19.73 ms GPU span and 2.52 ms feedback. The 4×4 version measured 45.04 FPS, 19.62 ms GPU span and 2.05 ms feedback. Both averaged 23.47–23.48 ms for 120-frame P95. Before the crossing through frame 3,960, throughput fell from 44.43 to 44.15 FPS. After frame 4,560 it rose from 45.77 to 46.38 FPS. With 2×2 tiles the route measured 44.68 FPS, 19.73 ms GPU span, 2.12 ms feedback and 23.89 ms mean window P95. No separate readback test ran for 2×2. Keep the launcher unchanged. Isolate shader instrumentation cost from copy savings before revisiting this path.

**Windows feedback instrumentation cost, measured.** In one 1080p process alternate four policies in 120-frame windows A B C D B A D C C D A B D C B A from frame 2,641. All share the extra descriptor. A uses the original fragment shader, B marks tiles with full conditional copies, C uses the same marks with tiled copies, D elects the first wave lane and also marks every lane in other tiles. Time the affected draws every twelfth frame. Over frames 4,561–8,400, A through D reached 44.77, 44.60, 46.02 and 45.58 FPS. Mean GPU spans were 19.73, 19.83, 19.12 and 19.18 ms. The affected draws summed to 0.273, 0.293, 0.287 and 0.280 ms per sampled frame. Keep the wave bit mask.

With all GPU timestamps disabled, alternate A C C A C A A C and the inverse, repeated three times from frame 2,641 through 8,400. C won 19 of 24 adjacent pairs. Through frame 4,560 the policies measured 43.06 and 43.86 FPS, then 44.73 and 45.57 FPS. Overall rates were 44.16 and 44.98 FPS. Mean 120-frame P95 fell from 24.56 to 24.31 ms. Worst window P95 increased from 32.48 to 33.18 ms.

**Windows feedback tiles in the launcher, current for 1.4.3.** With the optional variant and native view preset, frames 2,641–6,720 on the doorway route averaged 45.98 FPS, mean window P95 22.93 ms, with 47.43 FPS after frame 4,560. The final 120 intervals advanced 2.5341 game seconds in 2.5352 wall seconds. The six shadow subsets remained in use in the last window. Repeating the snapshot comparison on the integrated code gave 99 identical snapshots on 11 sampled frames, with tile predicates active at every sample.

Two independent launcher runs per version in the opening cave averaged 43.65 FPS before and 42.99 FPS after over frames 3,961–5,160, with mean window P95 of 24.87 ms for both. In a separate same-process A/C comparison on this route without GPU timestamps, the same interval contained four A and six C windows at 43.42 and 43.36 FPS. After the movement settled, over frames 4,561–8,400, the two policies measured 43.16 and 43.81 FPS with mean window P95 of 24.82 and 24.13 ms. C won 14 of 16 adjacent pairs. The opening transition remains variable and sustained 60 FPS is open.

**Windows CPU and GPU progress on the tile host, measured.** On each route sample every 24th frame from 2,641 through 6,001. Record the CPU clock and GPU timestamp after each 16 draws, excluding the measured submission calls and gaps between lists respectively. For the doorway use 141 segments of at least 900 draws. Include 86 such segments from the opening starting at 3,961. To screen six submission boundaries, at each boundary subtract GPU work through the previous boundary from CPU recording time through the current one and include cumulative submission costs. Minimize the maximum across boundaries including the final list. This estimates the part of the critical path outside GPU work. Check selected schedules in live runs because list boundaries also affect driver overhead.

Use 120-frame windows A B C D B A D C C D A B D C B A three times, starting at frame 2,641, for previous segments of at least 900 draws. A uses the original 64, 192, 300, 448, 520, 780. B uses 208, 304, 352, 432, 560, 880 fitted across both routes. C uses 208, 304, 352, 384, 640, 880 for the doorway. D uses 128, 272, 416, 464, 560, 896 for the opening. With GPU profiling on the doorway route, A through D measured 45.17, 46.55, 45.95 and 45.77 FPS respectively. B reduced GPU gaps from 2.55 to 0.85 ms, with frame time falling from 22.14 to 21.48 ms. Starting the first list later consumed part of the gain. Over opening frames 4,561–8,400 the four policies measured 41.68, 41.53, 40.94 and 42.35 FPS. D reduced gaps from 2.60 to 1.93 ms and frame time from 23.99 to 23.61 ms.

**Windows adaptive submission test.** With only frame intervals enabled, alternate A and the profiled schedule in 120-frame windows A P P A P A A P and the inverse, repeated three times from frame 2,641 through 8,400. P uses the joint schedule above from 900 draws and the opening schedule from 1,200 smoothed draws. On the doorway route the profiled schedule won 23 of 24 adjacent pairs, improving throughput from 46.25 to 47.36 FPS and mean window P95 from 23.10 to 22.28 ms. After frame 4,560 the rates were 46.74 and 48.01 FPS. In the opening, all 16 pairs after frame 4,560 improved, from 43.70 to 44.38 FPS overall and 23.89 to 23.74 ms mean window P95. From 4,081 through 8,400 the rates were 43.53 and 44.28 FPS.

**Windows submission plans in the launcher, current for 1.4.3.** With hitch tracing, the integrated native preset selected the 900 row at all sampled starts after frame 4,560 in the doorway run and the 1,200 row at all such starts in the opening run. Frames 2,641–6,720 on the doorway route reached 46.04 FPS with mean window P95 23.05 ms and worst window P95 26.85 ms. Game and wall time advanced 88.612 and 88.613 seconds. The opening measured 42.81 FPS on frames 3,961–5,160 with tracing. With only present intervals enabled, the same opening interval reached 44.99 FPS with mean window P95 23.97 ms in one standalone run. The prior two standalone runs averaged 42.99 FPS and 24.87 ms. Use the paired runs above for attribution. Stable 60 FPS remains open.

**Windows texture coordinate checks, measured on 1.4.3.** The full-screen draw with fragment key `2337417158a6a0bb` took a median 1.139 ms at the stone doorway and 1.158 ms in the opening cave. Sample every 60 frames from 4,561 through 5,941 and exclude one frame per route with an invalid timestamp gap. The shader has 16 DXIL NaN checks. Test eight frequently used fragment programs together, with the original binaries verified byte for byte against the launcher. Compare original checks (A), masking the sign bit (B), shifting it out (C) and comparing the signed bits of the absolute value (D) against the corresponding infinity encoding.

In the opening cave at 1080p, repeat A B C D B A D C C D A B D C B A twice in 120-frame windows over frames 4,561–8,400. Time the affected draws every twelfth frame. Across 80 samples per policy their median combined costs were 5.024, 5.045, 5.048 and 5.050 ms. The instrumented runs averaged 41.26, 41.04, 41.73 and 41.03 FPS. The small whole-frame lead for C did not correspond to lower combined draw time. Keep the original checks.

**Windows compute dispatch and list gaps, experimental on 1.4.3.** In the opening cave sample every 30th frame from 4,561 to 5,160 with separate timestamp pairs around dispatches and compute image transfers. All 20 frames had no compute image copies. Dispatches took a median 0.482 ms combined, including 0.225 ms in `52fe86139d69346d` dispatched once with one thread. Its loop clears consecutive 16-byte records from offset 448. The other buffer accesses use offsets up to 400. Keep the scalar work on lane zero and distribute the clear across 64 threads in one group in an isolated test.

Over frames 4,561–6,480 at 1080p repeat parallel, original, original, parallel four times in 120-frame windows. With 32 samples per mode the dispatch median fell from 0.227 to 0.035 ms. Average GPU span excluding inter-list gaps fell from 18.311 to 18.075 ms, but gaps grew from 1.645 to 1.989 ms. Mean frame time rose from 22.922 to 23.244 ms (43.63 to 43.02 FPS). The parallel version had larger gaps in all eight adjacent pairs. Leave the launcher unchanged. Recheck with CPU recording and list boundary timing before considering this transformation.

**Windows additional command lists, rejected on 1.4.3.** Screen longer schedules using the CPU and GPU progress measurements above for 61 doorway frames after movement. Use a nominal 0.04 ms per early submission. Test the following schedules on the native doorway route in the same 16-window order as the adaptive submission test, repeated three times from frame 2,641. Sample cumulative CPU time from ending occlusion through list submission every 12 frames. This excludes the reset for the next list. Use all 120-frame windows for FPS, frame intervals and GPU gaps.

| Early submission thresholds in draws | FPS through 4,560 | FPS 4,561–8,400 | Mean window P95 after movement (ms) | GPU gaps after movement (ms) | Sampled CPU submit time after movement (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| 208 304 352 432 560 880 | 45.21 | 47.08 | 22.85 | 0.884 | 0.260 |
| 192 256 320 352 384 672 816 896 | 44.39 | 46.15 | 23.64 | 1.431 | 0.313 |
| 160 224 288 320 352 384 592 784 848 912 | 44.21 | 46.63 | 23.22 | 1.704 | 0.347 |
| 160 208 256 304 320 352 384 624 784 816 848 912 | 43.81 | 46.35 | 23.43 | 1.821 | 0.383 |

Earlier boundaries reduced the first gap but increased subsequent gaps. GPU span excluding gaps also grew from 16.22 ms with six early submissions to 16.60 ms with twelve. Keep the installed six thresholds.

**Windows CPU costs before the third submission, measured.** Enable binding and input cost measurement and sample at segment start and before each early submission every 16 frames. For 38 frames at the stone doorway from 4,561 through 5,160 the median time through draw 352 was 5.471 ms, including the first two submissions and sampling overhead. Median uploads were 5.285 MiB. Reflected binding accounted for 1.724 ms including 0.751 ms of sampled views. Vertex preparation took 0.903 ms, with 0.306 ms in signed packed inputs. For draws 305–352 alone the median binding cost was 0.683 ms including 0.412 ms of sampled views. These timings include per-binding CPU timestamp calls and cannot predict the uninstrumented cost directly.

**Windows sampled view collisions, measured.** Over doorway frames 2,641–6,480 repeat the four-policy adaptive submission test order twice, keeping the installed submission policy fixed. Compare the original 512 slots (A), 8,192 slots (B), reusing null texture descriptors by dimension (C) and both changes (D). Count a collision when a lookup finds a different address in a slot populated in the same segment. Sample every 16 frames on segments with at least 900 draws in the preceding frame. A and B averaged 126.5 and 1.0 collisions per sampled frame, yet still created 316.5 and 314.7 sampled texture descriptors. No null descriptors were requested in 239 sampled frames. Mean frame times for A through D were 22.285, 21.809, 22.102 and 22.192 ms with sampling enabled. The null path was inactive even for D, so the difference between B and D needs a more controlled comparison. Look at first use in each segment.

**Windows retained texture views, experimental.** Alternate transient and retained CPU descriptors in the order A B B A B A A B B A A B A B B A three times in 120-frame windows starting at frame 2,641. Use the native doorway route with GPU timing. Aging slots by sampled binding invalidation yielded only 4.3 hits per sample through frame 4,560 outside window boundaries. With an independent segment counter, sample every twelfth frame excluding window boundaries through frame 8,400. Retention averaged 236.2 hits and 2.2 fills per sample. Binding cost fell from 3.393 to 3.195 ms, mean window P95 from 23.363 to 23.142 ms and frame time from 21.705 to 21.490 ms (46.07 to 46.53 FPS). Retention won 17 of 24 adjacent pairs. FPS was 44.37 and 45.13 through frame 4,560 and 46.98 and 47.27 thereafter.

**Windows retained views in the opening cave, measured on 1.4.3.** With GPU timestamps off, compare the integrated host with retention disabled and enabled in separate runs. Over frames 3,961–6,000 the two runs averaged 43.03 and 43.24 FPS. Over frames 4,561–6,000 they averaged 43.15 and 42.86 FPS even though resource binding fell from 3.527 to 3.415 ms. The final 120 intervals with retention advanced 2.7370 game seconds in 2.7376 wall seconds.

To control for run variation, switch only the lookup at each segment start using the same A/B schedule as the doorway test. Keep GPU timestamps off. Over frames 4,561–8,400, binding fell from 3.551 to 3.326 ms, mean frame time from 23.251 to 22.980 ms (43.01 to 43.52 FPS) and mean window P95 from 25.079 to 24.673 ms. Of 16 adjacent pairs, retention won 12 on mean time and 10 on P95. The effect is small compared with the remaining gap to 16.67 ms.

**Windows retained views in the launcher, current for 1.4.3.** The dense preset enables retention. Set `DM_D3D12_RETAIN_SAMPLED_VIEWS=0` for a comparison. On the stone doorway route with hitch tracing and no GPU timestamps, the prior and integrated launcher runs over frames 2,641–6,720 averaged 46.04 and 46.63 FPS with binding costs of 3.400 and 3.137 ms. Over frames 4,561–6,720 they averaged 46.73 and 47.86 FPS, with mean window P95 of 22.65 and 22.32 ms. These are individual runs. The integrated host advanced 2.5017 game seconds in 2.4990 wall seconds in the final window. Both routes submitted non-silent audio and recorded input. Sustained 60 FPS remains open.

**Windows smaller geometry snapshots, rejected.** On the native doorway route after enabling retained texture views, test an additional 16 MiB upload page for vertex and index ranges below 64 KiB. Compare every source byte to a CPU copy before reuse. Changed ranges still upload to transient storage. In 120-frame windows over frames 2,641–8,400 repeat the adaptive submission test order three times with fixed launcher submission settings and GPU timestamps disabled. Compare the original (A) with minimum sizes of 4, 16 and 1 KiB (B, C and D). The four modes averaged 8.96, 5.54, 6.76 and 5.12 MiB uploaded per frame, but vertex preparation took 1.403, 1.602, 1.525 and 1.702 ms. B averaged 222 hits covering 3.41 MiB in samples every twelfth frame. Mean FPS was 46.02, 45.88, 45.83 and 45.70. Keep the 64 KiB write-watch threshold and transient uploads below it.

**Windows ARM64 upload copy, rejected.** Use the smaller geometry snapshot test schedule above without changing the geometry cache. Compare the ordinary staging copy with a NEON loop copying 128 bytes at a time, then with the same loop prefetching 512 or 2,048 bytes ahead. Use the ordinary copy for tails. Confirm both streaming prefetch distances in the ARM64 object code. The four policies averaged 46.28, 46.32, 46.13 and 46.13 FPS with CPU record times of 11.279, 11.308, 11.373 and 11.351 ms respectively. Keep the existing copy.

**Windows constant slot sizing, measured.** Using the smaller geometry test schedule above with the normal geometry path, compare transient uploads with fixed slots for all legal constant sizes, up to 1 KiB and up to 4 KiB. The four modes averaged 45.77, 46.60, 46.38 and 46.31 FPS with mean window P95 of 23.68, 22.85, 22.96 and 22.96 ms. The all-size case averaged 1,379 slot allocations and 13 transient allocations per sampled segment.

In separate runs alternate transient and all-size allocation using the retained texture view schedule without GPU timestamps. Over doorway frames 2,641–8,400, the two modes averaged 44.99 and 45.39 FPS, mean window P95 of 24.23 and 23.79 ms and binding cost of 3.404 and 3.362 ms. Slots won 15 of 24 adjacent pairs. Over opening cave frames 4,561–8,400, they averaged 43.29 and 43.76 FPS, P95 of 24.76 and 24.30 ms and binding cost of 3.380 and 3.334 ms. Slots won 11 of 16 pairs. The binding measurements account for only part of the observed difference.

**Windows constant slots with frame intervals only, rejected.** The candidate grouped fixed upload offsets and CPU descriptors by 256-byte aligned size within an 8 MiB page. It rewrote every allocation, zeroed padding and used the original snapshot path for shader writes. With hitch tracing, separate candidate runs measured 46.60 FPS at the doorway and 42.60 FPS after movement in the opening cave. The first three 120-frame doorway windows had mean DXGI Present costs of 17.92, 18.45 and 17.09 ms, falling to 0.151 ms over frames 2,641–6,720.

Repeat the two-policy schedule with only host present intervals enabled, switching allocation in the integrated candidate. At the doorway over frames 2,641–8,400 the baseline and slots averaged 47.44 and 47.61 FPS (13 of 24 pairs faster), then 48.13 and 48.15 over frames 4,561–8,400 (7 of 16 faster). In the opening cave the same late interval averaged 42.44 and 42.57 FPS (9 of 16 faster). Including frames 4,081–4,560 gave 42.76 and 42.71 FPS. The small changes varied across pairs. Keep transient allocation and the GPU regression test for replacing a full uniform block with a single byte.

**Windows feedback copy breakdown, measured on 1.4.3.** Sample every 24 frames over doorway frames 4,561–5,160. The first two RGBA8 copies for `1dc9c264222bcf0a` took a median 0.428 ms combined. Full refreshes for `fcd1a8d9b3189c36` took 0.420 ms for the two RGBA8 targets and 0.182 ms for R32. In a separate readback run at frames 4,561, 4,801 and 5,041, both RGBA8 targets changed in eight of sixteen tiles before those refreshes. Intervening draws used several different shaders. Leave the full refresh intact.

**Windows full-screen feedback triangle, measured.** The first R11G11B10 copy for `0ac9a54938974396` took a median 0.250 ms in the same 25 samples. Vertex program `78eb7b5216763992` doubles XY, with W equal to one and Z independent of input. The fragment program writes all RGB channels and its only discard is the alpha test. In 19 samples every 120 frames from 2,641 through 4,801 the byte indices were 0, 2, 1. The three half-float positions produce a covering triangle. Depth, stencil, alpha and target-zero blending were disabled. In an isolated test, fill the alternate target with a contrasting clear value and compare its rendered bits with a draw over a copy of the prior contents. End occlusion before the reference draw. All 2,073,600 pixels matched in each of 11 samples every 240 frames from 2,641 through 5,041.

In an isolated prototype alternate copying and exchanging targets in the same 120-frame order as the retained texture view test with GPU timing. At the doorway over frames 2,641–8,400 the two modes averaged 45.50 and 46.80 FPS with feedback copies costing 2.098 and 1.853 ms. Exchange won 20 of 24 pairs. In the opening cave over frames 4,561–8,400, FPS was 43.28 and 44.19 and mean window P95 was 25.03 and 24.34 ms. Feedback copies fell from 1.823 to 1.554 ms. Exchange won 14 of 16 pairs. Attribute only the measured copy savings directly to the removed operation.

**Windows full-screen exchange in the launcher, current for 1.4.3.** Use one spare 1920×1080 R11G11B10 texture across targets. The integrated logic matched every pixel in 18 doorway and 24 opening cave samples taken every 240 frames with the contrasting clear and reference draw described above. In separate launcher runs without those checks, with hitch tracing enabled, the doorway averaged 46.70 FPS over frames 2,641–6,720 and 47.72 FPS after 4,560. The opening cave averaged 42.76 FPS over frames 3,961–6,000 and 42.39 FPS after 4,560. Both submitted non-silent audio. The final 120 intervals advanced 2.5050 and 2.8633 game seconds in 2.5070 and 2.8634 wall seconds respectively.

For attribution, enable only host present intervals and alternate the integrated eligibility check in the retained texture view test order. At the doorway over frames 2,641–8,400, copy and exchange averaged 47.06 and 48.05 FPS with mean window P95 of 22.56 and 22.22 ms. Exchange won 23 of 24 adjacent pairs and all 16 pairs after 4,560 (47.71 and 48.63 FPS). In the opening cave over frames 4,561–8,400, copy and exchange averaged 42.99 and 44.19 FPS with mean window P95 of 25.00 and 24.24 ms. Exchange won 13 of 16 pairs. Sustained 60 FPS remains open.

**Windows tracking across feedback writers, rejected on 1.4.3.** Extend the 4×4 mask from the first pair of RGBA8 snapshots through the first refresh by `fcd1a8d9b3189c36`. Instrument `1dc9c264222bcf0a`, `16421f996aa14fab`, `5733c5bf03d78005`, `d8f9aa42dc5ae6c7` and `f33480464866740d` in an isolated host. Preserve each program's depth test mode. Invalidate tracking on uninstrumented writes or mask reuse. Both refreshed images matched their 1920×1080 sources at all 11 doorway samples every 240 frames from 2,641 through 5,041.

With GPU timing, alternate original and instrumented programs in the retained view test order, sharing the extra descriptor. Doorway frames 2,641–8,400 averaged 46.84 and 46.99 FPS with 13 of 24 pairs faster. After frame 4,560 through 8,400, doorway feedback copies fell from 1.827 to 1.759 ms but FPS went from 47.65 to 47.59 and mean window P95 from 22.32 to 22.49 ms. Over the same interval in the opening cave, copies fell from 1.533 to 1.358 ms but GPU span only fell from 19.957 to 19.925 ms. FPS went from 43.47 to 43.56 and mean window P95 from 24.76 to 24.80 ms. Each route won eight of the last sixteen pairs. Keep the five original programs in the launcher.

**Windows vertex conversion, measured on 1.4.3.** The signed packed timer includes realignment. In the opening cave, samples every 480 frames from 2,880 through 8,160 covered 314,368 realigned attributes and 81,298 decoded RGB10A2SN attributes. Two common four-byte attributes had offsets 6 and 10 in a 14-byte stride. With the new decoder in both modes, specializing four-byte copies reduced this combined timer from 0.395 to 0.361 ms over frames 4,561–8,400. The decoder alone had mixed results in the cave. Its first comparison gave 44.73 and 44.59 FPS and the reverse order with timing gave 44.54 and 44.71.

Alternate the original and both changes together with only present intervals enabled, in the retained view test order. At the doorway over frames 2,641–8,400, throughput rose from 48.21 to 48.35 FPS with 18 of 24 pairs faster. Mean window P95 regressed from 21.94 to 22.09 ms. After frame 4,560 the rates were 49.12 and 49.31 FPS with 13 of 16 pairs faster and P95 of 21.40 and 21.46 ms. In the opening cave over frames 4,561–8,400, throughput rose from 44.63 to 45.09 FPS with 10 of 16 pairs faster and P95 fell from 24.06 to 23.69 ms.

**Windows vertex conversion in the launcher, current for 1.4.3.** With hitch tracing enabled, the integrated build averaged 47.15 FPS over doorway frames 2,641–6,720 and 47.79 FPS after frame 4,560. The opening averaged 44.36 FPS over frames 3,961–6,000 and 44.27 FPS after frame 4,560. Both runs submitted non-silent audio. The final 120 intervals advanced 2.4892 and 2.7674 game seconds in 2.4892 and 2.7689 wall seconds respectively. Use the paired runs for attribution. Stable 60 FPS remains open.

**Windows full-view clears, rejected on 1.4.3.** Compare explicit rectangles and zero rectangles when the clipped region covers the selected mip. Keep partial clears unchanged. Sample GPU timestamps around individual clears every 24 frames during doorway frames 4,561–8,400. Across 80 samples per mode the median sum of the measured clear intervals was 0.0673 and 0.0674 ms. These timestamps cannot attribute work deferred by the driver. Over frames 2,641–8,400 the rates with instrumentation were 46.30 and 47.06 FPS, with 20 of 24 pairs favoring zero rectangles. Reverse the retained view test order and enable only present intervals. The same doorway interval gave 48.47 and 48.24 FPS with eight of 24 pairs faster. The opening cave over frames 4,561–8,400 gave 44.80 and 44.79 FPS with eight of 16 pairs faster. Keep the existing rectangles.

**Windows storage binding scratch space, measured on 1.4.3.** Compare local vectors (A), retained range, resource and write vectors (B), retained ranges with direct access to their prepared buffers (C) and both (D). Repeat A B C D B A D C C D A B D C B A in 120-frame windows from 2,641 through 8,400 with host timing. Doorway rates averaged 47.31, 47.61, 47.43 and 47.41 FPS. After frame 4,560 the rates were 48.10, 48.04, 47.96 and 48.15 FPS. Sample the first frame of each window. All 4,937 storage lookups for C and D in the last 16 sampled windows using those modes matched a prepared range. Reflected binding took 3.236 ms in A and 3.189 ms in D after frame 4,560. Keep the local vectors.

**Windows twelve-tap filter, measured on 1.4.3.** In 22 doorway samples every 120 frames from 2,641 through 5,161, pixel program `ac58fc18eda5f387` used a 1920×1080 grid, unit scale and offsets near 2.61e-8 and -8.85e-9 in fragment constant buffer slot 0. The source and destination were R11G11B10 float. The specialization assumes finite scene colors. In the first trial, setting all inactive weights to literal zero let the compiler combine two additions. Comparing the original draw on the same inputs found 43–105 mismatching pixels per image in 11 samples. Marking the sum precise still left 40–77. Skipping outer reads alone matched but raised median doorway GPU time from 0.546 to 0.560 ms.

Keep separate fractional terms when simplifying the weights. All pixels matched across 11 initial doorway checks every 240 frames and another 24 doorway and 23 opening cave checks on the first frame of optimized windows. Excluding the first frame of every window, sample the draw every 12 frames from 4,561 through 8,400. With 144 samples per mode per route the median fell from 0.539 to 0.399 ms at the doorway and from 0.535 to 0.430 ms in the cave. In separate runs with present intervals only, alternate the original and specialized shader in the retained view test order. Doorway frames 2,641–8,400 improved from 48.59 to 48.98 FPS with 20 of 24 pairs faster and mean window P95 of 21.64 and 21.49 ms. After 4,560 the rates were 49.33 and 49.65 FPS with 14 of 16 pairs faster. Opening cave frames 4,561–8,400 averaged 45.43 and 45.59 FPS with eight of 16 pairs faster and P95 of 23.41 and 23.30 ms. The cave throughput change is inconclusive.

**Windows filter in the launcher, measured on 1.4.3.** The profile-driven translation matched the tested base DXIL byte for byte and left the alpha variant unchanged. With hitch tracing, doorway frames 2,641–6,720 averaged 47.67 FPS and opening frames 3,961–6,000 averaged 44.92 FPS. After frame 4,560 they averaged 48.57 and 44.76 FPS. The final 120 intervals advanced 2.4659 and 2.6477 game seconds in 2.4626 and 2.6477 wall seconds respectively. Both routes submitted non-silent audio. Stable 60 FPS remains open.

**Windows lighting gather offsets, measured on 1.4.3.** Pixel program `2337417158a6a0bb` computes four gather offsets using three texture sizes. In the doorway, compare original (A), branching on the material bit before a depth gather (B), substituting sampled sizes for the dimension queries (C) and explicit level zero for seven implicit samples (D). Use 120-frame windows A B C D B A D C C D A B D C B A repeated three times from frame 2,641. Sample the draw every 12 frames. Over frames 4,561–8,400 the four medians were 1.117, 3.093, 1.005 and 1.104 ms. Keep the original depth gather and implicit samples.

For C, bindings 258, 259 and 260 used 1920×1080, 960×540 and 960×540 respectively. In the opening cave restore the pre-blend target before drawing the original with identical inputs. All 24 checked R11G11B10 outputs matched. Over frames 4,561–8,400 excluding the first frame of each 120-frame window, 144 samples per mode gave medians of 1.070 and 0.976 ms. In a separate doorway run pass actual dimensions or precomputed offsets in the support buffer to this program, `23d54406e7d3b34c` and `956c2c073ac2bfd4`. After 4,560, combined individual medians went from 2.019 to 2.008 and 2.000 ms. Reflected binding increased from 3.106 to 3.130 and 3.133 ms.

**Windows guarded gather variant, measured on 1.4.3.** Check the three bound view sizes before using the constant-size lighting program. With only present intervals enabled, alternate the original and guarded variant in the retained view test order. All 24 sampled optimized windows per route matched the three expected sizes. Doorway frames 2,641–8,400 averaged 47.62 and 48.09 FPS, with 20 of 24 pairs faster and mean window P95 of 22.08 and 21.85 ms. After frame 4,560 the rates were 47.94 and 48.32 FPS. The opening cave over frames 4,561–8,400 averaged 46.81 and 47.00 FPS with 10 of 16 pairs faster and P95 of 22.66 and 22.55 ms.

**Windows guarded gather route check, current.** Both the guarded doorway comparison above and its launcher check reached dialogue by frame 4,560. Treat that tail as dialogue. To measure play, replace the last six-second movement with forward and back for 1.8 seconds each starting at 3,960 and 4,080, then alternate for 1.7 seconds every 120 frames from 4,320. Inspect the captures every 120 frames. In the paired run, frames 2,641–5,760 averaged 47.68 and 48.19 FPS with nine of 13 pairs faster but mean window P95 of 22.38 and 22.48 ms. The character then climbed a wall. Frames 6,001–8,400 mostly show the wall and averaged 58.10 and 58.74 FPS. Exclude that interval from doorway performance.

With hitch tracing the integrated launcher build averaged 46.02 FPS over frames 2,641–5,760 of the return route and 44.98 FPS over opening frames 3,961–6,000. All 48 and 47 logged gather checks respectively matched. Both runs submitted non-silent audio. In the final 120 intervals, game time advanced 2.4670 and 2.7110 seconds in 2.4697 and 2.7108 wall seconds. Stable 60 FPS remains open.

**Windows particle draw, measured on 1.4.3.** In the opening cave, sample fragment module `4c6065f492ad2e60` every 12 frames over frames 4,561–8,400 in the four-policy sequence. The two control groups took median GPU intervals of 0.482 and 0.473 ms. Adding an explicit branch and return on discard gave 0.483 and 0.490 ms (80 observations per group). All 33 sampled state checks had depth testing, no depth writes, no stencil and an active samples-passed counter. The early depth variant stayed disabled to preserve the count on discard.

In a separate run, sample every 60 frames from 3,960 through 6,000. The 35 observations averaged 189.34 samples-passed reports and as many resets per frame. An average of 884 draw contributions were still pending at presentation. A later reset can discard pending contributions, but the next submission can also report them. Keep counting across submissions.

**Windows particle timing attribution, open.** Bracket the particle draw with pipeline statistics and split its occlusion query in a diagnostic build. Over 48 samples every 30 frames from 4,590 through 6,000, median input primitives and vertex invocations were 382.5 and 480.5. All samples had zero pixel invocations and zero passing samples. A separate control run with `2337417158a6a0bb` at frames 4,560–5,160 had median counts of 2,002,920 pixel invocations and 1,938,511 passing samples. At frame 4,800, the particle draw was the first draw after changing both color and depth targets from 1920×1080 to 960×540. The following `340d11ecb05ba050` draws kept the smaller attachments. Measure the surrounding passes together before attributing the interval to a target switch. Do not infer that the particles are always invisible.

**Windows particle timing boundaries, measured on 1.4.3.** In the opening cave bracket the interval from the start of `f7641da0e57b0700` to the start of the next `938dde1ee91a9672`. Every six frames rotate through four timestamp layouts, starting at 4,560. Through 6,000 the median was 0.820 ms with just the endpoints (61 samples), 0.825 ms with extra timestamps around `4c6065f492ad2e60`, 0.855 ms around the following `340d11ecb05ba050` draws and 0.972 ms with both plus the other intervening draws timed (60 samples each). Avoid dense timestamps when comparing whole passes.

In the 25 densely timed samples before that interval, from 3,978 through 4,554, `ded7850ff9ae9bea` appeared first after `6c9786f990974bf4` in 21 samples, with a median of 0.448 ms. In the other four, `4c6065f492ad2e60` followed a second group of full-resolution draws and took 0.463 ms. The expensive interval can occur without the particle program. The cost of saving the previous target versus starting the next one remains open.

**Windows particle composite size folding, rejected on 1.4.3.** Compare the installed `23d54406e7d3b34c` DXIL with a version folding the gather dimensions at t258 to 960×540. Check the bound view in both modes. All 48 windows matched. Alternate in retained view order from 2,641 in the opening cave, sampling every 12 frames with GPU timing enabled. Over 4,561–8,400 median draw time fell from 0.5005 to 0.4962 ms (160 samples per mode), with 11 of 16 window medians lower. Frame rate went from 45.06 to 44.94 FPS and mean window P95 from 23.63 to 23.75 ms. Keep the original composite.

**Windows attachment transitions, measured on 1.4.3.** The test adapter reported D3D12 render pass tier 0. At opening frame 4,800 the diagnostic recorded 1,203 graphics draws, 425 resource transitions through the device transition helper, 130 guest barrier commands and 31 color clears. At draw 940 the 1920×1080 color attachment stayed bound while the read-only depth attachment changed. After draw 949 the 960×540 RGBA16F target transitioned from shader resource to render target and was cleared to (0,0,0,1) before the particles. Of 102 transitions from copy destination to unordered access, 86 occurred between graphics draws 448 and 449.

**Windows discard before color clear, inconclusive.** Issue DiscardResource for the selected subresource only on full, unpredicated color clears of ordinary non-volume targets. Keep the clear. The 4,800 sample had 29 eligible calls. With only frame intervals enabled and the retained view test order, frames 2,641–8,400 averaged 43.49 and 43.68 FPS, with 12 of 24 pairs faster. Over 4,561–8,400 the rates were 41.56 and 42.03 FPS with nine of 16 pairs faster and mean window P95 of 25.98 and 25.41 ms. Keep the existing clear path pending stronger evidence.

**Windows mapped storage, measured on 1.4.3.** The adapter reported UMA and tile-based rendering without cache-coherent UMA. Alternate original and mapped uploads in retained view order with only frame intervals enabled. Opening frames 2,641–8,400 averaged 46.52 and 47.21 FPS, with 17 of 24 pairs faster. Over 4,561–8,400 the rates were 45.28 and 46.18 FPS with 14 of 16 pairs faster. Mean window P95 fell from 23.93 to 23.21 ms. The last five sampled segments used 86 or 97 direct uploads each.

On the stone doorway return route with the same order, frames 2,641–5,760 averaged 46.13 and 47.37 FPS with nine of 13 pairs faster and mean window P95 of 23.84 and 22.92 ms. Captures through frame 6,000 showed the character moving near the doorway. The last five sampled segments used 93 or 94 direct uploads.

**Windows mapped storage in the launcher, current.** With hitch tracing enabled, the integrated host averaged 48.99 FPS over doorway return frames 2,641–5,760 and 44.31 FPS over opening cave frames 3,961–6,000. Both submitted non-silent audio. In the final 120 intervals, game time advanced 2.5277 and 2.7797 seconds in 2.5275 and 2.7788 wall seconds. These separate runs do not measure the paired effect. Stable 60 FPS remains open.

**Windows mapped storage readback, experimental on 1.4.3.** After the segment fence, map the exact read range and compare it byte for byte with the existing GPU copy. Sample every 60 frames from 3,840 to 5,160 in the opening cave. All 604 mapped ranges matched. Two other buffers per sample used the ordinary path. At 4,800 the 28 mapped outputs totaled 133,952 bytes, including 13 outputs of at most 4 KiB totaling 17,008 bytes.

With frame intervals only, compare normal copies and direct reads up to 1, 4 and 64 KiB in the lighting gather test order. Over frames 4,561–8,400 the rates were 45.88, 46.00, 46.53 and 46.13 FPS. The first two groups of four windows account for most of the difference. Over frames 5,521–8,400 the rates were 46.47, 46.49, 46.56 and 46.50 FPS. Keep the full interval for comparisons.

**Windows guest page validation, measured on 1.4.3.** Repeat the lighting gather window order with original, page validation cache, direct reads up to 4 KiB and both. Opening frames 4,561–8,400 averaged 45.79, 46.90, 46.35 and 46.54 FPS. The cache reduced mean validation calls per sampled segment from 2,189 to 1,094. Across 16 matched comparisons with the readback mode held fixed, the cache reduced frame time in 11 pairs by a median of 0.13 ms across all pairs. Direct reads won nine of 16 with a median saving of 0.04 ms. Retain standard readback.

With just the page cache in retained view order, doorway return frames 2,641–5,760 averaged 47.91 and 48.66 FPS. Ten of 13 pairs were faster and mean window P95 fell from 22.29 to 22.02 ms. Sampled validation calls fell from 1,970 to 971 per segment. There were no page check failures in these samples.

**Windows guest page cache in the launcher, current.** With hitch tracing the integrated build averaged 48.35 FPS over doorway return frames 2,641–5,760 and 45.87 FPS over opening cave frames 3,961–6,000. Both submitted non-silent audio. The last 120 intervals advanced 2.5121 and 2.5929 game seconds in 2.5118 and 2.5928 wall seconds. Separate runs varied in both directions relative to the mapped storage build. Use the within-run comparisons above for the effect of page validation. Stable 60 FPS remains open.

**Windows timing after guest page caching, measured on 1.4.3.** In the opening cave enable GPU, hitch, input and binding timing. Over frames 4,561–6,000 the mean present interval was 22.64 ms. Graphics recording took 11.94 ms, including 3.40 ms of reflected binding. CPU fence waits took 9.76 ms. The GPU span of 19.58 ms included 1.91 ms of gaps between lists and 1.53 ms of feedback copies. CPU and GPU work overlap. Sampled vertex and index uploads averaged 823 ranges and 4.17 MiB per frame.

**Windows smaller write-watch ranges, inconclusive.** Keep the 64 MiB watched upload page and vary the minimum range in lighting gather order with frame intervals only. At 64, 32, 16 and 8 KiB, opening cave frames 4,561–8,400 averaged 46.78, 46.97, 46.88 and 46.90 FPS. The three smaller thresholds reused another 1.12, 2.23 and 3.00 MiB per frame with 27, 76 and 157 extra range checks respectively. No page resets were recorded in those windows. Keep 64 KiB.

**Windows upload indexing, measured on 1.4.3.** In lighting gather order with only frame intervals enabled compare the original maps, indexing geometry, indexing constants and indexing both. Opening cave frames 4,561–8,400 averaged 46.59, 47.33, 47.33 and 47.45 FPS. Mean window P95 was 22.85, 22.29, 22.26 and 22.24 ms. Holding the other factor fixed, geometry won 14 of 16 comparisons and constants won 13 of 16.

On the stone doorway return route alternate original and both in retained view order. Frames 2,641–5,760 averaged 47.83 and 49.04 FPS with 11 of 13 pairs faster. Mean window P95 fell from 22.85 to 22.20 ms. Captures through frame 6,000 showed movement around the doorway.

**Windows upload index in the launcher, current.** With hitch tracing, doorway return frames 2,641–5,760 averaged 47.71 FPS and opening cave frames 3,961–6,000 averaged 45.54 FPS. Both standalone rates were lower than the preceding guest page cache runs. Mean graphics recording fell from 10.44 to 10.34 ms and from 11.24 to 11.02 ms respectively, while submit and fence time rose from 9.45 to 9.81 ms and from 9.79 to 10.17 ms. The within-run tests above favored the index. Both runs submitted non-silent audio and the final 120 intervals advanced 2.6035 and 2.6657 game seconds in 2.6059 and 2.6662 wall seconds. Stable 60 FPS remains open.

**Windows queue gaps after upload indexing, measured on 1.4.3.** In the opening cave read the existing list boundary timestamps every 12 frames from 4,560 to 6,000. The 121 sampled segments averaged 18.12 ms of GPU work excluding gaps and 1.84 ms between lists. For segments with 1,190–1,239, 1,240–1,299 and 1,300–1,359 draws (35, 38 and 38 samples), total gaps averaged 1.45, 1.94 and 1.97 ms. The first group had a median 1.01 ms gap after draw 128. The second had 1.26 ms after 272. The third had 0.82 ms after 272 and 0.96 ms after 560.

Sample CPU recording and GPU progress every 16 draws, excluding submission calls and GPU gaps. A 24-frame sampling interval captured 53 of 61 frames below 1,240 draws. Repeat every 13 frames through 6,720 in a separate run. Now 109 of 166 frames had at least 1,360 draws. The first eight-color-target draw moved from a median of 454 in the lightest group to later than 600 in most heavy frames. The 16-draw interval containing it cost a median 2.67–2.75 ms of GPU work across the groups. Treat the sample distributions as run-dependent.

**Windows queue schedule refit, inconclusive on 1.4.3.** For the 1,200-draw plan only, repeat the lighting gather test order with frame intervals enabled. Compare the installed thresholds, 208/304/432/464/512/592, 128/272/432/528/640/768 and the second schedule switching to 240/400/592/640/688/768 at a smoothed draw count of 1,350. Over opening cave frames 4,561–8,400 the rates were 46.21, 45.41, 45.89 and 46.38 FPS. The switching schedule won five of eight comparisons with a median saving of 0.105 ms.

**Windows timed queue submissions, inconclusive on 1.4.3.** Repeat the schedule refit test with the installed plan and three CPU time budgets. In the 1,200-draw plan start a timer at segment setup and restart it after each early submission. Check every eight draws and keep the six-submission limit and required storage copy boundary. For the original, 0.95, 1.10 and 1.25 ms, opening cave frames 4,561–8,400 averaged 47.15, 47.42, 47.28 and 46.66 FPS. Mean window P95 was 22.70, 22.12, 22.19 and 22.51 ms. Including frames from 2,641 gave 48.14, 47.54, 48.53 and 48.39 FPS. Neither interval showed a consistent winner across the two faster late policies. Keep the installed schedule.

**Windows compact color outputs, rejected on 1.4.3.** Verify the installed DXIL byte for byte, then number the active outputs consecutively and remap the corresponding views, formats and blend descriptors. Keep the original attachment identities for feedback. With frame intervals only, alternate in retained view order in the opening cave. The seven shaders covered masks 0x8a, 0xab, 0xd7 and 0xd3. All 24 candidate windows used the compact path. Frames 2,641–8,400 averaged 46.97 and 46.45 FPS. Over 4,561–8,400 the rates were 45.01 and 45.06 FPS with seven of 16 pairs faster and mean window P95 of 23.60 and 23.53 ms.

**Windows tile copy ordering, rejected on 1.4.3.** For tracked feedback, queue the snapshot copies until the end of resource binding. Before resetting the predicate buffer, set each tile predicate once and copy that tile for all three targets. Restore the original states before the next draw. In the opening cave, 37 sampled batches in 20 candidate windows each combined three targets. With frame intervals only in retained view order, frames 2,641–8,400 averaged 48.36 and 47.40 FPS. Over 4,561–8,400 the rates were 46.64 and 46.34 FPS with seven of 16 pairs faster and mean window P95 of 22.93 and 23.15 ms. Keep copies grouped by source.

**Windows five-output pixel shader, rejected on 1.4.3.** In the opening cave sample `956c2c073ac2bfd4` every 30 frames. All 113 observed t258 and t259 views were 960×540 and 480×270. The 49 samples from 4,560 through 6,000 had median pixel invocations of 493,136 and 464,128 passing samples. Its storage address contains a multiplication expanded into 16-bit partial products. Check the low 32 bits of the single multiply and add against that expression on 100,000 random inputs.

Verify the original DXIL byte for byte. In lighting gather order compare original, guarded constant gather dimensions, the single multiply and both. Over frames 4,561–8,400 median draw times were 0.4824, 0.4879, 0.4868 and 0.4868 ms, with 80 samples each. Keep the original.

**Windows full-screen edge filter, inconclusive on 1.4.3.** Shader `22a61cb1ec732aef` samples one texture five times before its contrast test and four more times on the edge path. In lighting gather order compare the original, an explicit branch on the early return, explicit level zero for all nine samples and both. Guard explicit level zero on a single-level 1920×1080 view with matching minification and magnification filters, no anisotropy or comparison, and average reduction. All 49 sampled checks passed. Over opening frames 4,561–8,400 median draw times were 0.2811, 0.2814, 0.2805 and 0.2798 ms (80 samples per mode). With GPU timing enabled the rates were 46.48, 46.40, 46.45 and 46.65 FPS. Keep the original given the small difference in draw time.

**Windows shadow mesh coverage, measured on 1.4.3.** Sample indexed depth draws every 240 frames on the stone gate walk. At frame 3,120 the three large XYZ meshes using `7134697f0716c7e6` drew 23,283, 37,143 and 22,551 indices per slice with base vertices 79,619, 144,202 and 83,417. At frame 4,080 the same vertex buffer sizes appeared with zero base vertices and 120,948, 197,280 and 124,308 indices. Four more XYZ draws per slice used 16-bit indices with counts of 47,952, 87,966, 58,932 and 59,073.

In an isolated host extend projection to XYZ lists of at least 12,000 indices. Check the base vertex and index width on reuse, project the vertex suffix, widen retained indices and preserve the original draw base. Alternate in 120-frame windows with the launcher path. At native resolution on frames 2,641–5,760 the gate walk rose from 48.87 to 49.70 FPS and mean window P95 fell from 21.74 to 21.39 ms. Only two of the 13 extended windows showed subset reuse at offset 90, each saving 139,683 indices on the six 32-bit draws. In a separate trace at frame 2,970 two of the four shorter 16-bit inputs lacked a tracked index version and the other two had stayed stable for only one frame. At 4,050 all seven large draws on slice 2 had tracked inputs but none had a stable transform.

In the opening cave the full comparison over frames 2,641–8,400 fell from 48.98 to 48.35 FPS. Over 4,561–8,400 it rose from 47.47 to 47.58 FPS with mean window P95 of 22.30 and 22.21 ms. Fourteen extended windows showed three 32-bit draws saving 72,432 indices at offset 90. The gate walk difference cannot be attributed to the added filtering alone.

In a separate gate run hold forward for four seconds from frame 3,960 and stay near the doorway. Across frames 4,561–8,400, the original and extended paths averaged 50.59 and 50.96 FPS with mean window P95 of 20.69 and 20.53 ms. Thirteen of sixteen pairs improved. At frame offset 90 in fourteen extended windows the eight 16-bit draws saved 449,082 indices in addition to 792,888 saved by the original six draws. Restrict the follow-up to zero-base 16-bit inputs large enough for existing write tracking.

**Windows 16-bit shadow indices, measured on 1.4.3.** Reverse the 120-frame policy order and extend only zero-base 16-bit lists of at least 32,768 indices. The character stopped on the wall beside the gate. At frames 4,561–8,400 all sixteen pairs improved from an overall 51.99 to 52.58 FPS, with mean window P95 of 20.04 and 19.87 ms. All sixteen extended samples at offset 90 saved 454,359 to 454,386 additional indices. Across 2,641–8,400 the averages were 51.21 and 51.05 FPS. The two slowest extended windows began after presents 3,720 and 3,840, before the first observed reuse at 4,530. Do not extrapolate the stationary gain to movement.

Separate launcher runs with timing enabled averaged 48.78 FPS on the gate walk (2,641–5,760) and 45.25 FPS in the cave (3,961–6,000). Mean window P95 was 22.26 and 23.71 ms. The final 120 intervals advanced 2.2803 and 2.7146 game seconds in 2.2842 and 2.7164 wall seconds respectively.

**Windows single descriptor copies, measured on 1.4.3.** In the opening cave use the lighting gather window order to compare the original binding path, comparing the graphics storage ranges and base instance before packing the 2,560-byte driver buffer, using CopyDescriptorsSimple for one descriptor, and both. The controls also saved the previous driver inputs. Across frames 4,561–8,400 the four policies averaged 46.67, 47.11, 47.51 and 47.37 FPS. Including frames from 2,641 gave 47.94, 47.41, 48.76 and 49.34 FPS.

Test the copy change alone in retained view order. At offset 90 in each 120-frame window from 2,641, the gate walk averaged 11 single views and 184 single samplers per frame and the cave averaged 11 and 152. Gate frames 2,641–5,760 averaged 49.06 and 50.14 FPS with nine of thirteen pairs faster. Cave frames 4,561–8,400 averaged 47.39 and 46.83 FPS with six of sixteen pairs faster.

Isolate CPU cost on the same source and reserved destination before first use. Every 31 frames in the cave run 32 copies in each of four batches in original, simple, simple, original order. Divide each API's accumulated time by 64. Of 108 samples from frames 2,641–6,000, 107 favored the simple call. For the 46 samples after 4,560 the median total per frame was 0.00460 ms for the original and 0.00172 ms for the simple call. The median paired saving of 0.00283 ms for repeated copies is too small to explain the frame interval differences. Keep the launcher unchanged.

**Windows submission points around the eight-target pass, measured on 1.4.3.** In the opening cave alternate policies in the lighting gather order. Keep the required storage copy boundary. Over frames 4,561–8,400 with frame intervals only, the installed plan averaged 45.79 FPS. After three or two early submissions, defer the next until the first draw with eight color targets or draw 800, whichever comes first. These averaged 45.60 and 43.51 FPS. Waiting sixteen more draws after the eight-target draw with three prior submissions averaged 45.10 FPS. In samples every 37 frames the first such draw ranged from 450 to 765.

In a separate run with GPU timestamps every eleven frames, keep the first three submissions and cap subsequent spacing before that draw at 96 or 144 draws. The 96-draw policy reduced mean list gaps but increased GPU work. In 226 samples with the first eight-target draw between 400 and 479, the median gap after draw 128 was 0.75 ms. In 77 samples with that draw between 560 and 639, the median gap after draw 272 was 1.09 ms. Moving the early thresholds to 128/208/336 in another run reduced the mean gap after draw 128 from 0.96 to 0.01 ms but raised the gaps after 208 and 560. This run averaged over 1,400 draws per sampled segment.

For the 1,200-draw plan compare the original, eight submissions at 128/224/320/416/512/608/704/896, the original with 640 and 720 inserted, and ten submissions at 128/208/288/368/448/528/608/688/768/896. With GPU timing the four policies averaged 45.84, 46.05, 46.51 and 46.18 FPS over frames 4,561–8,400. The original and insertion policies averaged 1,266 and 1,251 draws in sampled segments. Mean gaps were 1.40 and 1.30 ms with 17.51 and 17.67 ms of GPU work excluding gaps.

With GPU timing off, alternate the original and the two insertions in retained view order and repeat in the inverse order. For frames 4,561–8,400 the first run averaged 47.23 and 47.63 FPS with twelve of sixteen pairs faster. The second averaged 47.40 and 47.48 FPS with ten pairs faster. Including frames from 2,641 gave 48.80 and 48.38 FPS, then 47.99 and 48.65 FPS. Match the same 120-frame windows across runs. All 32 late candidate windows included eight submissions in samples every thirteen frames, compared with only three of the sixteen earlier windows. Over the late windows twenty improved in mean interval and 23 in P95. Mean and median interval savings were 0.106 and 0.065 ms with an average of 5.19 more draws in candidate samples. The small late difference and variable workload do not establish a gain on the heavier segments with over 1,400 draws. Leave the six thresholds in place.

**Windows constant clip W, inconclusive on 1.4.3.** At opening cave frame 4,800 select three- or six-index draws with target height 540 or 1,080, alpha test off and the ordinary viewport orientation. Of 54 vertex and pixel pairs, eight had a single constant-one DXIL store to position W, a byte-identical rebuild of the pixel shader and a distinct binary after folding the reciprocal of fragment W to one. Match both live stages byte for byte. In retained view order, time all nine matching draws together every thirteen frames. Over frames 4,561–8,400 the 148 samples per mode had median sums of 0.5867 and 0.5606 ms. Average FPS went from 46.39 to 46.54 with nine of sixteen pairs faster. Including frames from 2,641 gave 47.56 and 47.29 FPS. Keep the original shaders.

**Windows final textured quad, rejected on 1.4.3.** Vertex program `1a40e5f5ff257e13` computes W from a matrix at binding 1. In 26 sampled uses with `dd3d1e0ebf732428` the last row was (0,0,0,1) and the four 16-byte vertices had XY at the corners of a unit square centered on zero. Restrict the experiment to the 1920×1080 RGBA8 output with full color writes and blending, depth and stencil disabled. Preserve TEXCOORD0 so SV_Position stays at register 1. Load mip zero by integer pixel position. After ending occlusion, draw the original over the result. Compare both readbacks after the fence. All 2,073,600 pixels matched in each of 23 samples from 2,641 through 5,281 at 120-frame intervals. This check covers the observed mapping only.

Without readbacks or extra draws, repeat the thirteen-frame sampling schedule. Across 148 samples per mode from 4,561 through 8,400 the median GPU interval was 0.2645 ms for sampling and 0.2669 ms for direct loads. Throughput was 47.33 and 47.23 FPS with seven of sixteen pairs faster. Leave the sampler path in place.

**Windows fence dependencies, measured on 1.4.3.** In an isolated opening cave run insert timestamp pairs at guest reports, signals, graphics draws with writable storage bindings, compute dispatches and the start and end of final readback commands. Every 43 frames calibrate the queue clock just before the CPU fence wait. Across 33 samples from frames 4,561–6,000 the median GPU span was 18.87 ms with 8.58 ms left at calibration. The last samples-passed report was at draw 187 of a median 1,229, with 16.87 ms left. The last graphics storage binding marked writable, dispatch, top timestamp, event and ordinary timestamp had median remaining intervals of 6.71, 1.69, 1.43, 0.45 and 0.16 ms. These markers indicate command positions, not permission to expose results before completion. The last event was only one draw from the end. Retain the fence before publishing results to guest memory.

In lighting gather order, allocate 512-entry heaps for all four policies and compare logical page sizes 64, 64 with full pages resolved at early submissions, 256 and 512. Keep the original query boundaries. At offset 90 of the late windows the median was 196 occlusion queries. Early resolution moved 192 occlusion queries and three timestamp pages ahead of the tail. With GPU timing disabled the four modes averaged 47.11, 47.57, 47.17 and 47.15 FPS over frames 4,561–8,400 and 48.44, 47.73, 48.65 and 49.17 FPS including frames from 2,641.

With the original 64-entry heaps, alternate the original and early resolution alone in retained view order. Time the final readback commands every thirteen frames. Across 148 samples per mode from frames 4,561–8,400, median tail time fell from 0.1576 to 0.0763 ms. Median GPU span went from 20.818 to 20.898 ms. Mean draw counts were 1,424 and 1,434. Twelve of sixteen window pairs favored early resolution but overall FPS was 42.88 and 42.81, with mean window P95 of 24.44 and 24.53 ms. Resolving pages earlier moved work without a measured overall saving. Keep the existing placement.

**Windows visibility query bursts, measured on 1.4.3.** In the opening cave, frames 4,561–8,400 all had 186 draws with `59c6a76fdda5103c` and `af9aec1caaa04120` at 256×144. In 45 of those 3,840 frames another 186 appeared at 1920×1080 with a different depth buffer, one color attachment and a zero write mask. Samples-passed reports doubled to 372. Separately, 427 frames had 132 draws using `24ad8e15960d3c37` on small targets. Total draw count alone does not identify the full-resolution visibility pass.

Alternate the color attachment policy per full-resolution batch in retained view order. Across 19 late batches per policy, median GPU time from the first draw through the end of the group fell from 4.893 to 0.990 ms. Median segment span fell from 23.857 to 20.630 ms. Both policies had median totals of 430,702 passing samples and twelve positive results. In a separate run end each guest query before drawing the original masked pipeline with an independent query on the same depth target. All 18,979 paired counts matched from frame 2,641 onward, including 1,658 nonzero counts.

With GPU timing and reference draws disabled, switch the full-resolution batch per occurrence. Over frames 4,561–8,400 the 17 original and 18 optimized affected frames had median present intervals of 25.86 and 23.15 ms with median draw counts of 1,444 and 1,417.5. The effect is specific to occasional frames. Separate launcher checks with hitch tracing averaged 48.17 FPS at the gate over frames 2,641–5,760 and 46.45 FPS in the cave over 3,961–6,000. The final 120 intervals advanced 2.3766 and 2.5752 game seconds in 2.3769 and 2.5749 wall seconds respectively.

**Windows cube map constants, measured on 1.4.3.** In the opening cave, vertex program `24ad8e15960d3c37` and pixel program `acf7679f679e83bb` issued 132 draws per update in groups of six faces. The first observed update alternated a four-level cube and single-level cubes of width 8 to 64. No feedback copy was required. With descriptor reuse disabled for this pair, the median GPU interval across 234 updates was 1.916 ms. Within each six-face group only the second word varied in the first 64 bytes of the two 64 KiB banks. DXIL reads rows 0–2 of b2 in the vertex stage and row 0 of b258 in the pixel stage. The separate dynamically indexed vertex block retains its original range.

Alternate original and bounded snapshots per update in retained view order. Across frames 4,561–8,400 the 214 original and 213 bounded updates each required 132 snapshots for 264 bindings. Bytes copied per update fell from 8,650,752 to 33,792. Median affected frame intervals were 23.883 and 23.497 ms. Recompile the two modules, verify their DXIL against the installed binaries and apply only the two manifest annotations. Repeat the comparison using the loader metadata. Median affected intervals were 21.706 and 21.357 ms with 1,332 median draws in both groups. This saves upload work on about one frame in nine.

In separate 1080p launcher runs with hitch tracing, gate frames 2,641–5,760 averaged 49.57 FPS with mean window P95 of 21.79 ms. Cave frames 3,961–6,000 averaged 45.53 FPS with mean window P95 of 23.84 ms. The last 120 intervals advanced 2.3930 and 2.6339 game seconds over 2.3970 and 2.6356 wall seconds.

**Windows cube face ordering, open on 1.4.3.** Trace the first 132 draws by vertex program `24ad8e15960d3c37` after present 3,960 on the opening cave route. All five gaps within the first group of six contained conditional rendering, a color clear and a counter report. The other 105 within-group gaps each contained only a target change, program and resource bindings, five uniform updates and the indexed draw. Preserve the first group's ordering. Before batching any later group, check all six attachment views, sampled resources, geometry and shader inputs for equivalence apart from the face index.

**Windows layered cube draws, experimental on 1.4.3.** Across 107 opening cave updates after present 3,960, all 2,354 groups had consecutive slice IDs 0 through 5. Within each group the sampled cube serial differed from the output serial. The texture handle, sampled subresources, destination mip, vertex address, draw and vertex state hashes and the first 256 uniform bytes hashed with the face word cleared stayed constant. Replace the two vertex reads of that word with the instance ID and export it as `SV_RenderTargetArrayIndex`. The pixel shader reads only the fourth word. Keep the first group separate and draw six instances into the whole-mip RTV for each subsequent group, with no intervening counter boundaries. This reduces 132 draws to 27. Restore the pre-draw texture before the second path and exclude the duplicate draw from guest occlusion counts. Across ten updates, all 380,160 R11G11B10 pixels matched exactly at 8×8, 16×16 and 32×32.

Alternate by update from present 3,960 in ABBA BAAB BAAB ABBA order. Measure only update frames over 4,561–8,400 at native docked resolution. A is the original path within each run.

| B path | Updates A / B | Mean ms A / B | Median ms A / B | P95 ms A / B |
|---|---|---|---|---|
| Bind each face | 214 / 213 | 23.547 / 23.594 | 23.495 / 23.246 | 24.967 / 24.775 |
| Bind once per group | 214 / 212 | 21.557 / 21.393 | 21.410 / 21.224 | 22.587 / 22.482 |

The second run implies about 0.018 ms per frame at one update every nine frames, assuming no change on other frames. Leave the launcher unchanged. The diagnostic checks command order as it executes and aborts on divergence. A production path would need advance validation or replay of pending faces and independent verification of guest query totals.

**Windows additional small constant views, inconclusive on 1.4.3.** Sample uncached CBV uploads for 30 frames from present 4,560. Of 17 programs with 64 KiB misses, 14 had a statically bounded register-zero binding and reproduced the installed DXIL byte for byte. Leave the three dynamically indexed bindings unchanged. Compare the installed two cube annotations (A) with the additional 14 bounds (B) in 120-frame windows from frame 2,641, repeating ABBA BAAB BAAB ABBA. Count all CBV snapshot misses and time host presents at native docked resolution.

| Route and frames | MiB per frame A / B | Mean ms A / B | P95 ms A / B |
|---|---|---|---|
| Opening cave 4,561–8,400 | 3.232 / 2.044 | 22.694 / 22.820 | 24.183 / 24.531 |
| Stone doorway 2,641–5,760 | 3.020 / 1.799 | 20.533 / 20.379 | 21.910 / 21.654 |

Both routes saved upload bytes but the timing changes differed in sign. Keep the installed manifest unchanged.

**Windows inter-frame GPU timing, measured on 1.4.3.** At the deferred presentation copy, bracket the copy with direct queue timestamps and resolve them into a dedicated readback buffer. Read after the next game fence alongside the previous game end and next game start timestamps. In 120 opening cave samples every twelve frames from present 4,561 through 6,000, the median interval between game segments was 2.540 ms. Median intervals before, during and after the copy were 0.591, 0.163 and 1.427 ms respectively. These are independent medians. CPU recording from segment start through the first early submission took a median 0.577 ms. In 59 samples a conversion based on queue clock calibration put the copy start before its CPU recording ended. Do not infer wake latency from that conversion.

**Windows game fence event, inconclusive on 1.4.3.** Compare synchronous null-handle fence waits (A) with registering a reusable auto-reset event at the same point, waiting for it and checking the completed value (B). Keep presentation copies deferred. Alternate 120-frame windows in ABBA BAAB BAAB ABBA order from frame 2,641 with frame intervals only. In the opening cave over frames 4,561–8,400, mean intervals were 21.630 and 21.781 ms, with B faster in six of sixteen adjacent pairs. At the moving stone doorway over frames 2,641–5,760, means were 20.548 and 20.192 ms, with B faster in ten of thirteen pairs. Keep the synchronous wait given the different outcomes.

**Windows feedback read bounds, rejected on 1.4.3.** In the opening cave, add a depth-tested prepass to the draws with pixel program `1dc9c264222bcf0a`. Use projected UVs and output positions to request 4×4 tiles for the two feedback inputs. In alternating 120-frame windows from frame 2,641 (ABBA BAAB BAAB ABBA), frames 4,561–8,400 averaged 22.684 ms without the prepass and 23.105 ms with it. In a separate GPU trace across 60 samples per mode the median combined duration of these two draws rose from 0.024 to 0.153 ms. The mask was already populated when these draws ran. Discard the prototype.

Trace actual snapshot creation separately from binding an existing image. In all 16 cave samples every 24 frames from present 4,560 through 4,920, `16421f996aa14fab` made the two initial copies. Both subsequent `1dc9c264222bcf0a` draws reused them. Identify the first reader on each route before evaluating any read bounds.

**Windows feedback coverage, measured on 1.4.3.** Split the active occlusion query around individual feedback draws every twelve frames. Preserve the guest sum. Over cave presents 4,560–6,000, all 122 draws with `16421f996aa14fab` passed zero samples, yet the groups starting there had a median of 23 draws and 38,723 passing samples. A first-draw visibility check cannot justify omitting a shared snapshot. For `ef4cf269db6e5016` the 122 cave groups each contained two indexed quads and passed a median 63,116.5 samples. At the stone doorway over presents 2,640–5,759, all 118 sampled draws of the same program passed zero. For `61315f715cdf30ed`, a single draw of 510 instances passed median counts of 380,928 in the cave and 368,128 at the doorway. These counts include overdraw and cannot establish texture read bounds.

**Windows first feedback reader, measured on 1.4.3.** The pair `51fe12eb80dcf4c5` and `ef4cf269db6e5016` draws indexed quads. The vertex stage has no stores. The pixel program forces early depth and has no depth export. It can discard and store to a UAV, so keep the original draw and its guest sample counting. At the moving stone doorway all 124 sampled quads passed zero samples. Repeating with writes disabled and depth comparison set to always gave a median 1,508 samples. All 260 control triangles covered 2,073,600 samples. A diagnostic with no attachments returned zero even for the control and was discarded.

Compare the original path A and GPU visibility test B in 120-frame windows ABBA BAAB BAAB ABBA from frame 2,641. For doorway frames 2,641–5,760, all 1,032 B probes agreed with the original draw's zero count. There were 146 later requests for the same snapshots. Median GPU time from binding through the first draw was 0.288 ms for A and 0.040 ms for B, excluding later readers. For cave frames 4,561–6,000, all 720 B probes matched the original positive counts. Medians were 0.337 and 0.364 ms. With two prior zero counts required and frame intervals only, doorway A and B averaged 20.969 and 20.528 ms. B had a lower mean and a lower P95 in ten of thirteen pairs each. This run counted 1,253 probes and 99 subsequent requests.

**Windows feedback visibility in the launcher, current for 1.4.3.** With native docked rendering and hitch tracing, the moving stone doorway averaged 49.78 FPS across frames 2,641–5,760. The corresponding 120-interval reports summed to 62.6749 s wall time and 62.6490 s game time. The opening cave averaged 45.22 FPS across frames 3,961–6,000 with 45.1136 s wall time and 45.1118 s game time. Both isolated runs submitted non-silent audio and captured frame 6,000. The 60 FPS target remains open.

**Windows sparse feedback rasterization, experimental on 1.4.3.** For the 510-instance draw using `fbb7c2ff16ae372e` and `61315f715cdf30ed`, the feedback input at t258 had point sampling and an RGBA8 typeless allocation in all 61 samples every 24 presents from 4,560 through 6,000. Replay the same instanced geometry with integer views to copy covered pixels. In 60 samples per mode over cave presents 4,560–5,999 the median combined binding, snapshot and draw time fell from 0.112 to 0.086 ms. Median segment spans were 19.408 and 19.371 ms, with means of 19.454 and 19.704 ms. Keep the full snapshot. The small difference does not establish a frame improvement or prove that all future texture reads are covered.

**Windows vector depth maximum, measured on 1.4.3.** For the 960×540 draw with `24e19d5959e8769d`, rotate four modes over twelve-frame windows in lighting gather order and sample every fourth frame. Select the first active lane's address block for vector reduction. Over cave presents 4,560–5,903, 84 samples per mode gave median GPU times of 0.594 ms for the installed scalar reduction and 0.371 ms for the first-block version. Requiring all addresses to share a block before vector reduction took 0.547 or 0.550 ms depending on branch hints. In separate runs save the pre-draw color, depth and UAV contents, draw the candidate outside guest counting, restore the inputs and issue the original draw. All 241,885,056 output bytes matched across 29 samples per route every 120 presents from 2,640 through 6,000.

With frame intervals only, compare original A and vector B in 120-frame windows ABBA BAAB BAAB ABBA from frame 2,641. The moving stone doorway through 5,760 averaged 48.80 and 50.97 FPS, with B faster in eleven of thirteen pairs. Cave frames 2,641–8,400 averaged 47.91 and 47.98 FPS. The later interval 4,561–8,400 averaged 46.27 and 47.06 FPS, with B faster in fourteen of sixteen pairs. Scene and scheduling differences affect whole-frame results. The first-block result applies only to the tested base shader.

**Windows vector depth maximum in the launcher, current for 1.4.3.** Only the base pixel binary was updated in the prepared library. The translator reproduced the tested version byte for byte. With native docked rendering and hitch tracing, the stone doorway averaged 49.84 FPS over frames 2,641–5,760 and the cave averaged 43.96 FPS over frames 3,961–6,000. The 120-interval reports summed to 62.6037 s wall and 62.6000 s game time at the doorway, 46.4077 s wall and 46.4103 s game time in the cave. The cave run averaged 1,342 draws per frame compared with 1,230 in the prior launcher run. Use the alternating comparisons for attribution. Both launcher runs submitted non-silent audio and reached frame 6,000. Stable 60 FPS remains open.

**Windows direct vertex constants, current for 1.4.3.** The translated vertex programs `7134697f0716c7e6` and `59c6a76fdda5103c` have two bounded guest constant blocks each. With frame intervals only, alternate descriptor tables A and root CBVs B per 120 frames in ABBA BAAB BAAB ABBA order starting at frame 2,641. The moving stone doorway through frame 5,760 went from 49.32 to 50.97 FPS. Mean window P95 fell from 22.05 to 21.47 ms. Cave frames 2,641–8,400 went from 48.14 to 47.70 FPS including first use of the new pipelines. Over frames 4,561–8,400, B won fourteen of sixteen adjacent pairs on mean time, averaging 46.85 versus 46.16 FPS. Mean window P95 fell from 23.53 to 22.52 ms. Early overhead remains open.

The launcher test with both annotations and unchanged DXIL reached 6,000 frames on each route. Native docked rendering with hitch tracing averaged 51.34 FPS at the doorway (2,641–5,760) and 48.07 FPS in the cave (3,961–6,000). Mean window P95 was 20.93 and 22.67 ms. Camera movement reduced draw counts from 1,109 to 957 and from 1,342 to 1,138 per frame versus the preceding launcher runs. Use the alternating results above to estimate the improvement. Wall and game time differed by less than 6 ms over each measured interval. Both runs submitted non-silent audio. The cave still spent 10.59 ms recording graphics commands and 9.33 ms on submission and fence work per frame. Stable 60 FPS remains open.

**Windows shadow and visibility clip survey, measured on 1.4.3.** In an isolated opening run, sample indexed draws every 120 presents from 3,960 through 5,400 inclusive. Decode float and half positions and evaluate the vertex transforms from guest buffers. Count a candidate when every indexed point exceeds a common X or Y clip plane by more than 0.001 in homogeneous coordinates. None of the 2,632 visibility draws with `59c6a76fdda5103c` qualified. They used 192 indices each and a 16-byte vertex stride. For `7134697f0716c7e6`, 231 of 3,847 shadow draws qualified, totaling 291,687 of 6,036,660 original indices before any projection filtering. There were 3,420 half-precision draws with a six-byte stride and 427 single-precision draws with a twelve-byte stride. These are estimates from guest memory, without a numerical error bound or GPU validation. No draws were removed.

**Windows small half-precision shadow projection, rejected on 1.4.3.** On the opening route, extend projection to six-byte XYZ half positions with 1,500–10,000 unsigned short indices. Require room for the complete eight-byte input attribute, ten repeat observations of the same transform, the existing projection error test and byte-identical vertex and index uploads. Build at most two subsets per frame. Alternate baseline A and extension B in 120-frame windows ABBA BAAB BAAB ABBA starting at frame 2,641. Through 8,400, A averaged 49.37 FPS and B 48.54. In frames 4,561–8,400, B checked 44 draws per frame, used 6.12 subsets and removed only 1,141 indices on average. Mean intervals were 20.940 and 20.961 ms, with B faster in seven of sixteen adjacent pairs. Keep the existing large-mesh path.

**Windows queue progress, measured on 1.4.3.** In the opening cave compare the existing schedule, signaling alone, and checking progress after at least 48 or 96 draws. Rotate in 120-frame windows ABCD BADC CDAB DCBA from 2,641. Frames 4,561–8,400 averaged 47.94, 48.32, 48.61 and 47.84 FPS. Compare the original A and 48-draw B in ABBA BAAB BAAB ABBA order. Doorway frames 2,641–5,760 averaged 51.49 and 52.25 FPS, with B faster in nine of thirteen pairs. Cave frames 2,641–8,400 averaged 49.85 and 49.35 FPS. Reverse the order on a second cave run and the rates were 48.90 and 50.00 FPS. Combining the two orders at matching frame numbers gave 49.37 and 49.68 FPS, with B faster in eighteen of twenty-four pairs. Mean window P95 was effectively unchanged at 21.67 ms. Over frames 4,561–8,400 the two orders combined averaged 48.17 and 48.37 FPS. The improvement is small and scene dependent.

**Windows queue progress in the launcher, current for 1.4.3.** With native docked rendering and hitch tracing, the doorway averaged 50.99 FPS and 1,005 draws per frame over 2,641–5,760. The cave averaged 46.93 FPS and 1,196 draws per frame over 3,961–6,000. The preceding launcher runs had 957 and 1,138 draws per frame and higher raw frame rates. Camera positions differed. Use alternating runs to compare schedules. Wall and game times totaled 61.1809 and 61.1787 seconds at the doorway and 43.4820 and 43.4527 seconds in the cave. Both runs reached frame 6,000 and submitted non-silent audio. Stable 60 FPS remains open.

**Windows direct constant snapshot sizes, measured on 1.4.3.** Over frames 4,561–8,400 in the opening cave, the first direct vertex block saw about 495 bindings per frame outside CPU projection, including 293 misses. Bypassing its cache did not consistently help. Compare the existing snapshots A and the statically bounded first page B including CPU projection. Alternate every 120 frames in ABBA BAAB BAAB ABBA order from 2,641 and reverse the order in a separate run. Cave frames 2,641–8,400 averaged 49.75 and 48.96 FPS in forward order and 48.95 and 50.20 FPS in reverse. Combining matching windows gave 49.34 and 49.57 FPS. Over 4,561–8,400, A and B averaged 48.12 and 48.55 FPS with mean window P95 of 22.10 and 21.83 ms. Doorway frames 2,641–5,760 in forward order gave 50.51 and 50.91 FPS. The smaller snapshot changes cache sharing. The second block had about 1.1 versus 5.1 misses per frame, increasing direct uploads attributed to that slot from about 330 to 1,116 bytes. These results do not establish a reduction in total uploaded bytes.

**Windows bounded direct snapshots in the launcher, current for 1.4.3.** With hitch tracing and native docked rendering the moving doorway averaged 50.51 FPS and 1,101 draws per frame over 2,641–5,760. The cave averaged 46.34 FPS and 1,226 draws per frame over 3,961–6,000. Both rates were lower and both draw counts higher than in the preceding launcher tests. Use the alternating comparisons above for attribution. The wall and game clocks advanced 61.7779 and 61.7708 seconds at the doorway and 44.0182 and 43.9771 seconds in the cave. Both runs reached 6,000 frames with non-silent audio. To check CPU projection, repeat the doorway route holding forward for six seconds at frame 3,960 and then stop. Frames 4,561–5,760 averaged 53.99 FPS. The last three 120-frame windows each reused seven draws and omitted 596,817 indices per frame. Stable 60 FPS remains open.

**Windows GPU timing after bounded snapshots, measured on 1.4.3.** In the native docked opening cave with GPU and hitch timing, frames 3,961–6,000 averaged 21.962 ms between presents. The GPU span was 18.945 ms including 1.840 ms between command lists and 1.548 ms for feedback copies. The 9.511 ms CPU fence wait overlaps GPU execution. At frame 5,017, two passes on the same full-size RGBA8 attachment took 3.585 ms for 218 draws and 2.461 ms for 17 draws. In a separate run time passes every 37 frames after 3,960, adding per-draw timestamps every other sample. The passes starting with `ebe45c2491a486f6` and `fcd1a8d9b3189c36` took medians of 2.811 and 1.754 ms over 55 observations each. In the latter pass, draws using the initial pixel program averaged 1.037 ms combined over 20 instrumented frames after 4,560.

**Windows damage flag ordering, rejected on 1.4.3.** Reproduce the installed `fcd1a8d9b3189c36` tile DXIL byte for byte. Compare original A, moving wave marking before shading B, marking the first active lane's tile before iterating the remaining bits C, and both D. Rotate ABCD BADC CDAB DCBA in 120-frame windows from 2,641. Sample GPU draw time every 12 frames at offset six. Over 4,561–8,400, the 76, 80, 80 and 80 samples with six matching draws had combined medians of 1.184, 1.167, 1.182 and 1.171 ms. Frame rates were 45.38, 45.32, 45.82 and 45.72 FPS. C reduced the mean list gap from 1.619 to 1.464 ms while D increased GPU time excluding gaps from 17.535 to 17.559 ms. Neither isolated a repeatable whole-frame gain from marking. Keep the installed shader.

**Windows feedback tile geometry, measured on 1.4.3.** Keep pixel marking and copy rectangles in sync. Clamp the tile index on each axis and extend the last rectangle to the image edge. In the native opening cave with GPU timing, rotate ABCD BADC CDAB DCBA in 120-frame windows starting at 2,641. A uses the original 480×270 cells. In the first run B, C and D used 512×256, 256×256 and 512×128 cells with 4×4, 8×4 and 4×8 grids. Over 4,561–8,400, the tiled refreshes averaged 0.187, 0.173, 0.293 and 0.296 ms per frame. In the second run use 512×512, 1024×256 and 512×384 cells with 4×2, 2×4 and 4×3 grids. Tiled times were 0.170, 0.147, 0.148 and 0.151 ms. All feedback copies combined took 1.271, 1.261, 1.272 and 1.269 ms. The extra commands at 32 tiles were costly. Coarser grids did little for overall feedback time. Retain the original grid.

**Windows full feedback copy bands, rejected on 1.4.3.** In a separate native cave run, keep the installed tile shader and grid. For unconditional 1920×1080 single-mip, single-slice RGBA8 UNORM, R32 float and R11G11B10 float snapshots, compare CopyResource A against CopyTextureRegion in horizontal bands of 512 rows B, 256 rows C or vertical bands of 512 columns D. Copy the full remaining edge in every case. Rotate ABCD BADC CDAB DCBA every 120 frames from 2,641 with GPU timing. In frames 4,561–8,400, the selected copies averaged 1.208, 1.204, 1.212 and 1.234 ms per frame across 8.12–8.15 snapshots per frame. Total feedback time was 1.519, 1.515, 1.522 and 1.546 ms respectively. Rates were 46.61, 46.54, 46.66 and 46.66 FPS. Changing copy shape alone did not improve throughput.

**Windows second full-screen exchange, measured on 1.4.3.** In the opening cave at every 30th present from 4,560 through 6,000, no full-size repeat snapshot had an empty write interval. Earlier, `68df1e7eb23b78c7` and `377f601611c40bdb` covered a full R11G11B10 target before the existing exchange. In 128 observations every twelve presents, all passed the XY and render-state checks. The vertex program doubles XYZ with W equal to one. Check the uploaded binary16 Z of each vertex as well. The pixel DXIL stores all channels without discard when alpha testing is off.

Alternate the installed single exchange A and two exchanges B in 30-frame windows ABBA BAAB BAAB ABBA from the start. In the 26 complete windows with the extra pair every frame from 3,091 through 3,870, mean GPU feedback time fell from 0.997 to 0.744 ms. GPU span fell from 13.085 to 12.759 ms. Wall times from the 30-frame tick counts averaged 17.59 and 17.27 ms. This saving concerns the opening effect. It does not extend to the subsequent walk. In a separate run, every 60 presents draw with a contrasting clear outside guest counting, restore the original target contents from the sampled source, draw normally and read back both outputs. All 26 samples for each of the two exchanges matched byte for byte at 1920×1080.

**Windows two exchanges in the launcher, current for 1.4.3.** With native docked rendering and hitch tracing, all fourteen opening samples with an XYZ exchange also recorded the second exchange in the same frame. No sampled XYZ exchange occurred on the moving doorway route. Both runs reached frame 6,000 with non-silent audio. Doorway frames 2,641–5,760 averaged 50.13 FPS and advanced 62.2266 wall seconds and 62.2262 game seconds. Opening cave frames 3,961–6,000 averaged 46.74 FPS and advanced 43.6426 wall seconds and 43.6408 game seconds. Neither measured movement interval demonstrates the opening effect saving. Stable 60 FPS remains open.

**Windows pixel flag stores, rejected on 1.4.3.** In the moving cave sequence
at native docked resolution, shader `8f470f5ce5864df7` writes the same flag
to many repeated addresses. Across frames 4561–8400, 120-frame windows
averaged 45.20 FPS unchanged, 45.40 with simplified address math, 46.15
with stores matching the first lane coalesced and 45.97 with both changes.
GPU time excluding list gaps stayed within 17.29–17.32 ms. A second run
alternating the original and coalesced stores every six frames produced
320 matched pairs with seven draws each. Mean GPU time for those draws
went from 0.269 to 0.272 ms. The 0.020 ms GPU span reduction was smaller
than the 0.047 ms standard error of paired differences. Keep the original.

**Windows queue gaps on 1.4.3, current.** Sampled every eighth frame
from 4561 through 6000 in the moving cave at native docked resolution.
The fourth early list had already signaled before closing the fifth
in 129 of 180 samples. Its mean gap to the next list was 0.608 ms
in those samples and 0.024 ms in the other 51. The fifth list showed
the same pattern (0.587 versus 0.030 ms). In balanced 120-frame windows
over frames 4561–8400, checking progress every 16 or 4 draws with a
48-draw minimum gave 46.80 and 47.53 FPS. Reducing the minimum to 24
gave 46.90 and 46.06 FPS respectively. With the minimum held at 48,
a repeat with 16 paired windows reversed the result. Checking every
four draws moved the mean interval from 22.33 to 22.76 ms, mean window
P95 from 24.26 to 24.70 ms and GPU gaps from 2.11 to 2.50 ms. Retain
the 16-draw check and 48-draw minimum. Even excluding measured list
gaps the baseline GPU span was 17.02 and 17.42 ms in the two runs.

**Windows normal packing, rejected on 1.4.3.** The original DXIL for
`6b7e2469fc6d930c` reproduced byte for byte. Evaluating both sign and
NaN predicates without short circuiting reduced conditional branches
from five to two. Two other NaN tests take integer-derived array layers.
In the opening cave, rotate original, sign change, layer test removal
and both in balanced 120-frame windows. Over frames 4561–8400, samples
with 58 matching draws averaged 0.5739, 0.5771, 0.5727 and 0.5731 ms
on the GPU (79, 80, 77 and 80 samples). The largest saving was below
the standard error of the baseline mean (0.0023 ms). Mean window P95
was 23.04, 23.06, 22.97 and 23.28 ms. Retain the original shader.

**Windows first submission around visibility queries, rejected on 1.4.3.**
In the moving cave, change only the 1200-draw plan. Balanced 120-frame
windows over frames 4561–8400 gave 46.48, 46.94, 46.55 and 46.98 FPS
starting at draws 128, 64, 160 and 188. At 64 the mean interval outside
the GPU span fell from 2.766 to 2.396 ms but list gaps grew from 1.422
to 1.604 ms. In a second run, adding a list at 64 without a progress
signal and keeping 188 as the next threshold gave 46.86 versus 45.08
FPS unchanged. A repeat averaged under 1200 draws per frame and selected
the modified plan only intermittently (47.82 versus 48.15 FPS).

Disable GPU profiling, record the actual plan and timestamp each return
from Present. Alternate original A and the extra list B in 12-frame
windows ABBA BAAB BAAB ABBA from frame 2641. Discard the first interval
of each window. In frames 4561–8400, 156 pairs used the 1200-draw plan
for all 11 retained intervals on both sides. Mean intervals were 20.793
and 20.789 ms, with P95 of 22.181 and 22.222 ms. The paired mean change
was −0.0034 ms with a standard error of 0.0318 ms. Retain the original
submission plan.

**Windows R32 feedback reuse, rejected on 1.4.3.** In the moving cave
sample every twelfth frame from 4561 through 6000. Include both passes
of the visibility predicate in the GPU timestamps. In 120 samples the
R32 copy for the later reader of `ef4cf269db6e5016` averaged 0.224 ms
and its RGBA8 copy 0.055 ms. A separate writer trace found two draws
of `fcd1a8d9b3189c36` and ten of `91ed376900f38de5` writing slot 7
since the previous R32 snapshot in 11 of 13 samples. The old snapshot
cannot be reused unchanged.

Extend the last 4×4 damage mask through the second writer. Check the
source and write count before refreshing only marked tiles. Alternate
ABBA BAAB BAAB ABBA in 12-frame windows starting at 2641 and omit
the first interval in each window. Discard two preliminary comparisons
because the original shader still incurred extra mask clears. Enabling
early depth alone on the second writer took 21.097 versus 21.077 ms
over 160 pairs in frames 4561–8400. With the extra baseline clears
removed, all 18 sampled R32 images matched the full 1920×1080 source
byte for byte. Exclude readback windows. In 141 pairs with the tile
path observed in the candidate window, mean frame time went from
21.090 to 21.135 ms and P95 from 22.529 to 22.617 ms. Only 62 pairs
improved. Keep the existing visibility predicate and full R32 copy.

**Windows driver constants and aligned vertex streams, rejected on 1.4.3.**
Run three independent native docked cave tests. Alternate original A
and candidate B in 12-frame windows ABBA BAAB BAAB ABBA starting at
2641. Timestamp each Present return. Over frames 4561–8400, omit the
first interval in each window and compare 160 adjacent pairs per run.

| Candidate | Work avoided per candidate frame | Mean A / B (ms) | P95 A / B (ms) | Faster pairs |
|---|---|---|---|---|
| Check graphics storage ranges and base instance before assembling the driver block | 268 of 301 builds | 21.157 / 21.135 | 22.718 / 22.812 | 86 |
| Load two adjacent four-byte attributes together when vertex counts match | 10 second traversals across 9542 vertices | 21.678 / 21.647 | 23.033 / 23.042 | 72 |
| Retain realigned streams of at least 4 KiB with source validation in the packed vertex cache | 10 uploads totaling 73684 bytes | 20.328 / 20.326 | 21.990 / 21.975 | 76 |

Each mean saving was below the paired standard error (0.041, 0.069
and 0.035 ms respectively). Keep the existing paths. Compare within
each run as the camera position and workload vary between launches.

**Windows compute overlap after queue progress, rejected on 1.4.3.**
Sample every 37th frame of the native opening cave over 4561–6000.
Across 39 samples dispatches averaged 0.480 ms combined, including
0.203 ms for `52fe86139d69346d`. The 20 samples with per-draw timestamps
averaged 22.813 ms GPU span versus 21.247 ms in the 19 without. Use
the dense trace to locate work only.

Repeat with timestamps around the clear and queue splits. Alternate ABBA
BAAB BAAB ABBA in 12-frame windows from 2641 and exclude the first
present interval per window. Over 4561–8400 the clear always preceded
the first draw in the first list. Using 64 threads reduced its mean
from 0.203 to 0.011 ms but combined gaps rose from 1.506 to 1.722 ms.
CPU recording through submission averaged 11.248 and 11.227 ms. Mean
present interval went from 21.512 to 21.524 ms. In a separate run,
submitting the scalar clear in its own list reduced the first gap from
0.239 to 0.036 ms but total gaps grew from 1.476 to 2.257 ms. Mean
interval increased from 21.383 to 21.608 ms and P95 from 23.088 to
23.928 ms. Keep the scalar dispatch together with the first draws.

**Windows half-resolution light draws, inconclusive on 1.4.3.**
For `bd4e74e3bae22b17` compare the original, issuing the independent
normal sample earlier, simplifying sign and material tests, and both.
Rotate ABCD BADC CDAB DCBA in 12-frame windows from 2641. Sample at
offset six. Over cave frames 4561–8400 each policy had 80 samples with
nine matching draws. Median combined GPU times were 0.4474, 0.4483,
0.4475 and 0.4472 ms. Mean intervals excluding the first per window
were 21.317, 21.249, 21.227 and 21.270 ms. Candidates won 46, 41 and
40 of 80 comparisons within four-window groups. Keep the original.

**Windows GPU uniform allocation, measured on 1.4.3.** In the native
opening cave, 30 CPU traces showed a median 216 µs in uniform slot 3.
The GPU-patched snapshot is 1024 bytes. Alternate original and recycled
allocations in 12-frame windows ABBA BAAB BAAB ABBA from frame 2641.
Over 4561–8400 every candidate frame reused one allocation. With GPU
profiling, allocation time fell from 0.272 to 0.001 ms and recording
through submission from 11.012 to 10.765 ms. GPU span stayed near
18.41 ms. With only present intervals, excluding window boundaries,
mean time went from 20.606 to 20.577 ms in the cave and 19.970 to
19.933 ms over 2641–5760 at the stone doorway. Both differences were
smaller than their paired standard errors. A separate 1433600-byte
storage upload cost a median 0.149 ms before write tracking.

**Windows single retained uniform buffer, current on 1.4.3.** The
one-slot build passed the changed-value storage copy test. On two
6000-frame launcher runs with hitch tracing, reflected binding time
averaged 2.455 ms at the doorway and 2.659 ms in the cave, previously
2.689 and 2.934 ms. Doorway frames 2641–5760 averaged 50.42 FPS with
61.8828 wall and 61.8797 game seconds. Cave frames 3961–6000 averaged
47.21 FPS with 43.2131 wall and 43.2128 game seconds. Both submitted
non-silent audio. The CPU saving is repeatable. These runs do not
establish a repeatable frame rate improvement or stable 60 FPS.

**Windows watched storage, measured on 1.4.3.** Across 122 adjacent
frame samples after frame 4560 in the opening cave the full 1433600-byte
storage input stayed identical. The 131584-byte buffer had GPU writes
and a median of 33 changed guest bytes. Keep its ordinary upload.

Alternate original A and write watch B in 12-frame windows ordered
ABBA BAAB BAAB ABBA from 2641. Exclude the first interval per window.
Over cave frames 4561–8400, B skipped 1820 uploads in 1920 frames.
Mean frame time fell from 20.399 to 20.288 ms with 106 of 160 pairs
faster and paired standard error 0.029 ms. P95 was 21.922 and 21.933 ms.
Comparing a separate CPU copy skipped the same number but saved only
0.009 ms on average. At the doorway over 2641–5760, write watch skipped
1479 uploads in 1560 frames. Mean time fell from 19.392 to 19.303 ms
with 85 of 130 pairs faster and paired standard error 0.072 ms.

**Windows watched storage in the launcher, current for 1.4.3.** In
6000-frame native docked runs with hitch timing, storage upload CPU
time fell from 0.267 to 0.152 ms at the doorway and from 0.307 to
0.161 ms in the cave. The doorway route ended climbing a wall and
averaged 108.2 uploads per frame versus 88.6 previously. Use the
alternating windows above to compare policies. Doorway frames 2641–5760
averaged 50.65 FPS with 61.5909 wall and 61.5900 game seconds. Cave
frames 3961–6000 averaged 47.47 FPS with 42.9816 wall and 42.9804 game
seconds. Both runs submitted non-silent audio. Stable 60 FPS remains open.

**Windows storage refresh and lookup, rejected on 1.4.3.** Alternate
original and candidate in 12-frame windows ABBA BAAB BAAB ABBA from
2641. In the native opening cave over 4561–8400 exclude the first
interval of each window. Use separate runs for the three comparisons.

The 131584-byte writable buffer had a dedicated GPU readback from the
preceding fence. Verify the entire suffix against that readback before
uploading only the first 512 bytes. All 1920 candidate frames qualified
but mean time rose from 21.250 to 21.283 ms and P95 from 23.011 to
23.432 ms with GPU profiling. Exactly 80 of 160 pairs improved.

Across 40 samples starting at 4572 and spaced 36 frames apart,
`fd06fe9fe642921a` ran three times per frame with 12 storage bindings.
Median CPU storage preparation and resource binding were 19.5 and
21.0 µs per dispatch. With present intervals only, checking existing
storage before repeating guest validation found 680 of 774 requests
per frame. Mean time changed from 20.327 to 20.316 ms with a paired
standard error of 0.050 ms. A separate direct index checking address,
extent and alignment also bypassed preparation for fully covered sets.
It hit 360 of 469 remaining requests per frame but mean time went from
19.746 to 19.778 ms and only 81 of 160 pairs improved. Keep the current
storage path.

**Windows consecutive instances, measured on 1.4.3.** In the native
docked opening cave, 47 sampled frames each contained 50 draws with
vertex shader `31b6d8ef29366305` and pixel shader `3961213947c9604f`.
They produced 400 vertex invocations, 500 triangles and zero pixel
invocations per frame. Six command traces showed no intervening
operations, five unit-step streams and base instances 0 through 49.
Keep the depth and sample tests. Combining this run into one draw
saved 49 submissions in all 1920 candidate frames. Alternate 12-frame
windows ABBA BAAB BAAB ABBA from frame 2641 with intervals only. Over
4561–8400, excluding each window's first interval, mean frame time fell
from 20.712 to 20.411 ms and P95 from 22.231 to 22.002 ms. The paired
standard error was 0.047 ms and 135 of 160 pairs improved.

**Windows general instance grouping, current for 1.4.3.** With the
same alternating windows and the general pipeline checks, 1899 of
1920 candidate cave frames combined the 50 draws. Mean time fell from
21.211 to 20.965 ms and P95 from 22.987 to 22.593 ms. The paired
standard error was 0.053 ms and 117 of 160 pairs improved. At the
doorway over frames 2641–5760, mean time fell from 19.333 to 19.230 ms
and P95 from 20.725 to 20.562 ms. The paired standard error was
0.046 ms and 83 of 130 pairs improved.

In separate 6000-frame launcher runs with hitch timing, the doorway
averaged 50.09 FPS over 2641–5760 with 62.2845 wall and 62.1514 game
seconds. The walk ended facing the camera instead of climbing the wall
as in the previous run. Cave frames 3961–6000 averaged 48.07 FPS with
42.4225 wall and 42.4279 game seconds. Both runs submitted non-silent
audio. Use the alternating tests to isolate the effect of grouping.
Stable 60 FPS remains open.

**Windows storage ordering, measured on 1.4.3.** Run the native docked
opening cave over 4561–8400 with frame intervals only. Alternate A and B
every 12 frames in ABBA BAAB BAAB ABBA order from 2641. Omit the first
interval per window. In separate runs, clearing CPU lookup tables during
the GPU wait took 0.041 ms and changed the mean interval from 20.469 to
20.473 ms. Batching the 133 UAV barriers into 116 calls changed it from
20.765 to 20.858 ms. Checking for consecutive reads only when every
bound buffer was read-only removed 16 barriers per frame and changed
the mean from 20.277 to 20.244 ms with paired standard error 0.037 ms.
Keep the original scheduling for CPU cleanup and barrier submission.

Tracking reads on each buffer independently removed 39 and 38 barriers
per frame in two cave runs. Mean intervals fell from 20.653 to 20.557
and 20.424 to 20.386 ms. At the doorway over 2641–5760 the same check
removed 31 barriers and changed the mean from 19.289 to 19.228 ms with
paired standard error 0.087 ms. Replacing the full binding scan with the
per-buffer state machine in the cave left 93 barriers per frame. Mean
interval fell from 20.741 to 20.670 ms and P95 from 22.176 to 22.086 ms.
The paired standard error was 0.031 ms and 92 of 160 pairs improved.

**Windows per-buffer ordering in the launcher, current for 1.4.3.**
With hitch timing over 6000 frames per route, doorway frames 2641–5760
averaged 50.95 FPS with 61.2326 wall and 61.2290 game seconds. Cave
frames 3961–6000 averaged 47.70 FPS with 42.7683 wall and 42.7687 game
seconds. Both runs submitted non-silent audio. The earlier cave run
averaged 48.07 FPS. The 1200-draw plan appeared in 13 of 21 sampled
plans here and 4 of 21 previously. Use the alternating measurements
above for attribution. Stable 60 FPS remains open.

**Windows submission timing after storage ordering, measured on 1.4.3.**
At native docked resolution, alternate A and B in 12-frame windows
ABBA BAAB BAAB ABBA from 2641. Timestamp each Present return and drop
the first interval per window. Allowing two extra early lists after
the sixth fence completed with more than 192 estimated draws remaining
triggered in only 22 of 1920 candidate cave frames. Mean frame time
changed from 20.308 to 20.292 ms with paired standard error 0.035 ms.
Retain six early submissions.

Compare the two existing schedules at the same workload. The old 900
row used 208/304/352/432/560/880 and the 1200 row used
128/272/416/464/560/896. First force each row whenever either applies.
Then reverse the order and compare using the second row throughout
against automatic selection. In doorway frames 2641–5760 and cave
frames 4561–8400, restrict each pair to matching intervals where the
old selector chose the 900 row on both sides. Require at least eight
such intervals per pair. Values below put the old row first in both runs.

| Route and order | Pairs | Mean interval (ms) | P95 (ms) | Paired saving ± standard error (ms) |
|---|---:|---:|---:|---:|
| Doorway, original | 96 | 19.411 / 19.107 | 20.950 / 20.698 | 0.311 ± 0.054 |
| Doorway, reversed | 94 | 19.331 / 19.122 | 20.646 / 20.595 | 0.209 ± 0.046 |
| Cave, original | 146 | 20.094 / 19.867 | 21.544 / 21.322 | 0.226 ± 0.031 |
| Cave, reversed | 149 | 20.717 / 20.572 | 22.210 / 22.056 | 0.144 ± 0.040 |

Use 128/272/416/464/560/896 from 900 draws. The existing smaller
segment behavior, queue progress checks and storage copy boundary stay
in effect. This supersedes the earlier two-row schedule for v720896.

**Windows single schedule in the launcher, current for 1.4.3.** Run
6000 frames with hitch timing. Doorway frames 2641–5760 averaged
51.31 FPS with 60.8013 wall and 60.7969 game seconds. Cave frames
3961–6000 averaged 46.92 FPS with 43.4758 wall and 43.4781 game seconds.
Both routes submitted non-silent audio. The earlier standalone cave run
averaged 47.70 FPS. All 12 cave samples from frame 4681 through 6001
had smoothed counts above 1200, where the two configurations use the
same thresholds. The alternating tests isolate the lower-count change.
Stable 60 FPS remains open.

**Windows visible feedback followers, inconclusive on 1.4.3.**
With the single submission schedule, split guest occlusion intervals
around consecutive readers every 30 presents from 4560 through 6000.
Keep all intervals in the guest sum. All 49 opening cave samples had
two draws of `51fe12eb80dcf4c5` / `ef4cf269db6e5016` sampling slots
0 and 7. The first passed zero samples every time. The second passed
a median 62154 samples and needed both snapshots in every sample.
This differs from the earlier run with a visible first reader.

At native docked resolution alternate the existing path A and candidate
B every 12 frames in ABBA BAAB BAAB ABBA order from 2641. Omit the first
interval of each window. If a second draw used the preceding group's
snapshots, take ordinary copies for the next group. Over cave frames
4561–8400, mean A/B intervals were 20.552/20.501 ms. Also omitting the
optional first-reader query split gave 19.884/19.833 ms. Reversing the
order gave 20.713/20.753 ms. All 1920 candidate frames in each run
correctly predicted reuse. At the doorway over 2641–5760, the latter
policy gave 19.314/19.378 ms and only 379 of 415 predictions matched.
Keep the current visibility test. Even perfect prediction in the cave
did not give a repeatable improvement.

**Windows presentation texture state, rejected on 1.4.3.** In the
same cave comparison leave the uncropped source in COPY_SOURCE until
its next use. An initial diagnostic failed at capture 3000 with
`Close command list failed (0x80070057)`. The readback helper recorded
two transitions with identical source and destination states. Guard
both transitions in this experiment. All eight captures then succeeded
through frame 8400. In all 1920 candidate frames the previous state was
RENDER_TARGET. Mean intervals rose from 20.014 to 20.050 ms and P95
from 21.565 to 21.615 ms. Retain the immediate restore after presenting.

**Windows depth query geometry, measured on 1.4.3.** In the native
docked cave, sample command list boundaries every seven frames over
4561–6000. Across 206 samples, mean GPU span was 17.488 ms including
0.498 ms between lists. The final list averaged 7.875 ms with seven
lists and 7.920 ms with eight. Sampled and unsampled frames averaged
20.250 and 20.132 ms. A separate CPU trace found one guest submit per
frame and 0.568 ms on average from submit entry through the first list.

In seven traces every 240 presents from 4560, the first 230 draws
included 192 indexed tests with vertex program `59c6a76fdda5103c`.
Each used 192 indices. The vertex stream and index data stayed bound
while the 64-byte transform at vertex uniform slot 1 changed address.
Keep the individual draws and samples-passed reports. In a diagnostic
run repeat the original read-only draw under an independent query
every seventh frame. All 68508 comparisons across 479 sampled frames
matched, including 8777 positive counts.

With only frame intervals enabled, alternate original and geometry
reuse in 12-frame windows ABBA BAAB BAAB ABBA from 2641, excluding
the first interval of each window. Cave frames 4561–8400 averaged
190.6 reused draws per candidate frame. Mean time fell from 20.156 to
20.012 ms and P95 from 21.581 to 21.544 ms. Paired standard error was
0.034 ms and 115 of 160 pairs improved. Doorway frames 2641–5760 averaged
122.7 reused draws. Mean time fell from 19.200 to 18.997 ms and P95
from 20.997 to 20.834 ms. Paired standard error was 0.055 ms and 82
of 130 pairs improved.

**Windows repeated depth queries in the launcher, current for 1.4.3.**
The integrated path requires read-only depth and active sample counting.
In two native docked 6000-frame runs with hitch timing, doorway frames
2641–5760 averaged 52.52 FPS with 59.3928 wall and 59.3548 game seconds.
The route finished climbing a wall. Cave frames 3961–6000 averaged
48.48 FPS with 42.0650 wall and 42.0661 game seconds. Both runs submitted
non-silent audio. Use the paired measurements above for the effect of
geometry reuse. Stable 60 FPS remains open.

**Windows affine depth instances, measured on 1.4.3.** Seven cave
samples, every 240 frames from 4560 to 6000, each had 287 depth draws
using `7134697f0716c7e6` and `607bd409ec4ee6e4`. Attribute zero is
position. Vertex slot 4 supplies three affine rows at b1 and slot 1
supplies the shared projection. The base pixel program writes a
constant with no attached color target. Alpha testing is excluded.
Rebinding fewer constants for the earlier occlusion tests saved
0.005 ms with paired standard error 0.032 ms. Reusing pipeline state
alone for the shadow draws saved 0.011 ms with standard error
0.032 ms. Neither experiment shipped.

The first batching experiment still replayed each nested binding list.
It saved 0.072 ms in the cave and 0.074 ms at the doorway. Reversing
the cave windows cost 0.043 ms with paired standard error 0.161 ms.
In a separate check every five frames from 2640 through 6000, rotate
the group selected for comparison. Save the initial depth, draw the
instances, restore depth and replay the separate draws. Of 553 maps,
537 changed depth. All 102322496 depth pixels matched. The two vertex
variants built by the translator matched the diagnostic binaries.

The integrated matcher consumes the validated calls and preserves
their final bindings. Reverse the original ABBA BAAB BAAB ABBA
schedule in 12-frame windows from 2641 and omit each window's first
interval. Cave frames 4561–8400 averaged 124.65 fewer draws. Mean time
fell from 19.725 to 19.673 ms and P95 from 21.153 to 21.142 ms. Paired
standard error was 0.028 ms and 100 of 160 pairs improved. Doorway
frames 2641–5760 averaged 148.61 fewer draws. Mean time fell from
19.406 to 19.192 ms and P95 from 21.556 to 20.988 ms. Paired standard
error was 0.064 ms and 81 of 130 pairs improved.

**Windows affine depth instances in the launcher, experimental.**
Use `DM_D3D12_AFFINE_INSTANCES=1` with the optional variants. Keep
this off by default. With hitch timing and native docked rendering,
the doorway run averaged 51.66 FPS over frames 2641–5760 with 60.3977
wall and 60.3956 game seconds. The character stayed by the doorway
instead of climbing. In separate cave launches, frames 3961–6000
averaged 47.43 FPS with batching, 49.50 FPS in the previous host and
48.69 FPS with batching again. The character stopped at different
positions. The small paired improvement has not translated into a
repeatable gain across moving launches. In two runs of the same host,
omit forward input at frame 3960 to keep the camera and player at
the entrance. Frames 3961–6000 averaged 49.27 FPS disabled and
49.94 FPS enabled. At frame 5160 the torch was at different positions.
This single stationary comparison does not establish a gain while
moving. Stable 60 FPS remains open.

**Windows continuous cave movement, measured on 1.4.3.** In a test
build publish the forward key through the host HID path immediately
after present 3960. Alternate forward and back every 120 presents,
releasing the previous key first. Release the last key at 7800. Use
a fresh save directory for each run. Verify movement from the button
logs and the captures at 4200, 5520 and 7800. This aligns input to
presents. Game time and the exact position can still vary.

Use the affine instance comparison above with both orders. Each
120-frame leg contains five pairs of 12-frame windows. Exclude each
window's first interval, including the intervals following captures.
Over frames 3961–7800 the reverse order saved 128.49 draws per enabled
frame. Mean intervals were 20.667 ms disabled and 20.588 ms enabled,
with P95 22.933 and 23.121 ms. The forward order saved 124.39 draws
and gave means of 20.523 and 20.470 ms with P95 22.518 and 22.407 ms.
Average both orders by leg. Of 32 legs, 21 improved. The mean saving
was 0.066 ms with standard error 0.048 ms across legs. Keep the
experiment off by default.

In a third comparison, batch before resource binding and omit the
original pipeline and first matrix binding for each batch. Mean
intervals were 20.034 ms disabled and 20.011 ms enabled with standard
error 0.042 ms across legs. There was no clear gain over normal replay.

**Windows feedback layer indices, measured on 1.4.3.** Sample the
continuous cave route every 53 presents at offset 7. The 73 sampled
frames averaged 20.135 ms GPU span versus 18.782 ms for the other
frames. Use these timestamps to locate work. The 87291 timed draws
included 482 with pixel program `fcd1a8d9b3189c36` at 1.639 ms per
sampled frame combined. In a separate run with pipeline statistics,
the slowest draw of this group used 44259 indices in all 73 samples.
It had a median 5521 vertex and 1429688 pixel shader invocations.
Draw time correlated with pixel count at 0.969.

The tile shader reads three unsigned eight-bit array layers. Reproduce
the installed DXIL before comparing original A, explicit mip zero for
the three feedback samplers B, integer layers C and both D. Alternate
ABDC BCAD CDBA DACB in four-frame windows from 3961. Omit each window's
first interval. Mean times for the 44259-index draw through 7800 were
1.338, 1.321, 1.285 and 1.298 ms. The player climbed a wall during this
run. Exclude it from whole-frame comparisons.

For the two-way comparison, reverse movement every 60 presents instead
of 120. Use the original A and integer layers B for all draws with
the tile program. Time the 44259-index draw separately. Alternate
ABBA BAAB BAAB ABBA in six-frame windows over 3961–7800, then invert
the schedule on the next run. Omit the first interval in each window.
Mean draw times fell from 1.342 to 1.281 ms and from 1.422 to 1.353 ms.
Of 320 paired windows in each run, 278 and 290 improved. Mean present
intervals fell from 20.581 to 20.425 ms and from 20.756 to 20.619 ms.
The paired standard errors for present intervals were 0.065 and 0.086
ms. The regenerated tile variant matched the tested binary. The base
pixel shader stayed byte-identical.

**Windows integer layers in the launcher, current for 1.4.3.** With
native docked rendering, hitch timing and the updated tile binary,
doorway frames 2641–5760 averaged 50.84 FPS with 61.3662 wall and
61.3666 game seconds. The player climbed near the doorway. Cave frames
3961–6000 averaged 48.99 FPS with 41.6331 wall and 41.6345 game seconds.
Both runs completed 6000 frames with non-silent audio and tile queries.
Use the paired comparisons for performance attribution. Stable 60 FPS
remains open.

**Windows terrain shader experiments, measured on 1.4.3.** Repeat
the 60-present cave movement with the four-way order above. Only
two of 183 pixel programs in the trace matched the integer layer
rewrite. The other program accounted for 0.052 ms per sampled frame.
For the 44259-index draw, grouping the three affine row pairs in the
pixel shader reduced DXIL constant loads from 28 to 22. Original,
grouped, earlier texture samples and both took 1.341, 1.323, 1.337 and
1.343 ms. Moving the rows, indices alone or rows and layer numbers to
flat vertex outputs took 1.441, 1.374 and 1.443 ms versus 1.347 ms.
The two stages shared the relevant buffers in all 3840 frames.
Packing the 28 used components of 13 varyings into eight or nine slots
took 1.288 and 1.279 ms versus 1.290 ms. Eight slots with grouped
constants took 1.288 ms. Retain the existing varyings and loads.

**Windows feedback writer history, measured on 1.4.3.** On the same
route no subsequent predicated copy used the 44259-index draw's flags
in 960 control frames. In a diagnostic build, selecting the ordinary
pixel shader, the matching early-depth unmarked shader or the latter
with unconditional copies took 1.188, 1.153 and 1.154 ms versus
1.279 ms. Tracking only the largest indexed writer selected an
unmarked draw on 439 of 1920 candidate frames.

Track individual meshes and use both orders of the six-frame
comparison over 3961–7800. All 1920 enabled frames in each run
selected the unmarked shader on the expensive draw. Mean draw time
fell from 1.355 to 1.218 ms and from 1.313 to 1.186 ms, improving
309 and 311 of 320 pairs. Mean present intervals fell from 20.889
to 20.674 ms and from 20.801 to 20.753 ms with paired standard errors
of 0.055 and 0.062 ms. In a separate run force unmarked draws every
120 presents and compare refreshed snapshots every 60 presents from
3000 to 6000. All 138 images at 1920×1080 matched their sources,
including 99 after forced omissions.

**Windows large feedback writers, measured on 1.4.3.** Without GPU
timestamps compare the original A and per-mesh history B in 12-frame
windows ABBA BAAB BAAB ABBA from 2641, omitting the first interval
of each window. Over doorway frames 2641–5760 the mean interval rose
0.079 ms and 0.033 ms in opposite orders. In the second run, 73 pairs
mostly switched three small draws totaling 3963 indices. Those pairs
cost 0.115 ms on average. Keep the tile program on smaller draws.
Use 32768 indices as a cost threshold between the common 26634-index
doorway mesh and the 44259-index cave mesh. Correctness still depends
on the whole-image fallback.

With this threshold, reverse movement every 60 presents in the cave
and compare the same 12-frame schedules over 3961–7800. Each of 1920
enabled frames per run switched only the 44259-index draw. Mean time
fell from 20.596 to 20.327 ms and P95 from 22.839 to 22.610 ms.
In reverse order the means fell from 20.415 to 20.343 ms and P95
from 22.562 to 22.476 ms. Paired standard errors were 0.067 and
0.063 ms. Of 160 pairs per run, 109 and 93 improved.

**Windows feedback writer history in the launcher, current on 1.4.3.**
Use native docked rendering and hitch timing. Over doorway frames
2641–5760 the candidate averaged 51.84 FPS with 60.1847 wall and
60.1814 game seconds. No sampled draw switched. Cave frames 3961–6000
averaged 46.81 FPS with 43.5893 wall and 43.5917 game seconds. The
35 logged switches all had 44259 indices. Both runs submitted
non-silent audio. The moving cave run was slower than the previous
separate launch at a different position. Omit forward input on two
fresh launches and compare the same stationary interval. The prior
host averaged 50.57 FPS and the candidate 50.86 FPS. Use the two
alternating movement runs above for attribution. Stable 60 FPS remains
open.

**Windows late list gaps after feedback writer history, measured on
1.4.3.** Alternate forward and back every 60 presents from 3960 to
7800 in the native docked cave. Timestamp command list boundaries and
record the draw count and CPU time at each split. Of 3840 frames,
2172 had seven splits and 1656 had six. GPU span including gaps
averaged 18.513 and 17.117 ms respectively, with 1.752 and 1.172 ms
of gaps. When the sixth split fell between 528 and 575 draws, the
next gap averaged 0.992 ms across 324 frames with seven splits.

If the sixth split occurs before draw 720, compare the original A
with an extra split 96, 176 or 256 draws later (B, C and D), preserving
the storage copy boundary. Rotate ABDC BCAD CDBA DACB in eight-frame
windows, excluding the first interval. The mean remaining gaps in
eligible frames were 0.801, 0.519, 0.505 and 0.477 ms. Across all
windows the mean present intervals were 21.671, 21.589, 21.510 and
21.555 ms. Without GPU timestamps, compare A and C in the two-way
12-frame schedule. Only 384 of 1920 candidate frames triggered the
split. Means were 20.059 and 20.007 ms with paired standard error
0.073 ms. In a separate run rotate within each 16-draw bucket of
eligible frames, comparing original, 176 draws later, draw 896 and
draw 784. Across 165 complete sets the corresponding means were
21.409, 21.649, 21.529 and 21.417 ms. Keep the original list count.

**Windows grouped geometry write watches, measured on 1.4.3.**
On the same cave route, sample the first three frames of every 120
from 3960. Across 96 frames the host staged an average of 673 small
geometry ranges totaling 4.15 MB per frame. For ranges from 4096
through 65535 bytes, test retaining exact address and size pairs in
a separate 16 MiB upload page. Poll once per aligned region per
segment, including a 64 KiB suffix for crossing inputs. Poll again
after host writes and refresh slices on any change in the region.
In a separate 8400-frame run with 256 KiB regions, compare each
reuse against a CPU mirror of the original upload. All 1049235
comparisons covering 17184027742 bytes matched.

With the 12-frame schedule over 3961–7800, 256 KiB regions saved
3.18 MB per enabled frame. Mean intervals fell from 20.099 to
20.014 ms and P95 from 22.101 to 21.943 ms. Reversing the schedule
gave means of 20.749 and 20.622 ms and P95 of 22.895 and 22.653 ms.
Paired standard errors were 0.057 and 0.058 ms. The last 80 pairs
of the reverse run averaged a 0.061 ms regression. In the eight-frame
rotation above, original, 64 KiB, 256 KiB and 1 MiB regions averaged
20.530, 20.598, 20.651 and 20.583 ms. The three region sizes required
105, 65 and 41 polls per frame respectively.

In the doorway over 2641–5760 the 12-frame comparison with 256 KiB
regions saved 3.46 MB per enabled frame. Mean intervals were 18.996
and 19.015 ms with paired standard error 0.041 ms. P95 was 20.415
and 20.382 ms. Keep the existing 64 KiB minimum for individual watches.
The inconsistent frame time savings do not justify another 16 MiB
of retained uploads.

**Windows tile writes after an unmarked mesh, measured on 1.4.3.**
On the 60-present cave route sample every 53 presents at offset 7
over 3961–7800. Across 73 samples the GPU spent 1.622 ms per frame
inside draws using pixel program `fcd1a8d9b3189c36` and 1.071 ms
between the preceding draw's end and each of these draws. Measure the
bindings in the same run as the timestamps to distinguish copies
from other work. In a second trace of 73 samples, the 44259-index
mesh used initial copies three times, tile refreshes 43 times and
existing snapshots 27 times. After this mesh, 49 samples contained
a 26634-index mesh, 11 a 3918-index mesh and 13 three meshes totaling
6945 indices. These draws reused snapshots in a group already unable
to use tile predicates.

Compare the original and the unmarked variant for these followers
using the 12-frame schedule. With timestamps around only the affected
draws, require at least six matching frames in each window after
omitting the first interval. For 26634 indices, mean draw time fell
from 0.1490 to 0.1374 ms across 108 pairs, with 85 improvements.
The 3918-index and 6945-index cases fell from 0.0261 to 0.0233 ms
and from 0.0966 to 0.0807 ms across 16 and 19 pairs respectively.

Without GPU timestamps, means changed from 20.178 to 20.230 ms
and in reverse order from 20.773 to 20.715 ms. P95 changed from
22.431 to 22.352 ms and from 23.115 to 22.755 ms. Paired standard
errors for the means were 0.087 and 0.081 ms over 160 pairs per
run. Keep the existing selection pending repeatable whole-frame gains.

**Windows full-screen lighting read order, measured on 1.4.3.**
Use the native docked cave route with 60-present reversals. Rebuild
the size-specialized pixel program `2337417158a6a0bb` and match all
10912 bytes against the loaded DXIL. Keep the extent check. Rotate
ABDC BCAD CDBA DACB in six-frame windows over 3961–7800, timing
only this draw and omitting the first interval of each window. Each
comparison covers 160 complete sets. Check the DXIL for all 12 reads.

Move the material sample at `fp_t_tcb_8` next to the first sample
(B), move the dependent depth gather immediately after its coordinate
calculation (C), or do both (D). A through D averaged 1.0117, 1.0139,
1.0106 and 1.0038 ms. D improved 110 sets but the mean present interval
rose from 20.461 to 20.553 ms. In a fresh run remove three redundant
truncations before integer conversions (B), move the five samples
sharing the adjusted UV ahead of reflection calculations (C), or do
both (D). Means were 0.9510, 0.9491, 1.0355 and 1.0353 ms. C and D
improved only nine and four sets.

Delay the material sample until just before its first use (B), move
the five adjusted UV samples to just before their first use (C), or
do both (D). Draw times averaged 1.0052, 1.0061, 1.0041 and 1.0060 ms
with paired standard errors of 0.0018–0.0022 ms for the differences.
Mean present intervals were 20.226, 20.410, 20.344 and 20.320 ms.
Keep the original size-specialized pixel program.

**Windows frame phases and texture bookkeeping, measured on 1.4.3.**
Time the CPU from the end of one presentation to the end of the next
on the native docked cave route, reversing direction every 60 presents.
Reject a run where the player climbed a wall and the camera moved into
a close-up. On the repeat, frames 3961–7800 had 975 to 1821 draws.
Exclude multiples of 120 and the following frame to avoid screenshots
and input scheduling. Across 3776 intervals the mean was 20.312 ms
and P95 was 22.264 ms. The mean time before submit entry was 0.409 ms,
with seven intervals over 10 ms. Capping that phase at 1 ms would
save only 0.054 ms per frame on average.

Segment setup, recording to the first prefix and submitting that
prefix took 0.127, 0.297 and 0.048 ms respectively. Remaining recording
averaged 9.022 ms and the final fence wait averaged 9.917 ms. GPU
execution overlaps recording. These CPU intervals already include
the wait for outstanding GPU work. Presentation recording and
submission averaged 0.122 ms, pacing 0.001 ms and DXGI 0.150 ms.

Compare two full texture table scans with recording uploaded serials
and tagging linear checks by segment. Use the 12-frame schedule over
3961–7800 and invert it over 2641–5760 at the doorway. Both modes
maintain the serial list to permit switching. Enabled frames averaged
398 and 409 registered textures but fewer than 0.01 uploads per frame.
Setup and post-fence texture and target bookkeeping together saved
0.042 and 0.041 ms. Mean intervals changed from 20.539 to 20.555 ms
in the cave and from 19.153 to 19.131 ms at the doorway, with paired
standard errors of 0.073 and 0.055 ms. The standalone candidate passed
the watched linear refresh, pixel readback and pipeline history tests.
Keep the existing scans pending a repeatable whole-frame gain.

**Windows presentation and producer waits, measured on 1.4.3.**
Use the native docked cave route with 60-present reversals. Exclude
the multiples of 120 and both adjacent frames over 3961–7800. In
3744 intervals, the maximum graphics lock wait on submission was
0.0029 ms. The longest gap before submit was 17.55 ms including
17.51 ms in WaitForAddress. In a separate trace all 3841 sampled
address waits including boundary frames had the same main-thread
producer. Median times before signal and from signal to return were
0.292 and 0.013 ms. This trace did not reproduce the 17 ms wait.
For 3742 of the 3744 filtered frames the producer's last recorded
wait over 2 ms before submit was ArbitrateLock. It ended a median
0.062 ms after the preceding DXGI return marker.

Compare direct and worker presentation with the 12-frame schedule.
Mean caller time inside the presentation step fell from 0.149 to
0.005 ms. Mean host intervals were 19.375 and 19.289 ms with paired
standard error 0.071 ms. Invert the order and timestamp actual DXGI
returns on both threads. Mean return intervals fell from 20.397 to
20.155 ms with paired standard error 0.056 ms. P95 fell from 22.433
to 22.244 ms and 103 of 160 pairs improved. A doorway run included
wall climbing and is unsuitable for a walking comparison.

Repeat the doorway comparison on the integrated code using 1.45 s
movement legs and the inverse schedule from 2641 through 5760.
Across 130 pairs mean DXGI return intervals fell from 19.113 to
19.040 ms with paired standard error 0.030 ms. P95 fell from 20.433
to 20.362 ms and 80 pairs improved. Return intervals measure calls
to DXGI, not display scanout.

**Windows presentation worker in the launcher, current on 1.4.3.**
Use the native docked dense preset with hitch timing. In separate
6000-frame launches, doorway frames 2641–5760 averaged 50.63 host FPS
with 61.6281 wall and 61.6004 game seconds. Moving cave frames
3961–6000 averaged 47.92 host FPS with 42.5685 wall and 42.5697 game
seconds. Both runs started the worker and submitted non-silent audio.
Use the paired comparisons above for attribution. Stable 60 FPS
remains open.

**Windows presentation copy reuse, measured on 1.4.3.** In the
native docked cave, reverse movement every 60 presents. Compare
actual DXGI return intervals over 3961–7800 in 12-frame windows
omitting the first interval. With the inverse schedule, handing
only close, submit and signal to the worker changed the means from
20.037 to 19.999 ms with paired standard error 0.083 ms. In another
run reuse closed full-window lists on the caller. Mean intervals
fell from 20.202 to 20.069 ms with paired standard error 0.061 ms.
In an independent run at offset 15 every 61 presents from 3960,
copy the back buffer to a readback buffer after reuse, record the
ordinary operation on the same source and read back again. Every
row matched across 73 images at 1920×1080, 37 on buffer zero and
36 on buffer one.

Use the forward schedule in the cave to compare the original worker
against submitting repeated copies on the worker. All 1920 enabled
frames reused a list. Mean caller preparation and submission time
fell from 0.125 to 0.003 ms. Mean return intervals fell from 20.160
to 20.077 ms and P95 from 22.410 to 22.201 ms. With 1.45 s doorway
movement legs and the inverse schedule over 2641–5760, 1554 of 1560
enabled frames reused a list. Means fell from 18.772 to 18.704 ms
and P95 from 20.118 to 20.108 ms. Paired standard errors for the
two runs were 0.060 and 0.039 ms respectively.

Invert the cave schedule on the integrated implementation. All 1920
enabled frames reused a list. Mean return intervals fell from 20.454
to 20.306 ms, with paired standard error 0.093 ms. P95 fell from
22.732 to 22.422 ms and 101 of 160 pairs improved.

**Windows presentation copy reuse in the launcher, current on 1.4.3.**
Use native docked rendering with hitch timing. Exclude a doorway run
where the player climbed a wall. With 1.45 s legs, frames 2641–5760
averaged 52.29 host FPS with 59.6705 wall and 59.6687 game seconds.
On the cave route frames 3961–6000 averaged 48.69 host FPS with
41.8945 wall and 41.8989 game seconds. Both 6000-frame runs logged
repeated copies and non-silent audio. These separate launches do not
isolate the effect of reuse. Stable 60 FPS remains open.

**Windows submission timing after presentation copy reuse, measured
on 1.4.3.** Reverse movement every 60 presents in the native docked
cave over 3961–7800. Every fifth frame at offset 2 before present,
timestamp CPU and GPU progress at 16-draw boundaries and list splits.
Omit multiples of 120 and the following frame. The 768 sampled frames
averaged 20.749 ms between DXGI returns versus 20.495 ms in 3008
unsampled frames. Among sampled frames with over 900 draws, 378 with
six splits averaged 17.409 ms GPU span including 0.896 ms between
lists. The 386 with seven splits averaged 18.804 ms including 1.477 ms
between lists. The final list averaged 7.789 and 7.784 ms respectively.

Estimate earlier submission points by minimizing the maximum excess of
CPU recording time through a split over cumulative GPU work before its
list. Subtract measured gaps and allow 0.065 ms per submission. Test
without GPU timestamps in eight-frame windows ABDC BCAD CDBA DACB,
omitting the first interval. For the current plan, 128/272/400/464/512/608,
208/304/432/480/528/640 and 176/288/400/496/544/640, 119 complete sets
averaged 20.146, 20.306, 20.461 and 20.233 ms. The three alternatives
increased the average split count from 6.48 to at least 6.97.

Repeat with the original schedule, the sixth split triggered only
by GPU progress, no optional sixth split, and five thresholds at
128/272/400/496/576. Keep the required storage copy boundary in all
cases. Across 119 complete sets the means were 19.947, 19.966, 20.289
and 20.207 ms. P95 was 21.800, 21.859, 22.814 and 22.847 ms. Keep
the existing schedule and queue progress checks.

**Windows visibility mesh positions, measured on 1.4.3.** On the
60-present cave route, disable the repeated draw shortcut on sampled
frames every 73 presents at offset 7 from 3960. Across 61 samples
through 8400, all 12400 draws with vertex program `59c6a76fdda5103c`
used 192 indices, 66 distinct vertex indices and 34 distinct XYZ
positions. The attribute uses RGBA16F at stride 16. The lower-left
DXIL reads only XYZ. A projected bounds estimate on a 256×144 grid
found no entire mesh lacking a potential sample center.

In the inverse 12-frame schedule over 3961–7800, keep triangle order
and issue each original query. Remap indices to the first occurrence
of each identical six-byte position before a repeated run. The initial
RGB32F-only control matched no draws. With the correct input format
all 1920 candidate frames used the remap, usually twice per frame.
Across 157 pairs with at least nine intervals per window ending the
first list at draw 128, mean first-list GPU time fell from 0.8056 to
0.8034 ms. Across all 160 pairs the mean DXGI return interval rose
from 20.355 to 20.517 ms with paired standard error 0.066 ms. Keep
the original index buffer.

**Windows late GPU work and particle composite, measured on 1.4.3.**
In the moving cave at native docked resolution, sample every 29th
frame over 3961–7800 after the storage copy submission. Across 132
frames with draw timestamps the last list took a median 7.961 ms
and P95 8.829 ms. Lighting (`2337417158a6a0bb`) averaged 1.008 ms
and particle composition (`23d54406e7d3b34c`) 0.542 ms. Per-draw
timestamps prevent consecutive instance grouping. All nine samples
with 50 separate `3961213947c9604f` draws were in the slowest quarter.
Do not extrapolate that cost to ordinary runs.

Time only the composite in a separate run. Rotate through ABDC BCAD
CDBA DACB in six-frame windows over the same range. A used byte-identical
installed DXIL, B used HLSL frac for two fractional coordinates, C moved
the depth gather before the first sample and D combined both edits.
Drop the first interval per window. Across 160 matched blocks, mean
draw times were 0.5132, 0.5121, 0.5142 and 0.5169 ms. Mean DXGI return
intervals were 19.924, 19.966, 19.849 and 19.821 ms. D minus A was
−0.103 ms with paired standard error 0.080 ms and P95 rose from
22.144 to 22.218 ms. Keep the installed shader.

**Windows early query readback, measured on 1.4.3.** With presentation
copy reuse, median gaps after the second list were 0.104 and 0.143 ms
for six and seven splits respectively in the submission trace above.
Test a single early resolve including the partial pages at that split.
Alternate in twelve-frame windows from 2641 in inverted ABBA BAAB BAAB
ABBA order, omitting each first interval. Use DXGI return times.

Over 3961–7800 in the moving cave, 160 pairs averaged 18.802 and
18.476 ms with paired standard error 0.068 ms. Both modes resolved
remaining timestamps before final storage copies in this first test.
Reverse the order and restore the original timestamp placement after
the copies. Mean intervals fell from 20.498 to 20.237 ms with paired
standard error 0.095 ms and P95 fell from 22.960 to 22.557 ms.
On the doorway route over 2641–5760, 130 pairs averaged 19.496 and
19.341 ms with paired standard error 0.056 ms. P95 fell from 21.046
to 20.789 ms. Compare modes within each run as the camera path varies.

**Windows early query readback in the launcher, current on 1.4.3.**
In a diagnostic run through frame 8400 resolve the same heaps again to
independent buffers at segment end. All 2,299,666 occlusion counts and
timestamps across 4950 segments matched after the fence. In 4943 segments
both types of query appended more results to a partially resolved page.

In separate 6000-frame native docked launcher runs with hitch timing,
doorway frames 2641–5760 averaged 52.21 FPS with 59.7571 wall and
59.7517 game seconds. Cave frames 3961–6000 averaged 48.33 FPS with
42.1991 wall and 42.2055 game seconds. Both submitted non-silent audio.
These absolute rates are slightly below the preceding launcher runs.
The evidence for the change comes from the paired tests above.
Stable 60 FPS remains open.

## Found on this game

- [Front and back polygon culling on Windows](../../../peanuts-docs/reference/rendering.md#front-and-back-polygon-culling-on-windows)
- [NVN array slice and cube views on Windows](../../../peanuts-docs/reference/rendering.md#nvn-array-slice-and-cube-views-on-windows)
- [Partial compressed texture regions on Windows](../../../peanuts-docs/reference/nvn-objects.md#partial-compressed-texture-regions-on-windows)
- [Texture layout and full-level CPU transfers on Windows ARM64](../../../peanuts-docs/reference/rendering.md#texture-layout-and-full-level-cpu-transfers-on-windows-arm64)

- [Asynchronous Hexagon frame generation on Windows](../../../peanuts-docs/reference/frame-rate.md#asynchronous-hexagon-frame-generation-on-windows)
- [LSFG on D3D12](../../../peanuts-docs/reference/frame-rate.md#lsfg-on-d3d12)

- [Texture detail before SGSR 1 reconstruction on Windows](../../../peanuts-docs/reference/rendering.md#texture-detail-before-sgsr-1-reconstruction-on-windows)
- [Soft dark textures and speckled edges with D3D12 SGSR 1](../../../peanuts-docs/reference/rendering.md#soft-dark-textures-and-speckled-edges-with-d3d12-sgsr-1)
- [SGSR 2 temporal scene reconstruction on Windows](../../../peanuts-docs/reference/rendering.md#sgsr-2-temporal-scene-reconstruction-on-windows)
- [Snapdragon Game Super Resolution 1 on Windows](../../../peanuts-docs/reference/rendering.md#snapdragon-game-super-resolution-1-on-windows)
- [Banding and frame stalls with Windows Hexagon upscaling](../../../peanuts-docs/reference/rendering.md#banding-and-frame-stalls-with-windows-hexagon-upscaling)
- [Hexagon v68 super resolution on Windows](../../../peanuts-docs/reference/rendering.md#hexagon-v68-super-resolution-on-windows)

- [Windows resolves a large visibility pass at the frame fence](../../../peanuts-docs/reference/rendering.md#windows-resolves-a-large-visibility-pass-at-the-frame-fence).

- [Windows copies feedback images for a hidden first reader](../../../peanuts-docs/reference/rendering.md#windows-copies-feedback-images-for-a-hidden-first-reader).

- [Windows uploads an entire constant bank for a small update](../../../peanuts-docs/reference/rendering.md#windows-uploads-an-entire-constant-bank-for-a-small-update).

- [Windows visibility draws bind a fully masked color target](../../../peanuts-docs/reference/rendering.md#windows-visibility-draws-bind-a-fully-masked-color-target).

- [Windows allocates tree nodes for every geometry and constant upload](../../../peanuts-docs/reference/rendering.md#windows-allocates-tree-nodes-for-every-geometry-and-constant-upload).

- [Windows repeats guest memory checks for nearby draw inputs](../../../peanuts-docs/reference/rendering.md#windows-repeats-guest-memory-checks-for-nearby-draw-inputs).

- [Windows stages small storage uploads on unified memory](../../../peanuts-docs/reference/rendering.md#windows-stages-small-storage-uploads-on-unified-memory).

- [Windows game thread waits for DXGI presentation](../../../peanuts-docs/reference/rendering.md#windows-game-thread-waits-for-dxgi-presentation).
- [Windows records identical presentation copies every frame](../../../peanuts-docs/reference/rendering.md#windows-records-identical-presentation-copies-every-frame).
- [Windows tracks tile damage that no later draw reads](../../../peanuts-docs/reference/rendering.md#windows-tracks-tile-damage-that-no-later-draw-reads).

- [Windows array texture layers repeat integer conversions](../../../peanuts-docs/reference/rendering.md#windows-array-texture-layers-repeat-integer-conversions).

- [Windows texture size queries for gather offsets](../../../peanuts-docs/reference/rendering.md#windows-texture-size-queries-for-gather-offsets).

- [Integer coordinates in a Windows twelve-tap filter](../../../peanuts-docs/reference/rendering.md#integer-coordinates-in-a-windows-twelve-tap-filter).

- [Packed vertex conversion before Windows draws](../../../peanuts-docs/reference/rendering.md#packed-vertex-conversion-before-windows-draws).

- [Occluded draws still copy full Windows feedback textures](../../../peanuts-docs/reference/rendering.md#occluded-draws-still-copy-full-windows-feedback-textures).

- [Windows GPU waits between early command lists](../../../peanuts-docs/reference/rendering.md#windows-gpu-waits-between-early-command-lists).
- [Windows feedback updates cover part of a color target](../../../peanuts-docs/reference/rendering.md#windows-feedback-updates-cover-part-of-a-color-target).
- [Windows depth triangles fall between sample centers](../../../peanuts-docs/reference/rendering.md#windows-depth-triangles-fall-between-sample-centers).
- [Repeated positions in large Windows depth draws](../../../peanuts-docs/reference/rendering.md#repeated-positions-in-large-windows-depth-draws).

- [Windows driver constant comparison](../../../peanuts-docs/reference/rendering.md#windows-driver-constant-buffer-comparison-during-recording).

- [Windows texture initialization during queue submission](../../../peanuts-docs/reference/nvn-objects.md#windows-texture-initialization-waits-for-queue-submission).
- [Windows launcher Activity view during tracing](../../../peanuts-docs/reference/packing.md#activity-view-falls-behind-during-tracing).

- [Small sampled texture allocations](../../../peanuts-docs/reference/rendering.md#small-windows-sampled-texture-allocations-during-recording) and [CPU texture uploads](../../../peanuts-docs/reference/rendering.md#cpu-texture-uploads-revisit-the-same-block-columns).

- [Windows descriptor table offsets](../../../peanuts-docs/reference/rendering.md#windows-rebuilds-descriptor-table-offsets-for-every-draw).
- [Windows retained sampled views](../../../peanuts-docs/reference/rendering.md#windows-recreates-sampled-texture-views-at-each-queue-segment).
- [Windows full-screen feedback overwrite](../../../peanuts-docs/reference/rendering.md#windows-copies-a-full-feedback-image-before-overwriting-every-pixel).

- [Windows shader storage write tracking](../../../peanuts-docs/reference/rendering.md#windows-uploads-unchanged-shader-storage-on-every-submission).
- [Windows GPU uniform snapshot reuse](../../../peanuts-docs/reference/rendering.md#windows-allocates-a-gpu-uniform-snapshot-every-frame).
- [Windows consecutive indexed instances](../../../peanuts-docs/reference/rendering.md#windows-repeats-identical-indexed-draws-for-consecutive-instances).
- [Windows repeats depth draws for object transforms](../../../peanuts-docs/reference/rendering.md#windows-repeats-depth-draws-for-object-transforms).

- [Windows repeated depth queries](../../../peanuts-docs/reference/rendering.md#windows-rebinds-identical-geometry-for-depth-queries).
- [Windows storage read ordering](../../../peanuts-docs/reference/rendering.md#windows-repeats-uav-barriers-between-storage-reads).
- [Windows spends time finding the same constant buffer views](../../../peanuts-docs/reference/rendering.md#windows-spends-time-finding-the-same-constant-buffer-views).
- [Windows samples a color attachment the pixel shader never writes](../../../peanuts-docs/reference/rendering.md#windows-samples-a-color-attachment-the-pixel-shader-never-writes).
- [Windows uniform updates scan unrelated uploads](../../../peanuts-docs/reference/rendering.md#windows-uniform-updates-scan-unrelated-uploads).
- [Windows vertex texture size queries trigger full attachment copies](../../../peanuts-docs/reference/rendering.md#windows-vertex-texture-size-queries-trigger-full-attachment-copies).
- [Feedback snapshots take longer than matching color copies on Windows](../../../peanuts-docs/reference/rendering.md#feedback-snapshots-take-longer-than-matching-color-copies-on-windows).
- [Windows workers yield repeatedly while advancing through a batch](../../../peanuts-docs/reference/threads.md#windows-workers-yield-repeatedly-while-advancing-through-a-batch).
- [Measuring game speed with the Windows elapsed frame step](../../../peanuts-docs/reference/frame-rate.md#measuring-game-speed-with-the-windows-elapsed-frame-step).
- [Windows storage buffer transitions](../../../peanuts-docs/reference/rendering.md#windows-transitions-each-storage-buffer-back-to-common-state).
- [Windows orders consecutive reads of raw storage buffers](../../../peanuts-docs/reference/rendering.md#windows-orders-consecutive-reads-of-raw-storage-buffers).
- [Windows waits for a shader storage copy before drawing](../../../peanuts-docs/reference/rendering.md#windows-waits-for-a-shader-storage-copy-before-drawing).
- [Pixel counter contention in DXIL](../../../peanuts-docs/reference/shaders.md#pixel-counter-contention-in-dxil).
- [Graphics pipeline compilation stalls Windows gameplay](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay).
- [Repeated uploads of static geometry on Windows](../../../peanuts-docs/reference/rendering.md#repeated-uploads-of-static-geometry-on-windows).
- [Repeated attachment copies and GPU idle time on Windows](../../../peanuts-docs/reference/rendering.md#repeated-attachment-copies-and-gpu-idle-time-on-windows).
- [At least one rendered frame between two updates](../../../peanuts-docs/reference/audio.md#at-least-one-rendered-frame-between-two-updates).

- A fresh start exposed [command recordings larger than guest grants](../../../peanuts-docs/reference/rendering.md#windows-command-recording-exceeds-a-guest-grant).

- The opening sequence uses [intersecting storage buffers](../../../peanuts-docs/reference/rendering.md#intersecting-shader-storage-ranges-on-windows), [constant alpha blending and single pixel points](../../../peanuts-docs/reference/rendering.md#constant-alpha-blending-and-single-pixel-points-on-windows), [draws without attachments and guest pool transfers](../../../peanuts-docs/reference/rendering.md#windows-draws-without-attachments-and-guest-pool-copies).
- Windows startup also uses [clock snapshots](../../../peanuts-docs/reference/services.md#windows-clock-snapshots), [Opus decoding](../../../peanuts-docs/reference/audio.md#hardware-opus-requests-on-windows) and [block and depth views](../../../peanuts-docs/reference/rendering.md#block-views-and-depth-array-attachments-on-windows).
- Windows ARM64 exposed [large directory lookup costs](../../../peanuts-docs/reference/packing.md#windows-romfs-packing-slows-down-in-large-directories), [missing frame step initialization](../../../peanuts-docs/reference/rewriter.md#windows-frame-step-page-remains-zero), [direct launch and cache storage requests](../../../peanuts-docs/reference/services.md#windows-direct-launch-and-indexed-cache-storage) and [NVN events and visibility queries](../../../peanuts-docs/reference/rendering.md#nvn-event-signals-and-samples-passed-on-windows).

- <!-- PEANUTS(upstream-candidate) --> On 1.4.3 the Great Sky Island pond regained its blue-green water and reflections with [precise fragment depth for lighting](../../../peanuts-docs/reference/rendering.md#precision-of-fragment-depth-used-by-an-equal-depth-lighting-pass). The live trace showed the water material drawing and the half-resolution classifiers `5218c5e5e3c80255` and `b117e55c979c3620` writing a D16 target before the equal-depth passes.
- <!-- PEANUTS(upstream-candidate) --> On 1.4.3 the Great Sky Island pond regained its blue-green water and reflections with [precise fragment depth for lighting](../../../peanuts-docs/reference/rendering.md#precision-of-fragment-depth-used-by-an-equal-depth-lighting-pass). The live trace showed the water material drawing and the half-resolution classifiers `5218c5e5e3c80255` and `b117e55c979c3620` writing a D16 target before the equal-depth passes.

- [Benchmark captures perturb the measured frame pacing](../../../peanuts-docs/reference/frame-rate.md#benchmark-captures-perturb-the-measured-frame-pacing).
- [Unmapped guest memory stays resident](../../../peanuts-docs/reference/memory.md#unmapped-guest-memory-stays-resident).
- **Resolved: 1.4.2 at double speed** (packed from a derived profile; its main has none of 1.4.3's frame step stubs): [A derived profile drops the frame step its build lacks](../../../peanuts-docs/reference/frame-rate.md#a-derived-profile-drops-the-frame-step-its-build-lacks). Measured by fredchu at 30 fps and real speed on 1.4.2; not run here. `DM_FPS_TARGET=60` no longer brings the double speed back on such a build: [A present cap applies only with a frame step or an engine limit the host writes](../../../peanuts-docs/reference/frame-rate.md#a-present-cap-applies-only-with-a-frame-step-or-an-engine-limit-the-host-writes).

General host changes first needed here; each applies to every game:

- **Resolved in the host: render passes into textures uploaded from their storage** write the storage, and storage-backed textures get render-target use when attached: [Render passes into textures uploaded from their storage](../../../peanuts-docs/reference/nvn-objects.md#render-passes-into-textures-uploaded-from-their-storage). Covered by `t_readback`; checked on the Mac along the grass route.
- [A capture refused after a change to the reflection structs](../../../peanuts-docs/reference/nvn-objects.md#a-capture-refused-after-a-change-to-the-reflection-structs).

- **Early fragment tests from control +0x718 (chain a76212ee4af0):** [Early fragment tests from the control section](../../../peanuts-docs/reference/shaders.md#early-fragment-tests-from-the-control-section). 1,677 of the 1.4.3 pixel shaders set the flag, none of them writes depth. The Great Sky Island lattice dots that MacNativeGames reported were not reproduced or checked here.

- **Display link at frame latency 2 in fullscreen (#347, a workaround; why the system misses at 16 ms is open):** [Frame latency 2 for the display link in fullscreen](../../../peanuts-docs/reference/frame-rate.md#frame-latency-2-for-the-display-link-in-fullscreen). Measured from the issue #70 save on an M4 Pro's built-in ProMotion screen: a window held 60; fullscreen at latency 1 stepped to 20 fps on cheap frames in one run of three.

- **RomFS folder transfer and startup deletion failures:** [RomFS images](../../../peanuts-docs/reference/packing.md#romfs-folder-transfers-fail-or-leave-stale-game-files).

- **Resolved in the host (#531): `DM_NVN_GPUPROF` abort when an upload flush lands in a profiled draw pass:** [GPU profiles stamp only the encoder they began](../../../peanuts-docs/reference/rendering.md#gpu-profiles-stamp-only-the-encoder-they-began). Covered by `t_gpuprof`; not rerun in the game.

- **Resolved in the host (#342): recurring startup crash during archive compaction**, with a workaround for Metal's serializer defect: [Pipeline archive compaction crashes in Metal's serializer](../../../peanuts-docs/reference/shaders.md#a-compaction-flush-that-crashes-then-crashes-every-start). Confirmed with local manifest replays; no new gameplay or iOS validation.

- **Border colours Metal has no sampler state for** (the grass bend map, see [Rendering](#rendering)): [Border colours Metal has no sampler state for](../../../peanuts-docs/reference/rendering.md#border-colours-metal-has-no-sampler-state-for). Covered by `t_border` and `test_dmsh_border.py`; measured on the Mac.

- **BAHS pairs omitted from vertex padding:** [Pixel shader inputs the vertex shader does not write](../../../peanuts-docs/reference/shaders.md#pixel-shader-inputs-the-vertex-shader-does-not-write).

- **Resolved in the host: frame-step recovery after a 30 fps movie cap**: [The frame step after a 30 fps cap ends](../../../peanuts-docs/reference/frame-rate.md#the-frame-step-after-a-30-fps-cap-ends). Modelled with the movie flag; no new gameplay recovery observation is claimed.

- **Minimal texture layouts (issue #183):** [Minimal texture layouts](../../../peanuts-docs/reference/nvn-objects.md#minimal-texture-layouts).
- **RGB565-family textures in Metal's channel order (issue #183):** [RGB565-family textures in Metal's channel order](../../../peanuts-docs/reference/rendering.md#rgb565-family-textures-in-metals-channel-order).
- **Packaged texture block dimensions and linear storage rows:** [Packaged texture block dimensions and linear storage rows](../../../peanuts-docs/reference/nvn-objects.md#packaged-texture-block-dimensions-and-linear-storage-rows).
- **Resolved in the host: dirty-page writes missed during upload**, with both unprotect paths covered by regression tests; the glyph-cache symptom remains unconfirmed here: [Dirty-page writes missed during upload](../../../peanuts-docs/reference/nvn-objects.md#dirty-page-writes-missed-during-upload).
- **Depth16 load-clears match fragment writes:** [Depth16 load-clears match fragment writes](../../../peanuts-docs/reference/rendering.md#depth16-load-clears-match-fragment-writes).
- **Pipeline keys omit absent-target blend and mask state**, and old prewarm rows are normalized and deduplicated: [Pipeline keys omit unused colour state](../../../peanuts-docs/reference/shaders.md#pipeline-keys-omit-unused-colour-state).
- **Concurrent warm tasks prepare each shader once:** [Concurrent warm tasks prepare each shader once](../../../peanuts-docs/reference/shaders.md#concurrent-warm-tasks-prepare-each-shader-once). Avoids duplicate startup work; no measured wall-time or steady-FPS gain is claimed.
- **Bounded upload staging and retirement on upload completion:** [Upload staging grows within one rendering submission](../../../peanuts-docs/reference/memory.md#upload-staging-grows-within-one-rendering-submission).
- **Completed readbacks retained by a guest waiter's outer pool:** [Completion readbacks survive a guest waiter's pool](../../../peanuts-docs/reference/memory.md#completion-readbacks-survive-a-guest-waiters-pool). Reproduced and corrected on the stationary Mac cave route; iPhone termination resolution remains unverified.
- **Resolved: registry lock priority inversion** (`g_rmu`): [Registry lock priority inheritance](../../../peanuts-docs/reference/frame-rate.md#registry-lock-priority-inheritance). Ported from MacNativeGames; checked here through the Metal registry view tests, without a new gameplay contention measurement.
- **Conditional rendering** evaluated at replay (`OP_RENDER_COND`, profile key `render_cond`) and **CPU-written textures with no flush** (`tex_dirty_upload`, `ft_add`): [Conditional rendering evaluated at replay](../../../peanuts-docs/reference/rendering.md#conditional-rendering-evaluated-at-replay), [CPU writes with no flush, caught by page protection](../../../peanuts-docs/reference/nvn-objects.md#cpu-writes-with-no-flush-caught-by-page-protection-tex_dirty_upload).
- **Resolved in the host (#471): abort in `up_begin` from `ReadTexels` after the app comes back from the background (iPad Pro M5)**, on a texture of a sparse pool: [`ReadTexels` on a texture of a sparse pool](../../../peanuts-docs/reference/nvn-objects.md#readtexels-on-a-texture-of-a-sparse-pool). Covered by `t_readback`; not rerun on an iPad.
- **Mid-pass, partial-mask and partial-scissor clears** drawn as a triangle (`clear_color_tri` / `clear_ds_tri`), **8-bit indices widened on the GPU** when written in the same submission (`wide_run`), **`ReadTexels` from guest memory on any thread** with `nvn_ft_poll` marking textures written after first use, **attachment-less passes** (`bare_dims`): same section.
- **Rewriter:** out-of-line atomic retry blocks (`retry_block` / `site_retry_window`, 8 sites) and jump tables relative to an `adr` (`jump_adr_offsets`, `main+0x393bb0`): [Out-of-line retry blocks of atomic updates](../../../peanuts-docs/reference/rewriter.md#out-of-line-retry-blocks-of-atomic-updates), [Offset tables relative to an adr](../../../peanuts-docs/reference/rewriter.md#offset-tables-relative-to-an-adr).
- **Resolved: black screen at boot since `9a56ecf` (issue #247), handoffs that waited for the whole core:** [Same-core wake handoffs](../../../peanuts-docs/reference/threads.md#same-core-wake-handoffs). Each wake's handoff waited for every runnable higher-priority thread pinned to the caller's core. `BootupBackgroundWorkThread` (priority 58) then waited 200–290 ms at a time for `ARes Loading 1`, `Presentation Thread` and `BaseProcExecutor`, threads its wake had not made runnable. Checked on the Mac with update 1.4.3 and no shader libraries for chain `8393d85a4eae` (draws skipped), the issue #70 route for 180 s. On `82ab25b` the scene stayed empty (`84 functions 771 calls` a frame, no texture uploaded), and handoffs waited 250,008 ms in total. With handoffs limited to the threads the wake made runnable, they waited 1,221 ms, and the run matched `9feac2f` (before the change) frame by frame: 11 first uploads in both, 14,500–20,500 calls a frame. Gameplay with shaders has not been rechecked.
- **Slotted command lists** (`OP_RESERVE`, `t_nvn` "slotted lists"): [Prerecorded lists in slots of their measured size](../../../peanuts-docs/reference/nvn-objects.md#prerecorded-lists-in-slots-of-their-measured-size).

## Open

- Early fragment tests make a frame vary from run to run (2026-10-30, M4 Pro; [early fragment tests from the control section](../../../peanuts-docs/reference/shaders.md#early-fragment-tests-from-the-control-section)). Replayed with the libraries of chain `2fcec1622a5f`, which differ from `f3ceca86cac5` only by the `[[ early_fragment_tests ]]` attribute of 1,677 pixel shaders, the capture of frame 2400 gives one digest in 8 replays (58,633 pixels off the live frame, which had the attribute); with the attribute, 3 to 7 digests in 8. Mixing the two libraries narrowed it to one of the 42 attributed shaders the frame draws with, `8f470f5ce5864df7` (a G-buffer material shader of `material.Product.140`): with the attribute on it alone, 3 digests in 16. It writes `1` into a storage buffer at an index it computes per fragment (`fp_s0._m0[idx] = 1u`, a visibility flag), and nothing else of it writes memory. Suspected, not shown: with early tests Apple's GPU may skip the fragments a later draw in the same tile hides, so which flags get set depends on how the GPU shades the pass, where NVN sets one for every fragment that passed the test when it was drawn. Which way to go (the attribute kept, dropped for shaders that write memory, or the flag write made another way) is open.
- Ground textures drawn as a checkerboard of blocks at different levels of detail that fill in over a few seconds (iPad Pro M5, GitHub issue #471, second part); the only red line is `texture type mismatch: shader 9808aabbd3219e97_b (stage 1) declares slot 1 as Metal type 2, texture ID … is type 7`. Not investigated.
- Texture layout: NVN's automatic block height now truncates for every game (`pick_tile(ah * 3 / 16)`). That changes layouts at 6–10, 17–21, 38–42 and 81–85 block rows, which matters for this game's flushed textures. Not re-checked here.
- `game.tsv` still describes the game as "In bring-up", and some memory values as "Breath of the Wild's", not measured for this game.
