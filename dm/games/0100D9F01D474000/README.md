# Rhythm Heaven Groove (`0100D9F01D474000`)

Base game 1.0.0 (v0), SDK 21.4.0, the newest SDK so far. Nintendo's own 2D engine on NVN; audio is the SDK's AudioRenderer (`sound/sm/**/*.cwv`). Modules `main` and `sdk`. Plays on the iPhone, handheld with Boost.

## Status

Android: plays on AYN Odin3 Portal (Android 15) in the Peanuts test app, handheld with Boost, from a PC-built pack of the v0 build (host tools `663e598b`). Turnip Adreno Driver T30 (@Mr_Purple_666) 26.3.0-T30-1.4.359, fresh cache: 47,400 presented frames, about 13.2 min at 60 fps, no crash. Played Hoop Trundling, Brolly Good Show, Disc Dog, Feeding The Beast, Remix 1, and Ribbit Rocket; inputs felt on-beat and no visual glitches were observed. Frame time p50 median 16.62 ms, p95 median 16.67 ms, slowest window max 33.77 ms; frame-interval p99 median 16.76 ms. Game speed felt correct in play; the host sound-follow median was game 1.006 of real time (no separate stopwatch timing). Memory: log on-screen footprint peak 954 MiB; guest heap 3.14 GB (heap region 3.25 GB).

Qualcomm system driver bonus run: 24,900 presented frames, about 6.9 min, no crash, reached Brolly Good Show selection with Medals 1. Frame-interval p99 median 16.76 ms, max window p99 20.53 ms.

One Turnip log line at about frame 42,900: `[RED] vk: NVN format 0x101 has no Vulkan format on this device (VkFormat 0)`. It occurs once, with no crash and no frame-time spike in that window, and no visual glitch was observed in play.

Windows ARM64 bring-up, v0: the imported `.nup` passed the package verifier with 7,241 files. The Windows host enters `nnMain` natively on a Snapdragon 8cx Gen 3, reads the 7,237-file RomFS and creates `game_save.bin` in a separate test save filesystem. The two vertex and 33 pixel shaders compile offline to DXIL. The packaged Windows launcher was tested through the headphone notice, Chinese title, start menu, single-player stage selection and the Hoop Trundling jump practice. D3D12 readback shows the moving rings, the SDK reports the mapped keyboard input and the CPU renderer submits non-silent stereo PCM to the Windows default output. Full stage completion and rhythm timing were not measured.

## Tested on

- AYN Odin3 Portal, Android 15 (SDK 35), Adreno 830, 12 GB class RAM (host reports 10.9 GiB RAM).
- Turnip Adreno Driver T30 (@Mr_Purple_666) 26.3.0-T30-1.4.359 (PurpleVK 26.3.0-devel git-62ac221a33): fresh-cache long run, 47,400 frames.
- Qualcomm system Adreno Vulkan driver (Vulkan 1.3.284, driver `0x80320048`): bonus run, 24,900 frames.
- AYN Thor Pro companion catalog checked 2026-12-06: no companion for this build.

## Builds

- v0 / 1.0.0: main `03ff4a3bec96bde3a2e37ce3aa4caa0c`, sdk `cff2680fe74cb7d8d13b525730d1a7fd`. Pack `pack.tsv` and device log `PN_BUILD_ID` match this build.

## What it needs

| Setting | Where | Why |
|---|---|---|
| `op_mode handheld` | [`game.tsv`](game.tsv) | docked means a TV to the game, which then runs a latency calibration (press A on every fourth beat) until one passes; a phone is its own screen. See [Input](#input) |
| `screen_mode free <note>` | `game.tsv` | `op_mode handheld` is for comfort, not for the controls: the launcher's Console mode row still lets the player choose docked, and its note says the game may then ask for the latency check first |
| `perf_mode boost` | `game.tsv` | Boost keeps the 1920x1080 draw size (handheld Normal draws 1280x720); the game takes it from the performance mode alone (`hle_oe.c`). Boost in handheld mode is a combination a Switch 1 never reports, so a profile choice |
| 4 GB layout: `mem_reserve 0x100000000`, `mem_alias 0x10000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | `game.tsv` | `main` sets a heap of at most the pool − 64 MB: a 3328 MB heap region. The game has no virtual address memory, so the NSP script's heap check does not run |
| `shader_groups` (`/mesg/`, `/graph/`, `/sound/`, `/wavmark/`, `/voicetext/`, `/shader/`) | `game.tsv` | the shader split's groups |

## Rendering

One BNSH, `shader/shader_NX.bnsh` (2 vertex and 33 pixel shaders, all 2D), with Mario's binding layout (every binding decodes). No packaged textures: each texture file (`graph/**/*.tex`, raw BC7 or linear R8 with its description in the `.spr` beside it) is read into memory and gets a memory pool the CPU cannot access.

- **Resolved: black screen, every sprite and glyph in place under `DM_NVN_HILITE`.** The sprite shader (`40adb3021c79b155`) computes texture × colour multiply + colour add and discards a fragment whose alpha is 0. The uniform buffer was right (a `CBDUMP`: multiply 1, add 0), so every texture read 0. The game makes a `CPU_NO_ACCESS | GPU_CACHED` pool (flags 0x21) on the memory it read each texture file into: 245 pools by the first screens, each holding one texture at offset 0, 17 block-linear BC7 (flag `IMAGE`, no packaged layout) and 228 linear R8 (`IMAGE | LINEAR`). NVN keeps what a pool's storage held at `nvnMemoryPoolInitialize` as its content, but the host uploaded from guest memory only packaged, `WriteTexels` or flushed textures, and made a linear texture on its pool's buffer only in a pool the CPU can see. Now a new texture in a `CPU_NO_ACCESS` pool whose storage holds data starts with that content, uploaded once (`tex_init_fill` in `nvn_mtl.m`); it stays a GPU texture that can be rendered into, with no re-upload on page writes. A linear one is made on the pool's buffer in any pool (`tex_linear`). Left out: storage of zeros, `COMPRESSIBLE` textures (render targets here, in their own 0xa1 pools; their memory means nothing without the compression tags), multisample, depth / stencil and sparse ones. Found by a census of every texture's pool flags, flags, format and whether its storage held data at creation (a temporary line under `DM_NVN_LOG`).
- **Resolved: the latency calibration's beat numbers torn and its background in blue steps.** Two BC7 textures without a packaged layout were read with the wrong block height. A dump of the guest bytes deswizzled in Python with 1 to 16 GOBs and decoded with `texture2ddecoder` shows the right one by eye; a smoothness score does not, because a block height too tall reads padding and looks smooth. Truncating height in blocks × 1.5 / 8, as MacNativeGames found, matches every size checked by eye: 672×160 and 1232×160 (40 block rows: 4 GOBs, where rounding up gives 8), and 112×112 (4), 288×208 (8) and 880×432 (16), where both roundings agree and `floor(rows / 8)`, the other rule that fits 40 rows, does not. `nvn_tex.c` now uses it for every game (`pick_tile(ah * 3 / 16)`).

## Audio

- **Resolved: no sound; red `audren: command 0 in the command list is malformed (first word 0x181901 size 0)`.** SDK 21's DSP command header has no magic: +0x00 enabled (bit 0), +0x01 command ID, +0x02 size (s16), +0x04 estimated time, +0x08 node ID (`CommandListProcessor::Process`, `sdk+0x24fd50`), and every command body moved 8 bytes forward. DeviceSink is still ID 0x14 but 0x140 bytes: input count +0x128, input indices +0x12c, upsample buffer +0x120 (written at `sdk+0x23a7b0`). `AudioRenderSystem` keeps SDK 20's offsets (update lock +0x2d0). `capture` (`hle_audren.c`) tries this layout when neither magic walk works, bounded by the generated list's length; its first lists hold 4 commands or fewer, so the layout is now chosen on the first non-empty list.

## Services

- **Resolved: abort in `nn::sm::Initialize` under `nn::pl::sharedresource::GetPlatformSharedResourceManager`**, first thing in `nnMain`. The game asks for every shared font at once with `pl::GetSharedFont(int *, SharedFontData *, int, LanguageCode)` (`sdk+0x40f270`), not by type. `SharedFontData` is 0x18 bytes {u32 type, address, size}; the SDK adds the pl service's offsets, which point past each font's 8-byte BFTTF header, to the shared memory base, and the game hands each address straight to `ScalableFontEngine::LoadFont` (`main+0x501ff0`). The hook returns the six types in order with the stand-in TTFs past the header, whatever `font_skip` says (`hle_sdk16.c`).
- **Resolved: SIGSEGV in `vi::GetDefaultDisplayPanelIdentifier`** (`main+0xa9a4`, before the window). The SDK's version calls through the vi service object the host never made. The game reads a u32 kind and, from kind 2, 0x14 more bytes; anything else makes it use zeros. The host answers an all-zero identifier (`hle_vi.c`).

## Input

- **Not a host bug: the TV latency calibration ("press A when you hear the fourth beat") ignores A.** Docked, the first boot runs it (scene script `main+0x4c0820`). It starts listening only `0x3c0` frames (16 s) after the prompt, through the active controller (`main+0x22b0` id `0x3ed`, virtual button 4 = A), and passes when about ten presses keep a steady offset within −5 to +13 frames of the cue (evaluation `main+0x2948c0`; offset = cue ticks at `+0x34` / about 17 ticks per frame, about 480 per beat). Scripted presses at fixed seconds drift off the beat; use frame-timed `DM_KEYS` at the bar period (117.12 frames at its 123 BPM) and read each press's offset with `DM_PROBE=main:2951f0@34`. A passed calibration is saved per TV panel identity (the host's all-zero one included) and not asked again.
- **Current:** the profile plays it handheld with Boost, which skips the TV setup and keeps the 1080p draw size.
- The iOS app starts it in the 2D gamepad layout.

## Files

- `romfs_marker` is `sound/sm/showtime/n_virus_very_hard.cwv`.

## Found on this game

General host changes first needed here; each applies to every game:

- **Windows x18 virtualization for stack writeback** (`site_windows_sp_writeback` in `patch_nso.py`): [Stack writeback with a guest x18 operand](../../../peanuts-docs/reference/rewriter.md#stack-writeback-with-a-guest-x18-operand).
- **Windows SDK service startup** (`hipc.cpp`): [CMIF control requests and domain objects on Windows](../../../peanuts-docs/reference/services.md#cmif-control-requests-and-domain-objects-on-windows).
- **Windows ASLR and the SDK's map-alias buffers** (`build_windows_arm64.ps1`): [Guest buffer addresses in Windows IPC](../../../peanuts-docs/reference/services.md#guest-buffer-addresses-in-windows-ipc).
- **Windows startup applet and foreground notification** (`hipc.cpp`): [Foreground applet initialization on Windows](../../../peanuts-docs/reference/services.md#foreground-applet-initialization-on-windows).
- **Windows graphics and display startup** (`graphics_bridge.cpp`): [NVN and display startup on Windows](../../../peanuts-docs/reference/rendering.md#nvn-and-display-startup-on-windows) and [A guest clears a texture before binding draw attachments on Windows](../../../peanuts-docs/reference/rendering.md#a-guest-clears-a-texture-before-binding-draw-attachments-on-windows).
- **NVN queue state on Windows** (`nvn_d3d12.cpp`): [A D3D12 draw follows an NVN state setup command list](../../../peanuts-docs/reference/rendering.md#a-d3d12-draw-follows-an-nvn-state-setup-command-list).
- **Scaled presentation copy on Windows** (`nvn_d3d12.cpp`): [An NVN image copy scales into the Windows swap chain](../../../peanuts-docs/reference/rendering.md#an-nvn-image-copy-scales-into-the-windows-swap-chain).
- **Windows queue performance** (`nvn_d3d12.cpp`): [D3D12 waits between command handles reduce startup frame rate](../../../peanuts-docs/reference/rendering.md#d3d12-waits-between-command-handles-reduce-startup-frame-rate).
- **Windows start menu frame time**. On the 8cx Gen 3, [descriptor heap reuse](../../../peanuts-docs/reference/rendering.md#per-draw-d3d12-descriptor-heaps-slow-sprite-menus) and [guest core mapping](../../../peanuts-docs/reference/threads.md#windows-guest-workers-inherit-the-lowest-numbered-host-cores) brought the menu from 61.6 ms to about 28 ms per frame. [Checking heap pages directly](../../../peanuts-docs/reference/threads.md#windows-address-arbitration-scans-the-guest-heap) brought steady menu intervals to 16.67 ms (60 FPS). In the same menu with 54 draws per frame, main-thread arbitration address validation fell from 12–13 ms per frame to below the two-decimal timing log's display precision.
- **Windows pipeline creation notice**. On the Snapdragon 8cx Gen 3, the [in-game graphics notice](../../../peanuts-docs/reference/rendering.md#windows-gameplay-pauses-while-d3d12-creates-pipelines) was visible on cold startup and hid after creation. A second start with the native pipeline library reached frame 120 without showing the notice.
- **Resolved, Windows parasol practice icons**. The open, close and skip prompts use the [extension shared font](../../../peanuts-docs/reference/services.md#nintendo-extension-glyphs-for-button-icons). The Windows build shows the correct A, D-pad down and Minus glyphs from that font in the Chinese practice screen.
- **Windows practice timing**. In Hoop Trundling, [event-driven keyboard publication](../../../peanuts-docs/reference/services.md#windows-keyboard-edges-wait-for-the-controller-poll) brought median dispatch-to-SDK latency from 16.05 to 8.69 ms and the 95th percentile from 26.61 to 16.17 ms, over 48 presses in each run. [Shared WASAPI](../../../peanuts-docs/reference/audio.md#windows-waveout-queue-shifts-rhythm-cues) held every measured practice padding sample at 10 ms after writing, compared with 21.1–29.8 ms average in two `waveOut` runs. The final run had zero rejected writes, with occasional render gaps up to 19 ms and steady 16.67 ms frames. The experiment measures window dispatch to the SDK read and the Windows stream queue. Key hardware, beat judgment and acoustic output were outside its measurement points.
- **Windows render-target orientation** (`nvn_d3d12.cpp`): [Lower-left window origin](../../../peanuts-docs/reference/rendering.md#lower-left-window-origin).
- **Windows texture mip upload** (`nvn_d3d12.cpp`): [The Windows guest samples a block-linear BC7 mip chain](../../../peanuts-docs/reference/rendering.md#the-windows-guest-samples-a-block-linear-bc7-mip-chain).
- **Windows mutex handoff and condition waits** (`horizon.cpp`): [Guest mutex handoff and condition waits on Windows](../../../peanuts-docs/reference/threads.md#guest-mutex-handoff-and-condition-waits-on-windows).
- **Windows HID sample sequence** (`hid_input.cpp`): [The Windows HID ring republished an odd sequence](../../../peanuts-docs/reference/services.md#the-windows-hid-ring-republished-an-odd-sequence).
- **Windows SDK renderer** (`horizon.cpp`, `guest_audio.cpp`): [The SDK CPU renderer flushes data cache on Windows](../../../peanuts-docs/reference/audio.md#the-sdk-cpu-renderer-flushes-data-cache-on-windows) and [The Windows SDK CPU renderer opens without producing sound](../../../peanuts-docs/reference/audio.md#the-windows-sdk-cpu-renderer-opens-without-producing-sound).
- **Initial content of `CPU_NO_ACCESS` pools** (`tex_init_fill`) and **linear textures in any pool** (`tex_linear`): [A pool's storage at creation is its textures' content](../../../peanuts-docs/reference/nvn-objects.md#a-pools-storage-at-creation-is-its-textures-content), [Linear textures in CPU-visible pools](../../../peanuts-docs/reference/nvn-objects.md#linear-textures-in-cpu-visible-pools).
- **Truncated automatic block height** (`pick_tile(ah * 3 / 16)` in `nvn_tex.c`): [Automatic block height truncates](../../../peanuts-docs/reference/rendering.md#automatic-block-height-truncates).
- **SDK 21's DSP command list without magic** (`capture` in `hle_audren.c`), **`pl::GetSharedFont`** for every font at once (`hle_sdk16.c`) and **`vi::GetDefaultDisplayPanelIdentifier`** (`hle_vi.c`): [SDK 21 DSP command header without a magic](../../../peanuts-docs/reference/audio.md#sdk-21-dsp-command-header-without-a-magic), [Shared fonts requested all at once](../../../peanuts-docs/reference/services.md#shared-fonts-requested-all-at-once), [Default display panel identifier](../../../peanuts-docs/reference/services.md#default-display-panel-identifier).
- **Initial content of `CPU_NO_ACCESS` pools** (`tex_init_fill`) and **linear textures in any pool** (`tex_linear`): [A pool's storage at creation is its textures' content](../../../peanuts-docs/reference/nvn-objects.md#a-pools-storage-at-creation-is-its-textures-content), [Linear textures in CPU-visible pools](../../../peanuts-docs/reference/nvn-objects.md#linear-textures-in-cpu-visible-pools).
- **Truncated automatic block height** (`pick_tile(ah * 3 / 16)` in `nvn_tex.c`): [Automatic block height truncates](../../../peanuts-docs/reference/rendering.md#automatic-block-height-truncates).
- **SDK 21's DSP command list without magic** (`capture` in `hle_audren.c`), **`pl::GetSharedFont`** for every font at once (`hle_sdk16.c`) and **`vi::GetDefaultDisplayPanelIdentifier`** (`hle_vi.c`): [SDK 21 DSP command header without a magic](../../../peanuts-docs/reference/audio.md#sdk-21-dsp-command-header-without-a-magic), [Shared fonts requested all at once](../../../peanuts-docs/reference/services.md#shared-fonts-requested-all-at-once), [Default display panel identifier](../../../peanuts-docs/reference/services.md#default-display-panel-identifier).
- **`perf_mode`** (Boost whatever the operation mode, `hle_oe.c`): [dm/games/README.md, Keys](../README.md#keys).

## Open

- No dual-screen companion exists for this build in the Thor catalog check of 2026-12-06; the bottom screen behavior is the no-companion path.
- Update and DLC builds were not tested; v0 base only.
- The profile offers no `fps_*` cap rows; game-owned 60 fps pacing was measured. No 30 fps cap was measured or is offered.
- Game speed was judged in play with the host sound-follow median above; a stopwatch timing of 10 game seconds was not done.
- The Qualcomm run is bonus evidence at about 6.9 min; the release-length run is the Turnip run above.

On the release list from 0.2.0 (`peanuts/release-titles.txt`, so in the default APK). <!-- PEANUTS: on the 0.2.0 release list -->
