# Super Mario Bros. Wonder (`010015100B514000`)

Base game v0 (1.0.0, SDK 16.2.0), update 1.0.1 (v65536, SDK 16.2.0; short Mac crash regression only) and update 1.2.1 (v327680, a new `main` build on SDK 16.2.12); the profile records these builds and packs 1.2.1 by default. Nintendo EPD's engine (sead, agl), on NVN 55 (it requires 55.x with minor ≥ 15). Modules `main` and `sdk`. The first game of this repository, after Diablo II: Resurrected in d2r-mobile: much of the host was brought up on it. Plays on the iPhone. The README lists its IPA at about 4 GB.

## What it needs

| Setting | Where | Why |
|---|---|---|
| 5 GB guest layout: `mem_reserve 0x140000000`, `mem_alias 0xB8000000`, `mem_stack 0x10000000`, `app_pool 0xCD500000` | [`game.tsv`](game.tsv) | 256 MB in front + 2.875 GB alias region + 256 MB stack region + 1.625 GB heap region: the game maps 1.75 GB of virtual address memory on demand into the alias region and asks for a 1.47 GB heap |
| `shader_versions v0 v327680` | `game.tsv` | the shader tables are the union of both versions, so packing either needs both NSPs (the iPhone path) |
| 6,908 keys in [`shader_optional.tsv`](shader_optional.tsv) | profile | the Android packer splits one version: 3,451 keys only v0 has, 3,457 only 1.2.1 has ([A game with several registered builds](../../../peanuts-docs/reference/packing.md#a-game-with-several-registered-builds-android)) |

No game-specific executable cuts. `dm/tools/sdk_patches.py`'s SDK-wide rules cut its `sdk` builds (`3053b229…` v0, Sea of Stars' build; `e4bd58ca…` 1.2.1): the node area and 2 MB alignment of large regions. `render_cond` (the default for every game): a minute's boot counted 65,536 or more clears under render conditions; drawn unconditionally the game looked right, and the default's Thor A/B on this game is pending. No `pad_layout`: the virtual gamepad starts in the 2D layout.

## Versions

- On Android the app builds and plays 1.2.0 and 1.2.1 (`android_builds v262144 v327680` in `game.tsv`): the launcher reads 1.0.0 and 1.0.1 as versions it does not have, and its sheet asks before building one anyway.
- v0 (1.0.0), 1.0.1 (v65536), 1.2.0 (v262144) and 1.2.1 (v327680). Update 1.2.0 shares the exact `main` (`ff773e90972d544eb79406eaa65396d5`) and `sdk` (`e4bd58cac28cf13a08fb417aa013cdcb`) build IDs and all 12,817 shaders with 1.2.1 (the direct targeted split on Android matches `v327680`'s tables byte for byte in 11 s), so the 1.2.1 real-time FPS plan and companion apply to 1.2.0 as well. With 1.2.1 layered over v0, unchanged files become APFS clones, so the merged RomFS adds only about 114 MB to the 3.5 GB base.
- 1.2.1 imports 28 SDK functions v0 did not, which the host answers: `nn::nfp` (amiibo, initialized at boot) finds none, `pl::IsRunningOnOunce` (is this a Switch 2) is false, `ec::ShowShopApplicationInformationForUpgrade` is a no-op, `account::PopOpenUsers` returns none and `aoc::CountAddOnContent` none. Mario only reads the count from `PopOpenUsers` and falls back to `TryOpenPreselectedUser` on 0, and counts add-on content only on a Switch 2 (`hle_sdk16.c`, `hle_account.c`, `hle_misc.c`).
- 1.2.1 compresses the NACP's title area (a u16 size, then raw deflate inflating to 32 entries of 0x300 bytes), which `dm/tools/nacp.py` decodes.

## Windows ARM64 bring-up

Update 1.2.1 displays the title screen on Windows ARM64 and accepts L/R and A to select a save. The final composite samples a 1280×720 `R11G11B10F` scene and draws into a 1920×1080 DXGI swap chain cropped to the active viewport. The scene readback contained color while VS `48c18ae612b2a45b` projected its composite quad to `z = -1, w = 1`. The depth conversion restored the title and the models in the opening area. The standard Windows build reaches that area from a fresh save with Chinese dialogue and audible PCM. Captures show movement and jumping around the fountain and the ensuing cinematic. Frame pacing during play remains open.

The strict Windows build compiles all 12,817 validated SPIR-V modules to base DXIL. Startup resolves point-coordinate pixel shader `3b2d04baf0b22836` with vertex shader `b60a2a915a53e8bf`. In an isolated Adreno 8cx Gen 3 test vertex shader `588e242a52f5f7aa` received two guest addresses and set the five words at each destination to `0, 1, 0, 0, 0`.

On the Adreno 8cx Gen 3, caching Windows alias-region queries brought opening-area frame times from about 160–170 ms to about 95 ms. The main thread's `NtQueryVirtualMemory` hotspot disappeared with the alias cache. After descriptor batching and attachment state tracking, samples of the same area took roughly 46–60 ms per frame, including about 10 ms at the submission fence. In a 22,560-frame run from the map, the first course had a median 51.24 ms per frame over 158 groups of 120 frames after the initial loading and navigation. First-course captures cover coin collection, the Elephant power-up, the Wonder Flower's moving pipes, and respawn at the checkpoint.

The Windows ARM64 run cleared Welcome to the Flower Kingdom with both Wonder Seeds. The world map displayed the two seeds and opened the route beyond that course. After restarting the standard host from a copy of the isolated test save, the map restored the course clear and both seeds.

## Memory

- **Resolved: resource heaps exhausted by oversized host command records.** The game measures scratch recordings while building model resources (`main+0x57500`, shape/pass recording `+0x5b8c0`, mesh draw measurement `+0x593ec`, 1.2.1). Those measurements feed the GPU chunk size, although the resource heap itself is fixed by Nintendo's resource-size table. The measured templates contain uniform and vertex-buffer bindings whose host records were larger than the native commands. Compacting these shared host records fixes the allocation. See [Model heaps sized by command records](../../../peanuts-docs/reference/memory.md#model-heaps-sized-by-the-hosts-command-record-sizes).

- **Measured failure and fix (1.2.1).** With the old heap allowance disabled, `Model/PlayerMarioSuper.bfres` receives table value `0x80b660` + `0x1008`, a `0x80c668`-byte ExpHeap. Its final MatBlock chunk was `0xc000` bytes, leaving `0x648` free for a `0x6b8` descriptor: 112 bytes short. Payloads, block headers and alignment padding account for the entire heap, so this was not free-list corruption. Compact uniform bindings alone reduce the requested GPU budget from `0xb8d4` to `0xb76c` and still fail; compact single vertex bindings reduce it to `0xa6ec`, so the chunk becomes `0xb000` and the descriptor fits. Compact render-state records had no effect because these scratch templates do not contain them; that experiment was reverted.

- **Validation and remaining scope.** On the Mac, fresh isolated saves and `DM_KEYS='5:A,7:A'` reproduce the unpatched 1.2.1 null-pool crash in about 8 seconds. The general fix passed that route, then 60-second headless runs of both 1.0.0 and 1.2.1 with additional A presses, each reaching reported frame 3300 without the heap allowance, null-pool diagnostic or crash. `t_nvn` passes 152 checks; `t_reorder_chain` passes 171 including compact/full uniform-binding pixel equivalence; `t_vbuf` passes 45 including compact vertex bindings and GPU readback. These game runs use no translated shader libraries and establish CPU allocation progress, not full rendering, gameplay or iPhone acceptance. A fresh 1.2.1 rewrite after removing the profile patch emits zero cuts and is byte-identical to the executable used in those successful runs. 1.0.1 was not rerun with this fix.

- **Removed workaround.** The former +16 KB per-resource cuts at v0 `main+0x1e62fc`, 1.0.1 `+0x1f6890` and 1.2.1 `+0x1cf9b0`, and their `MATCH_CUTS` rules, are removed. The original v0 failure was the same null-pool symptom for `Model/NpcCommonerA.bfres` after its `0x9000` MatBlock chunk. The shared [function matcher](../../../peanuts-docs/reference/rewriter.md#function-matched-cuts-for-unregistered-builds), originally verified using this workaround's 1,420-byte heap-setup function across v0 and 1.2.1, remains available to other profiles; Wonder no longer enrolls a rule.

- The game reserves "virtual address memory" (1.75 GB in `System/HeapSize/*.HeapDef.byml`) and maps it into the alias region with `MapPhysicalMemory` on demand. With the alias region left after the node area too small, large resources were silently skipped and a null deref followed where they were used, also visible as `SetHeapSize` asking for much less than the pool. The 5 GB layout above fixed it.
- Its two modules are about 74 MB, and its heap request matches hardware with the host's 64 MB of "used" memory.
- The single 128 MB NVN virtual memory pool (flag 0x200) is mapped onto one physical pool in one request, so the host aliases it (`hle_nvn.c`). Before, a failed `MapVirtual` gave a buffer with a null pool right after a scene change.
- On Windows, `main+0x107fca4` called `nvnMemoryPoolGetFlags` with a null buffer pool until the recorder used the compact uniform and vertex-state formats. The next grant requested 512 bytes from offset 3608 in a 4096-byte pool. The replay advanced when it used the 488 bytes left in that pool.
- How the heap was traced: probes on the gsys GPU allocator (`main+0x4290c0` in v0, `+0x4286e0` in 1.2.1) and the heap's `tryAlloc` (vtable slot +0x30); the `!xN` heap walk uses Mario's sead layout by default (`DM_PROBE_HEAP` `20,28,30,b0,c8`; [05, Probes](../../../peanuts-docs/agents/05-debugging.md#probes-without-a-debugger-dm_probe)).
- How the heap was traced: probes on the gsys GPU allocator (`main+0x4290c0` in v0, `+0x4286e0` in 1.2.1) and the heap's `tryAlloc` (vtable slot +0x30); the `!xN` heap walk uses Mario's sead layout by default (`DM_PROBE_HEAP` `20,28,30,b0,c8`; [05, Probes](../../../peanuts-docs/agents/05-debugging.md#probes-without-a-debugger-dm_probe)).

## Frame rate

### Windows ARM64 frame timing on 1.2.1

For the latest experimental configuration, select version 1.2.1 and a current ASTC-enabled Windows ARM64 host, then enable **Real-time 60 Hz (experimental)** in the Windows library. This per-game option is off initially. It needs a matching main build with a reviewed clock and 60 Hz time step. It enables pipeline caching, texture staging, write tracking, adaptive submission, deferred presentation, attachment placement and feedback reuse. Existing environment overrides take precedence. No new preparation is required. The first run can still compile pipelines. Allow extra memory for caches and staging. The manual settings below describe earlier experiments.

To reproduce the real-time tests, select an ASTC-enabled host in the Windows library. Start the launcher from a fresh PowerShell session at the repository root with the following settings, then launch the prepared 1.2.1 build. They apply to games launched from this session. Use the same executable for repeat measurements.

```powershell
$env:DM_HORIZON_REALTIME_FPS = '1'
$env:DM_D3D12_EARLY_SUBMIT = '2'
$env:DM_D3D12_REUSE_SAMPLED_VIEWS = '1'
$env:DM_D3D12_DXGI_VSYNC = '1'
$env:DM_D3D12_DEFER_PRESENT_COPY = '1'
$env:DM_D3D12_OVERLAP_POOL_RELEASE = '1'
$env:DM_D3D12_PIPELINE_CACHE = '1'
python scripts/windows_launcher.py
```

For the later experimental movement runs, keep the same settings and insert the following lines before launching. These settings use more memory for speculative texture staging and can consume more CPU during short waits. Pipeline warmup learns from prior runs. A new library will still encounter first-use compilation.

```powershell
$env:DM_D3D12_EARLY_SUBMIT = 'adaptive'
$env:DM_D3D12_PIPELINE_WARMUP = '1'
$env:DM_D3D12_PREFETCH_ASTC = '2'
$env:DM_HORIZON_WORKER_SPARE = '1'
$env:DM_HORIZON_POLL_YIELDS = '1'
```

For the second-course burst experiment, apply these additional overrides in the same shell before launch. Use a copied save and enough memory for staged resources. Run the route once to learn small compressed textures. For a paired test, start each run with identical copies of the pipeline library and its history files. Remove `DM_D3D12_RETIRE_UPLOADS` from the control environment.

```powershell
$env:DM_D3D12_PREFETCH_ASTC = '7'
$env:DM_D3D12_RETIRE_UPLOADS = '1'
$env:DM_D3D12_RETAIN_TARGETS = '1'
$env:DM_HORIZON_MAIN_SPARE = '1'
$env:DM_HORIZON_PROGRESS_YIELDS = '1'
```

The benchmark parks the character at the first-course spawn in a copy of the test save. `DM_HORIZON_TIMING=1` reports 120-presentation windows, with P50 and P95 of the host presentation intervals. `DM_D3D12_GPU_TIMING=1` adds GPU timestamp queries and counts guest readbacks. These are host-side presentation intervals. A compositor or display trace is needed to measure when frames reach the screen.

On Adreno 8cx Gen 3, the timestamp probe measured about 10 ms of GPU work and around 0.5 ms for the ten feedback copies in a typical frame. Windows replay waited for the submission fence and returned about 22 guest timestamp results and 7.4 KiB of writable storage data per frame. Preserving the visibility of those results is required before moving the fence wait. These initial measurements were collected with a debugger attached.

In one debugger-attached process, disabling, enabling, then disabling color target reuse gave P50s of 52.84, 47.73 and 51.81 ms, and P95s of 78.22, 68.80 and 71.22 ms. These are medians of the 120-presentation window statistics. The scene issued 625–626 draws per frame across the phases. Reuse avoided about 12.7 new allocations per frame. The sum of the median creation and release costs went from 6.57 ms to 2.13 ms and back to 6.42 ms. The synchronous submission stayed near 12.1 ms. [Color target reuse](../../../peanuts-docs/reference/rendering.md#short-lived-color-target-allocations-on-windows)

With the pool enabled in a normal launch without a debugger, seven steady windows at the first-course spawn gave a median P50 of 33.52 ms and P95 of 33.88 ms. About 11.1 ms went into D3D12 recording and 12.2 ms into submission and fence wait. D3D12 timestamp queries showed about 11.5 ms of GPU work, including 0.53 ms for feedback copies. The measured rate at the host was about 30 frames per second. The 16.67 ms budget and coverage of later courses remain open.

In a no-debugger A/B/A run at the same camera position, early D3D12 submission moved the median end-of-submission wait from 12.34 to 8.22 ms and back to 12.18 ms. Recording stayed between 8.6 and 8.9 ms. Each window still took about 33.6 ms between host presentations. The game kept requesting its two-refresh interval, and the host's pacing wait grew during the early-submission phase. The experiment preserves guest query and storage results and remains opt-in. Skipping driver constant packing saved less than 0.01 ms per frame at this position, so that experiment was dropped. [Early submission](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows)

In one profiled frame at the first-course spawn, 70 render-target binding intervals took 11.07 ms on the GPU. Two intervals with 214 draws each used the 1280×720 `R11G11B10F` scene target and took 4.37 and 2.01 ms. The opt-in split replay also completed a first-course movement and jumping route and reloaded a copy of the earlier two-seed save. Coverage of later courses remains open.

A detailed trace identified the shorter interval as a depth prepass with color writes disabled. The longer interval drew the same scene with color writes enabled and used the same depth target. The prepass uses fragment shader `df7bd0933b772536`, which can discard pixels. Keeping identical D3D12 attachment bindings and leaving unused color targets unbound for the depth prepass produced no repeatable time savings in separate A/B/A runs. The renderer keeps the ordinary binding path.

A second no-debugger A/B/A run compared one, two and one early submissions at 599 draws per frame. The median CPU wall time at the final submission fell from 8.05 ms to 5.96 ms and returned to 8.12 ms. The GPU timestamp gap between command lists went from 4.06 ms to 0.20 ms and back to 3.75 ms. The host still presented about 30 frames per second at the guest's two-refresh interval.

The Windows library can opt into the same reviewed real-time frame clock used on Android with `DM_HORIZON_REALTIME_FPS=1`. All 18 expected instruction words match the Windows 1.2.1 build. With `DM_D3D12_EARLY_SUBMIT=2` and lightweight timing, seven steady 120-presentation windows at the first-course spawn averaged 56.25 FPS. The median window P50 and P95 were 17.17 ms and 19.84 ms. A separate movement and jumping run with full timing had steady windows around 20–22 ms per frame, with longer hitches during the route. In one 120-sample window the new clock measured 2.606 s and published 2.609 s of time steps. Sustained 60 FPS, later courses and timing-sensitive scenes remain open. [Windows real-time frame clock](../../../peanuts-docs/reference/rendering.md#real-time-game-timing-above-a-two-refresh-interval-on-windows)

The real-time mode reloaded the earlier two-seed clear from a copy of the save. The loader rejected one deliberately mismatched build ID and one deliberately mismatched instruction word. A direct DXGI crop was also tested at the same camera position. The median presentation copy and fence took 0.40, 0.41 and 0.52 ms in the off/on/off phases, so the preview retains its established crop blit.

Per-frame tracing during the movement route found 409, 359 and 331 ms intervals when previously unseen scene geometry entered view. Native graphics pipeline creation accounted for 383, 287 and 281 ms of those intervals, respectively. Reusing sampled texture bindings avoided about 1,010 lookups per frame in a separate stationary A/B/A run. The median binding cost was 3.90, 3.86 and 3.98 ms. A separate test could omit only eight read-only UAV barriers per frame. Neither experiment yielded a repeatable frame-rate gain.

Two launches with the same first-course input sequence compared an empty D3D12 pipeline library with a restart using the saved library. In presentations 2,470–3,900, intervals above 50 ms fell from 28 to seven and the longest interval went from 405 to 79 ms. The restarted run recorded 1,263 library hits through presentation 4,680. This test used the existing system driver cache in both launches. New pipeline combinations can still compile during gameplay. [Windows graphics pipeline cache](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay)

Separate A/B/A runs at the first-course spawn tested retaining byte-identical geometry uploads and submitting prefixes at draw boundaries. Geometry reuse saved 1.12 MiB of uploads per frame, but the median 120-frame window P50 was 18.54, 20.35 and 18.52 ms. The draw-boundary test kept both prefix thresholds and moved submission from the next render-target bind to the next draw. Its window P50 was 17.16, 20.12 and 17.41 ms. The GPU gap between command lists was 1.35, 2.79 and 1.38 ms. Both experiments were removed.

DXGI display sampling during a separate first-course movement run observed 99 changes over 147 refreshes in the 120-presentation window ending at frame 3,480. The host mean was 20.33 ms, or 49.2 presentations per second. Within the same window, consecutive present IDs covered 24 extra refreshes, and the polls missed 22 present IDs. The observed change count is a lower bound. The log cannot distinguish every dropped presentation from a presentation missed between polls. [DXGI display timing](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows)

At the first-course spawn, a timer experiment compensated for up to 1 ms of lateness in the preceding 60 Hz presentation. In the off/on/off windows the median host P50 was 17.04, 16.77 and 17.05 ms. The median window mean was 17.74, 17.31 and 17.30 ms. DXGI observed 88.2%, 91.0% and 92.8% as many frame changes as refreshes in the three phases. The experiment was removed because it improved the host median without a consistent gain in display cadence.

Moving the presentation-copy fence from before the flip to the next allocator reset reduced the median host copy time at the first-course spawn from 0.46 to 0.10 ms and back to 0.36 ms. The render submission still waited for any guest-visible readback. The 960 frames in the experimental phase did not block at allocator reuse. Median window means were 17.21, 17.05 and 16.92 ms. DXGI observed 92.0%, 93.9% and 96.6% as many frame changes as refreshes.

In a second run, the character ran and jumped to a heavier viewport in the first course. The host copy took 0.11 ms with the wait deferred and 0.49 ms in the final control phase. The median window means were 21.25 and 21.41 ms, and DXGI observed 62.9% and 59.8% as many frame changes as refreshes. The first control phase overlapped the movement and loading transition, so it is excluded from this frame-rate comparison. [Presentation-copy fence](../../../peanuts-docs/reference/rendering.md#windows-waits-for-the-presentation-copy-before-queuing-the-flip)

On the 60 Hz test display, letting DXGI pace single-refresh frames produced median window means of 17.54, 16.69 and 17.48 ms in a stationary off/on/off run. DXGI observed 87.4%, 92.5% and 82.0% as many frame changes as refreshes. The middle phase averaged about 59.9 host presentations per second across the median window. The P95 host intervals were 19.26, 19.45 and 19.23 ms, and the display still missed refreshes. The presentation comparison runs used the existing driver cache without loading the host's persistent pipeline library. [DXGI frame pacing](../../../peanuts-docs/reference/rendering.md#dxgi-frame-intervals-stall-the-windows-present-copy)

The guarded DXGI option and deferred copy passed a first-course running and jumping smoke test together. In a repeat with a seeded native pipeline library, the final six windows had a median mean of 22.06 ms and a P95 of 25.85 ms. The log confirmed DXGI pacing on the 60 Hz output, and the final windows had no allocator waits. The run left a clean error log. One library checkpoint recorded 1,698 hits and 8,560 misses despite loading an existing library. The test used a copy of the cache and save.

The version 2 pipeline key excludes vertex attributes outside the shader's inputs, unused attachment and blend state, and guest structure padding. In first-course runs from independent empty application caches, the final checkpoints stored 433 entries with the new key and 3,319 with the old key. A restart with the new library reported 351 hits and 11 misses at its last checkpoint. From 120 to 1,680 presentations after the first-course scene match, the new key's cold run had 30 intervals of at least 50 ms and the restart had four. The largest interval fell from 412 to 77 ms. The old-key cold run ran after the new-key runs with the system driver cache enabled, so the cold runs support the entry-count comparison and do not isolate first-run compiler time. The restarted build's later movement windows still had a median mean of 21.74 ms. [Windows graphics pipeline cache](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay)

Reusing identical GPU-visible sampler tables within a descriptor page eliminated about 452 copies per frame in an off/on/off run at the first-course spawn. The CPU time spent on descriptor copies remained about 0.10 ms per frame, compared with 4.1–4.3 ms for all reflected bindings. The median window mean host interval was 17.51, 18.23 and 17.45 ms. DXGI observed 91.1%, 82.8% and 90.1% as many frame changes as refreshes. The sampler table experiment was removed.

Suppressing unchanged D3D12 pipeline, root signature and fixed-function state removed about 3,884 API calls per frame at the same scene. The median draw issue time was 1.74, 1.58 and 1.76 ms in the off/on/off run. The median window mean host interval was 19.31, 19.27 and 18.66 ms. DXGI observed 76.3%, 75.9% and 77.9% as many frame changes as refreshes. The experiment was removed.

During the first-course running and jumping benchmark, the last six windows had a median of 4.40 ms for full reflected binding and 2.71 ms for sampled views on instrumented frames. These frames used about 2,639 sampled views per frame. View cost includes texture preparation and attachment feedback, so this measurement does not assign all of the time to descriptor lookup. [Binding cost sampling](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows)

Caching resolved views for ordinary sampled textures yielded about 1,013 hits per frame in a stationary off/on/off run. The median window mean host interval was 18.31, 17.92 and 18.34 ms. DXGI observed 81.5%, 88.4% and 84.1% as many frame changes as refreshes. This run covered one stationary scene.

Extending reuse to attachments outside feedback draws yielded about 2,333 hits per frame. In a separate stationary off/on/off run, median window CPU binding cost was 4.04, 3.71 and 4.16 ms. The median window mean host interval was 17.68, 17.29 and 17.43 ms. DXGI observed 92.3%, 91.6% and 93.0% as many frame changes as refreshes. The CPU savings are measurable and the display cadence remains inconclusive. [Sampled view reuse](../../../peanuts-docs/reference/rendering.md#repeated-sampled-view-resolution-on-windows)

With sampled view reuse enabled, the first-course running and jumping script finished with a clean error log. Its final six windows had a median of 2,463 cached views per frame, 4.11 ms spent on bindings and a mean host interval of 21.11 ms. This separate movement run verifies the route and shows that the host still exceeds the 16.67 ms frame budget during play.

At a heavier first-course viewport, comparing two, four and two early prefixes gave median final fence waits of 3.14, 2.38 and 2.81 ms. The median window means were 21.84, 20.96 and 21.01 ms. Record time grew from 15.05 ms in the final control to 15.50 ms in the four-prefix phase. Because removing the extra prefixes scarcely changed the final frame interval, the renderer retains the two-prefix schedule. [Early submission](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows)

In that run, 136 presenting-thread waits sampled from frames 2,500 through 4,680 were indefinite SDK address waits signalled by the same producer. The median total wait was 1.76 ms, with 0.009 ms from signal to return. Later producer samples identified the guest main thread (`0x1000`, priority 44) on host core 4 with affinity mask `0x10`, already assigned to a performance core. The SDK receive call site (`0x12d5d4`) belongs to `ReceiveLightMessageQueue`. The sender reaches the matching address signal at `0x12caf8`. The work performed before that message remains open. [Windows address wait sampling](../../../peanuts-docs/reference/threads.md#windows-address-arbitration-scans-the-guest-heap)

**Open.** With [per-frame guest timing](../../../peanuts-docs/reference/threads.md#windows-address-arbitration-scans-the-guest-heap), presentations 2,761?3,840 contained 69 host intervals of 24 ms or more. Excluding the frames immediately after screenshots and those with at least 5 ms in pipeline library lookups left 33. In 27 of them the presenting thread spent over 4 ms in address waits. The median wait was 10.90 ms. In a separate trace of 3,720 waits after presentation 2,040, the median signal-to-return delay was 0.011 ms. Main-thread yields (SleepThread with ?1, logged for calls over 0.5 ms) overlapped 856 ms of the 9,718 ms of waiting. The 20 ?s sleep requests above the same logging threshold overlapped only 53 ms. On frame 4,271, yields overlapped 41.91 ms of a 55.17 ms wait. These probes track overlap and do not identify what ran during each yield.

A split command registration lock let three recording workers publish command segments during D3D12 replay. Four consecutive 840-presentation phases at the Wonder Flower alternated split and original locking. The median 120-frame window totals per frame across workers were 0.048, 9.613, 0.040 and 13.484 ms. Host means for the four phases were 18.05, 17.63, 16.97 and 17.16 ms. DXGI observed 778/910, 790/889, 785/855 and 801/865 changes per refresh. The worker waits overlapped and shortening them gave no consistent end-to-end gain. The split lock was removed.

The presenter shared host core 5 with the most frequent signaler of the main thread. A temporary build moved only D3D12 submission to an additional performance core, then restored the thread binding. At the Wonder Flower, four 840-presentation phases alternating extra and original cores averaged 17.33, 17.79, 17.26 and 17.56 ms. A second run stopped earlier at the horizontal pipe and reversed the order. Its means were 16.69, 18.00, 17.30 and 16.75 ms. The first control there showed 836 DXGI changes over 841 refreshes. This did not reproduce across all four phases. The experiment was dropped.

A cache of uniform views reproduced a stuck, skewed transition into Piranha Plants on Parade. An in-submission `OP_UPDATE_UB` could leave the cache pointing at an upload of the previous bytes. A dispatch self-test reproduces the stale read with the faulty cache. A diagnostic build that invalidated the cache on the write passed that test and let Yoshi enter the course and jump across the note blocks. The first-course off/on/off comparison for the corrected cache measured uniform-binding samples of 0.71, 0.61 and 0.71 ms per frame, with median window mean host intervals of 19.61, 20.00 and 19.86 ms. The cache was dropped and the host retains the regression test. [In-batch uniform writes](../../../peanuts-docs/reference/rendering.md#dynamically-indexed-guest-constants-on-windows)

An off/on/off trial released unused color, feedback and shader-storage pools while the final render fence was pending. With the warmed pipeline library at the heavier first-course viewport, the median 120-presentation window means were 23.27, 20.06 and 21.07 ms. The final fence wait moved from 3.21 to 2.08 to 2.99 ms, while the measured display changes per refresh were 58.5%, 74.1% and 65.5%. The first control overlaps the end of the scripted movement, and the final control is a closer comparison. The renderer exposes the change as an opt-in. [Windows resource pool releases](../../../peanuts-docs/reference/rendering.md#unused-windows-resource-pools-are-released-after-the-submission-fence)

With the pool release option enabled, a copied two-seed save loaded Piranha Plants on Parade and displayed the opening note-block scene through 4,680 presentations. In the last 120 presentations with Yoshi standing, host intervals averaged 16.67 ms with P95 at 17.42 ms. DXGI reported 118 display changes over 120 refreshes and the error log was empty.

Vertex and index sampling isolated a recurring cost at the first-course pipe below the tree. In the last 120 presentations, the host averaged 21.74 ms. Sampled frames spent 5.24 ms validating guest input ranges and 0.22 ms creating about 557 input snapshots totalling 1.20 MiB. Near the course entrance, the same measurements were 0.12 ms, 0.24 ms and 1.13 MiB. Input samples include index validation during draw emission. [Vertex and index input sampling](../../../peanuts-docs/reference/rendering.md#vertex-draw-bases-and-storage-buffers-in-windows-dxil)

**Resolved: repeated alias queries at the first pipe.** A single run with the same camera and warmed library compared merged alias ranges, the former cache, then merged ranges again. The three phases covered 960, 960 and 1,200 presentations. Median alias queries per frame were 0, 76 and 0. Median sampled input validation took 0.16, 4.96 and 0.16 ms. Across 120-presentation windows, median mean host intervals were 16.67, 21.46 and 16.67 ms and median P95 intervals were 19.71, 26.19 and 19.46 ms. DXGI observed 924 changes over 977 refreshes, 813 over 1,226 and 1,180 over 1,207. The measurements include the diagnostic query counters and periodic captures. [Windows alias range cache](../../../peanuts-docs/reference/memory.md#virtual-address-memory-on-windows-arm64)

With the merged cache and detailed timing probes disabled, Peach ran from the brick arch to the water pipes. Across the nine 120-presentation windows ending at 2,880–3,840, the median window mean was 18.18 ms. The window ending at 3,120 reached P95 92.75 ms. The 15 later windows at the water pipes had a median mean of 16.91 ms and 1,719 observed display changes over 1,850 refreshes. The run used a separate save, early submissions, sampled view reuse, deferred present, pool release overlap, 60 Hz DXGI pacing and a seeded pipeline library. It ended at 5,760 presentations with an empty error log. Movement hitches remain open.

**Resolved: serial ASTC decoding during streaming.** On two runs from independent copies of the same first-course save and pipeline library, the median time to decode the five 2,048 × 2,048 ASTC 4 × 4 top levels fell from 62.96 to 16.17 ms. The 6 × 5 top level took 41.45 and 10.69 ms. A separate ARM64 comparison matched all RGBA bytes on 54 synthetic levels across 4 × 4, 6 × 5 and 12 × 12 blocks, linear and sRGB profiles, including partial edge blocks and small levels following large ones. The parallel run reached the Wonder Flower and 5,760 presentations with an empty error log. Different draws grouped the uploads differently in each run. [Windows ASTC decoding](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows)

**Experimental: first-course texture streaming.** The six large ASTC textures used near the first pipes were registered about 36 seconds before their first draw. Reusing upload buffers helped three of six allocations and left decoding on the draw path. Preparing everything synchronously produced 411 and 470 ms registration frames. Both trials were removed. [Background ASTC staging](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) is available with `DM_D3D12_PREFETCH_ASTC=1`.

Three runs used the same executable, separate save copies and identical starting pipeline libraries. The first run with staging enabled still had 38 frames over 50 ms during presentations 2,761?3,840. Pipeline library lookups exceeded 16.67 ms on 37 of them. On the next two launches, the six textures appeared across four frames each. With staging disabled these took 157.18, 126.81, 66.81 and 64.16 ms, with at most 1.92 ms in pipeline lookups. With staging enabled, all six snapshots matched and the four frames took 28.38, under 24, 25.65 and under 24 ms. Peak working sets were 3,985 and 4,052 MiB on these two launches. Eight map textures were staged without being sampled on the test route.

Across the same 1,080 presentations, the last two launches averaged 18.86 and 18.11 ms per frame. DXGI observed 1,005 changes over 1,222 refreshes and 1,022 over 1,173. Character selection, movement and driver cache state varied. Seven frames in the control had more than 16.67 ms in pipeline lookups, compared with zero in the last run. The aggregate difference cannot be attributed to staging alone. Sustained 60 Hz remains open.

**Open: first-use stalls on a pipeline library hit.** Two launches of the same executable used independent copies of the same 66,030-byte pipeline library. Both reached the first course at presentation 1,560. From 2,001 through 5,760, the first launch had 77 successful library lookups taking at least 16.67 ms each. Their median preparation time was 0.03 ms and median lookup was 40.91 ms. On restart, one hit exceeded that threshold. The test leaves the system driver cache enabled and does not isolate its effect. On restart frame 2,901 took 141.50 ms, including 38.82 ms allocating textures and 82.72 ms uploading them. The median of nine 120-presentation mean intervals ending at 2,880–3,840 was 17.54 ms. [Windows pipeline library](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay)

**Experimental pipeline warmup.** With the pipeline cache enabled, add `DM_D3D12_PIPELINE_WARMUP=1` before launching to learn and reuse the states for previously seen shader pairs. See [Windows pipeline warmup](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay). A trace found 76 successful lookups over 16.67 ms after presentation 2,000. They took 3.33 s combined. Both stages of each affected program had been registered at least 1,294 presentations before the draw.

Two fresh filenames held SHA-256-identical host binaries. Each run used a separate save copy, a copy of the same 66,030-byte starting library and a 523-entry state file from an earlier run. Only the second enabled warmup. The system driver cache remained enabled. Through presentation 2,000, successful lookups taking at least 16.67 ms fell from 196 to 17. From 2,001 to 5,760 they fell from 73 (3,180 ms) to four (218 ms), all four absent from the state file. During presentations 2,761?3,840, host intervals averaged 21.06 and 19.23 ms and 38 and seven intervals exceeded 50 ms. DXGI observed 986 changes in 1,365 refreshes and 1,005 in 1,246. Both runs reached the Wonder Flower with empty error logs. Character, timing and camera differences limit direct comparison. In the last 1,800 presentations the mean worsened from 16.89 to 17.75 ms, and peak process working sets were 4,244 and 4,499 MiB. The option remains off by default. Unseen materials and steady frame pacing remain open.

With the final state and shader-name checks, a fresh executable loaded the preceding run's 548 records. The movement window averaged 17.01 ms (58.78 host FPS), with 1,049 observed changes over 1,102 refreshes. The final 1,800 presentations averaged 17.87 ms. Six slow lookups after frame 2,000 totaled 214 ms, all outside the input records. The run reached the Wonder Flower at 5,760 presentations with an empty error log. A separate offscreen fixture checked the triangle and clear color through two program lifetimes. A seeded record produced two scheduled lookups, while a changed signature or truncated record produced none and retained correct pixels.

A temporary cache of validated guest address intervals hit about 5,750 times per frame at the Wonder Flower. In four alternating 840-presentation phases starting with the cache enabled, the median sampled lookup costs were 0.32, 0.38, 0.32 and 0.38 ms per frame. Host means were 17.12, 17.06, 16.78 and 16.89 ms. The extra cache was dropped.

**Resolved: repeated attachment allocation.** Ten consecutive frames showed a fresh 320 ? 180 five-mip color target in every frame and alternating small targets released shortly before their next use. In four 840-presentation phases alternating extended and original color reuse, median allocations per frame were 1.8, 3.1, 1.8 and 3.1. Median CPU creation and reuse costs were 0.42, 0.63, 0.34 and 0.52 ms. Phase means were 17.73, 17.53, 16.83 and 16.94 ms. The allocation saving repeated, while frame times varied.

At the Wonder Flower, a separate trial alternated depth reuse off, on, off and on over four 840-presentation phases. Median new depth allocations per frame were 4.13, 0.08, 4.00 and 0.00. Median CPU time creating or reassigning depth targets was 0.71, 0.02, 0.72 and 0.01 ms. Texture retirement took 0.74, 0.32, 0.71 and 0.29 ms. Host means were 17.24, 17.00, 17.62 and 17.58 ms. DXGI observed 800/869, 808/857, 797/888 and 796/886 changes per refresh. A concurrent host test overlapped the first control, so the second pair is the cleaner comparison. [Windows attachment pools](../../../peanuts-docs/reference/rendering.md#short-lived-color-target-allocations-on-windows)

**Open: frame pacing after pooling.** The combined ARM64 build used the same copied save and starting pipeline library with 548 warmup entries. Presentations 2,761 through 3,840 averaged 17.28 ms (57.86 host FPS) with 1,014 observed display changes over 1,120 refreshes. Median window record, submission and GPU span times were 9.50, 5.01 and 10.42 ms, respectively. CPU and GPU work overlap. Excluding the frame immediately following each capture, 33 of 46 guest intervals of at least 24 ms included over 4 ms of address waits. The two longest intervals were 61.45 and 57.19 ms with waits of 46.88 and 42.44 ms, no new pipelines and no library hits on those frames. At the Wonder Flower, the final 1,800 presentations averaged 17.16 ms (58.28 host FPS) with 1,735 observed changes over 1,853 refreshes. There were four depth reuses per frame at a median cost of 0.01 ms. The run ended at presentation 5,760 with an empty error log. The waits do not establish what delayed the producer.

**Open: signal chain behind long presentations.** In a separate first-course trace, the presenter spent 523.24 ms in 66 address waits longer than 4 ms during presentations 2,761 through 3,840. All 66 signals came from the main thread. Within those intervals, main-thread queue time before signals from workers on host cores 5, 6 and 4 covered 94.0, 101.7 and 53.5 ms respectively. Wake-to-return time was counted separately. Main-thread `SleepThread(-1)` calls covered 82.3 ms, including 22.28 ms of the longest 36.30 ms wait. The temporary probe recorded address waits over 0.75 ms and sleep calls over 0.8 ms. It measures overlapping intervals and leaves shorter calls unclassified.

In another run, the main thread alternated between a spare performance core and its original core at the Wonder Flower. Four 840-presentation phases averaged 17.85, 17.24, 16.91 and 16.75 ms. DXGI observed 795/899, 817/869, 820/852 and 827/844 changes per refresh. The number of guest intervals of at least 24 ms fell throughout the run (46, 21, 15 and 7, excluding the frame immediately after a capture). The original binding was faster in each pair and the time trend limits attribution. The experiment was dropped.

The [Windows wait chain analyzer](../../../peanuts-docs/reference/threads.md#windows-address-arbitration-scans-the-guest-heap) partitioned 23 presenter address waits of at least 4 ms across presentations 2,761 through 3,840 in a new first-course run. They totaled 234.90 ms. Tracking the producers recursively attributed 101.45 ms to yields, including 67.62 ms on the main thread, and 31.18 ms to wake-to-return intervals. Another 102.28 ms remained unclassified. The run averaged 59.23 host FPS in this window. DXGI observed 1,047 changes over 1,094 refreshes. It reached the pipe below the tree at 4,560 presentations. An earlier capture stayed on the world map and was excluded.

**Experimental worker scheduling.** Add `DM_HORIZON_WORKER_SPARE=1` to the Windows launch settings above to allow eligible workers to share one more performance core. [Windows worker affinity](../../../peanuts-docs/reference/threads.md#windows-guest-workers-inherit-the-lowest-numbered-host-cores)

Two runs at the Wonder Flower alternated worker affinity over four 840-presentation phases each. The first started with the spare allowed and averaged 17.50, 17.08, 16.68 and 17.03 ms. The second started with the original affinity and averaged 17.23, 16.73, 16.98 and 16.83 ms. Across 28 windows per condition, the means with original and expanded affinity were 17.08 and 16.94 ms (58.55 and 59.05 host FPS). Median window P95 fell from 19.63 to 17.61 ms and median presenting-thread address wait from 1.58 to 1.23 ms. DXGI observed 3,249 changes over 3,443 refreshes and 3,304 over 3,414. The first expanded phase had 38 guest intervals of at least 24 ms excluding intervals immediately after captures, compared with 20 in the following control. The option remains off by default.

Two launches enabled the spare from startup, with pipeline warmup and ASTC prefetch. Both confirmed processor 7 as the spare and reached 5,760 presentations with empty error logs. In the first launch the movement window averaged 57.20 host FPS. Frame 3,772 took 346.50 ms including 182.61 ms of pipeline hits and 146.00 ms building four pipelines. Five slow lookup keys were absent from the starting history and present in the 591 records copied into the second launch. At the Wonder Flower the final 1,800 presentations averaged 59.71 host FPS with 1,780 observed display changes over 1,809 refreshes.

The second launch followed a different route and stopped near the pipes. The movement window averaged 56.50 host FPS. No successful pipeline lookup exceeded 16.67 ms in that window. The three longest guest intervals (60.22, 56.07 and 53.50 ms) included 44.98, 41.60 and 34.07 ms of address waits. The final 1,800 presentations averaged 59.83 host FPS with 1,778 observed changes over 1,805 refreshes. These runs do not establish that every previously slow pipeline was exercised again. Movement stalls and sustained display cadence remain open.

**Resolved: lost warmup after the native library is unavailable.** A launch with only the 591-entry history file loaded zero states before the fix. With [background pipeline reconstruction](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay), two SHA-256-identical executables with fresh filenames started with separate empty application libraries, copies of that history and separate save copies. Worker spare, ASTC prefetch and the other timing settings were the same. The first enabled warmup, the second disabled it. System driver caching remained enabled. Both runs reached the Wonder Flower with Luigi and ended at 5,760 presentations with empty error logs. Character movement and driver cache behavior can vary across launches.

With warmup enabled, replay consumed 466 distinct rebuilt states. Through presentation 2,000, seven logged hitches spent at least 16.67 ms creating pipelines on the draw path, compared with 61 in the control. The course match took 33.49 and 39.50 seconds. During presentations 2,761 through 3,840, mean intervals were 16.68 and 18.53 ms (59.95 and 53.96 host FPS). The longest intervals were 33.44 and 468.52 ms. Zero and 20 frames exceeded 50 ms. DXGI observed 1,063 changes over 1,081 refreshes and 1,038 over 1,201. The final 1,800 presentations averaged 57.41 and 56.84 host FPS. In the warmup run, 68 of 70 guest intervals of at least 24 ms in that final window included over 4 ms of address waits, excluding the first frame after each capture. Previously unseen states and thread stalls remain open.

**Experimental progress yields.** Set `DM_HORIZON_PROGRESS_YIELDS=1` for the [Windows implementation of the upstream progress heuristic](../../../peanuts-docs/reference/threads.md#windows-workers-yield-repeatedly-while-advancing-through-a-batch). It only targets consecutive `SleepThread(-1)` calls. Two temporary builds at the Wonder Flower alternated the heuristic and normal handoff over four 840-presentation phases each, with the spare worker processor enabled. The first began with the heuristic and averaged 16.73, 17.95, 16.73 and 16.74 ms. The second began with normal handoff and averaged 16.68, 16.69, 16.75 and 16.79 ms.

During the first 720 presentations of each phase, about 182 calls per frame across threads had a changed register signature. Cumulative wall time for those calls was about 0.005 ms per frame in all four experimental phases and 2.230, 0.252, 0.097 and 0.316 ms in the controls. Thread times can overlap. Across 3,360 presentations per setting, the host averaged 59.76 FPS with the heuristic and 58.72 without. DXGI observed 3,321 changes over 3,373 refreshes and 3,291 over 3,434 respectively. One control phase with 57 guest intervals of at least 24 ms after excluding post-capture frames accounts for most of the difference. The second run did not reproduce the frame-rate gain and the median window P95 was similar (17.72 and 17.66 ms). The option remains off by default.

The host uses exact x19 through x28 comparisons in place of the probe's register hashes. Enabled from startup with the worker spare and warmed library, it reached the pipes below the Wonder Flower with Luigi. Presentations 2,761 through 3,840 averaged 58.06 host FPS with 1,032 observed changes over 1,116 refreshes and no intervals above 50 ms. The final 1,800 averaged 59.70 host FPS with 1,779 observed changes over 1,809 refreshes. The error log was empty. Address waits still exceeded 4 ms in 37 of the 44 guest intervals of at least 24 ms during the movement window, excluding post-capture frames.

**Piranha Plants on Parade (Windows ARM64, 1.2.1).** Red Yoshi reached the musical Wonder effect in two 5,760-presentation runs with progress yields, a spare worker processor, ASTC prefetch and pipeline warmup enabled. Each used a separate copy of the same two-seed save. In the first run, 591 recipes from the first course accompanied a native library from an earlier second-course visit. Presentations 1,681 through 3,600 averaged 54.69 host FPS with 1,794 observed changes over 2,106 refreshes. Of 21 intervals above 50 ms, the worst was 294.21 ms at frame 3,252, including 260.53 ms building three graphics pipelines. The scripted movement stopped during the song. Yoshi lost a life and resumed at the checkpoint.

Replaying with the resulting library and 729 recipes and extending the jump sequence reached the large singing plants. The same presentation range averaged 58.57 host FPS with 1,842 changes over 1,967 refreshes. Hitch logs in that range recorded 0 ms of foreground pipeline creation compared with 1,635.7 ms previously. The single interval above 50 ms took 69.04 ms without a pipeline build or library lookup. Farther into the song, four intervals exceeded 50 ms, including 242.17 ms at frame 4,469 with 222.52 ms building five pipelines. The history grew to 746 recipes. Driver cache state and movement differed, so these runs cannot isolate the effect of warmup. Both error logs were empty and all three save files matched the source by SHA-256.

Repeating the extended script with those 746 recipes reached the large singing plants again, with different jump timing relative to the scenery. Presentations 1,681 through 5,760 averaged 59.14 host FPS with 3,981 changes over 4,139 refreshes. Through 3,600 the mean was 58.37 FPS. Frame 1,898 included 50.28 ms of guest address waits in a 62.54 ms guest interval. Frame 3,053 included 29.98 ms of texture uploads in 57.84 ms. From 3,601 through 5,760 the mean was 59.84 FPS with 2,146 changes over 2,165 refreshes and no intervals above 50 ms. Six of seven guest intervals of at least 24 ms in that section included over 4 ms of address waits after excluding frames immediately following captures. Hitch logs recorded no foreground pipeline creation in either section. The history gained one recipe. The error log was empty and all three copied save files still matched the source. These runs did not test save writes or finish the course.

**Experimental medium ASTC prefetch.** The 57.84 ms interval above included two 1024x1024 ASTC 4x4 textures. Decoding their first two levels took 16.56 ms on the draw path. The large-only prefetch filter excluded both. Two further runs started with copies of the same 746-recipe history and native library. A 12 Mi pixel trial still decoded both at frame 3,077 (51.46 ms including 24.07 ms of uploads). At 40 Mi pixels, both snapshots registered at frame 1,152 matched on frame 3,042. Uploading six textures took 1.25 ms. That frame still took 29.95 ms including 14.53 ms in submission. See [Windows ASTC staging](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows).

In order of large-only, 12 and 40 Mi pixels, the largest course-entry upload between frames 1,400 and 1,680 took 283.31, 211.37 and 118.30 ms. Peak working sets were 3,899, 4,172 and 4,149 MiB. Presentations 1,681 through 5,760 averaged 59.14, 58.78 and 58.55 host FPS. In each medium trial three foreground pipeline builds alone took over 500 ms combined. Movement, executable names and driver cache conditions differed. Keep the expanded mode opt-in. The smaller upload stalls do not establish an overall frame-rate improvement.

The final mode 2 build started with the 40 Mi pixel trial's library and history. Both textures matched again at frame 3,082. The frame took 28.16 ms including 1.22 ms of uploads and 13.09 ms of submission. Presentations 1,681 through 5,760 averaged 59.01 host FPS with 3,972 changes over 4,149 refreshes. The final 2,160 averaged 59.85 FPS. Peak working set was 4,140 MiB. Three frames before the transition still spent 240.29, 199.56 and 113.58 ms creating pipelines. The original lookup trace omitted fast misses. The compute trace below identifies the source. All three medium runs reached the large singing plants, finished 5,760 presentations with empty error logs and left all three copied save files identical to the originals.

**Resolved: repeated first-dispatch compilation on Windows.** Separate compute tracing identified the three pre-transition builds as compute shaders `b35a38410d4c8a29`, `edf0de73b593292d` and `8df770199b1ca0b6`. A diagnostic host spent 253.35, 201.64 and 109.99 ms on them. The old graphics library never saw those dispatches. [Compute pipeline caching and warmup](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay) now learn only states actually dispatched.

Two differently named, SHA-256-identical executables replayed Piranha Plants on Parade with mode 2 ASTC prefetch, progress yields and a spare worker processor. The first started with 747 graphics recipes. It registered 108 compute programs and learned seven compute states. Four builds on the map took 522.63 ms combined. The three in the course took 208.82, 198.06 and 113.52 ms. With the resulting native library and 754 recipes the same three lookups took 0.061, 0.054 and 0.039 ms. From presentation 1,681 through 3,600 the mean rose from 57.22 to 58.15 host FPS. Intervals over 50 ms fell from five to zero. DXGI observed 1,835 changes over 2,013 refreshes and 1,837 over 1,981 respectively.

Across presentations 1,681 through 5,760 the means were 58.63 and 58.93 host FPS. The replay reached a different part of the parade. Thirteen graphics misses around frame 5,010 were all absent from the starting history and present in the resulting 767 records. Hitch logs attributed 253.2 ms to foreground builds in the second half, with a worst interval of 142.98 ms. Both runs reached the large singing plants, ended with empty error logs and preserved all three files in each save copy. Movement and system driver caching can vary. These measurements establish a first-dispatch improvement on learned routes, with new graphics states still open.

A third fresh executable name with the same hash started with the 767 records and a zero-byte native library input. It consumed 407 background rebuilds. The three in-course compute lookups took 0.092, 0.074 and 0.056 ms. Presentations 1,681 through 5,760 averaged 59.08 host FPS with 3,960 changes over 4,143 refreshes. No interval exceeded 50 ms. The worst was 48.28 ms. The final 2,160 averaged 59.72 host FPS. This run reached the singing plants with no new records, an empty error log and unchanged save copies. The exact set of graphics states sampled can differ between routes.

**Experimental adaptive submission.** With the 767-record history, some fixed two-prefix windows had over 3 ms per frame between GPU command lists. Two Piranha Plants on Parade probes alternated fixed and [adaptive early submission](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows) every 120 presentations in opposite orders. Each started from separate copies of the same native library, 767 recipes and two-seed save. Both reached the large singing plants. For presentations 1,681 through 5,760, fixed versus adaptive host FPS was 59.11 versus 59.79 in the first run and 59.11 versus 59.33 in the second.

Across 4,080 presentations per mode, adaptive submission raised the mean number of early submissions per 120 frames from 217.53 to 240. The mean GPU gap dropped from 0.921 to 0.387 ms and final CPU fence wait from 5.067 to 4.466 ms. Recording rose from 9.665 to 10.229 ms. The host averaged 59.11 versus 59.56 FPS. DXGI observed 3,963 changes over 4,141 refreshes versus 3,989 over 4,111. The mean of window P95 intervals moved from 19.98 to 19.43 ms overall, but from 19.99 to 20.03 ms in the reverse run. The two modes sampled different camera positions. The effect on tail latency remains open.

With `DM_D3D12_EARLY_SUBMIT=adaptive` enabled continuously, Red Yoshi reached the singing plants again. Presentations 1,681 through 5,760 averaged 59.54 host FPS with 4,009 changes over 4,112 refreshes. The final 2,160 averaged 60.00 host FPS rounded to two decimal places, with 2,150 changes over 2,160 refreshes. Four of five guest intervals of at least 24 ms in that section included over 4 ms of address waits after excluding post-capture frames. All three second-course runs had empty error logs and unchanged save copies.

The same executable reached the first-course pipes with Peach. Presentations 2,761 through 3,840 averaged 59.78 host FPS with 1,060 changes over 1,084 refreshes. The final 1,800 averaged 59.73 with 1,773 changes over 1,808 refreshes. This route differs from earlier Luigi tests. The game changed all three files in the isolated first-course save. A fresh copy of that result reopened the world map, entered the first course with Luigi and reached the pipe at 2,240 presentations. Both error logs were empty. This checks continued play with the copied save. It does not establish character persistence or full-course completion.

**Experimental short polls.** With adaptive submission and progress yields, a first-course wait trace covering presentations 2,761 through 5,760 recorded 78 presenter address waits of at least 4 ms totaling 618.74 ms. Within the 45 guest intervals of at least 24 ms excluding intervals immediately after captures, 27 such waits totaled 350.14 ms. The producer chain attributed 145.69 ms to yields, 56.48 ms to wake-to-return delays and 147.98 ms to unclassified work. This is a diagnostic run with wait logging enabled.

Two Piranha Plants on Parade probes disabled wait logging and alternated [short polls](../../../peanuts-docs/reference/threads.md#windows-workers-yield-repeatedly-while-advancing-through-a-batch) with the earlier progress heuristic every 120 presentations, starting in opposite modes. Both used adaptive submission, a spare worker processor, mode 2 texture staging and copies of the same native library and 767 recipes. From presentation 1,681 through 5,760, control versus short polls yielded 59.28 versus 59.51 host FPS and 59.20 versus 59.93. Across 4,080 presentations per mode the means were 59.24 and 59.72. DXGI observed 3,995 changes over 4,133 refreshes and 4,015 over 4,098. Mean window P95 was 19.41 and 18.62 ms.

Guest intervals of at least 24 ms excluding post-capture frames fell from 24 to 15 and from 24 to 8. Of these, 19 control and five experimental intervals had over 4 ms of address waits. Both runs reached the large singing plants with empty error logs. The camera and draw counts varied. Energy and sustained thermal effects remain unmeasured.

The continuous short-poll build reached the first-course checkpoint with Peach. Presentations 2,761 through 3,840 averaged 59.78 host FPS (1,056 changes over 1,084 refreshes), matching the earlier adaptive run's host mean. The slowest interval in this range took 38.93 ms including 14.91 ms of uploads. The last 1,800 averaged 59.67 FPS with 1,777 changes over 1,810 refreshes. The longest guest interval in that section took 45.93 ms including 33.07 ms of address waits. The peak working set was 4,631 MiB versus 4,126 MiB previously. The camera stopped at a different pipe and the cause of the memory difference is open. The error log was empty. The three resulting save files matched the earlier Peach run by SHA-256. Both second-course probes left their save copies unchanged.

**Experimental learned ASTC prefetch.** A trace without short polls also reached 4,598 MiB of sampled working set at 39 seconds. The earlier 505 MiB difference is not specific to short polls. Three first-course runs each registered 128 prefetch candidates with 43 validated uses in mode 2. Several frames spent over 10 ms uploading textures, including groups of 512 by 512 ASTC images below the original cutoff.

With [learned staging](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows), use `DM_D3D12_PREFETCH_ASTC=3` in place of mode 2 for repeated routes. The initial trial learned 163 fingerprints. At the first course entrance, the largest hitch spent 211.36 ms uploading textures. A filtered replay spent 137.52 ms on uploads in that frame and a return to mode 2 took 223.77 ms. The trial still evicted textures before their first sample. The final implementation retains compressed sources for later staging when the first draws release space. See the second-course tests below for the later change to unfamiliar textures.

Three 5,760-presentation runs of the same executable used mode 3, mode 2 and mode 3. All started with separate copies of the same first-course save, native library and 767 pipeline records. Both mode 3 runs started with the same 163 texture fingerprints. They resumed 92 and 102 deferred jobs and validated 52 and 58 of those at first sample. In run order the main course-entry frames took 260.47, 541.12 and 244.40 ms including 128.65, 304.88 and 122.23 ms of texture uploads. Between presentations 1,681 and 5,760, hitch logs contained zero, twelve and zero frames with uploads over 5 ms. Recorded upload time in those hitch logs totaled 5.03, 120.24 and 1.92 ms.

The same 4,080-presentation windows averaged 59.61, 59.53 and 59.85 host FPS with 4,005/4,107, 4,000/4,112 and 4,029/4,090 observed display changes per refresh. Peak working sets were 4,448, 4,349 and 4,708 MiB. The first two runs used Luigi and produced identical save files. The final run used Yellow Toad. All reached the pipes with empty error logs. Character choice, movement and driver caches varied. The smaller upload stalls repeated, but the trials establish neither a working set saving nor sustained full speed.

**First visit to a different course with learned textures.** A 10,560-presentation Red Yoshi run started with 166 first-course texture fingerprints. Filtering out every unknown image left four new 1024 by 1024 images to decode on the second-course draw path. Two decoded on frame 3,220, which took 59.00 ms including 27.00 ms uploading textures. With [spare capacity for unfamiliar images](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) and the same 166 fingerprints, all four snapshots matched at first use. The corresponding frame 3,049 took 29.29 ms including 1.19 ms uploading textures and 14.60 ms submitting. Neither frame built a pipeline. Course-entry upload time on the largest hitch fell from 332.40 to 130.44 ms. These runs used different executables and the second reused the first run's pipeline history. Sampled working sets before the end of the parade reached about 3,678 and 4,045 MiB respectively. The guest scene and driver state can affect memory and timing.

The first script jumped against the right edge beside the Wonder Seed. At frame 6,111 the game spent 514.56 ms of a 573.76 ms interval creating eight graphics and two compute states. On replay the compute lookups took 0.047 and 0.059 ms, and the seed transition took 45.63 ms with no foreground builds. Briefly steering back toward the seed allowed Red Yoshi to finish Piranha Plants on Parade. The first clear showed the flagpole at frame 7,500, the results at 7,800 and the four-seed world map at 8,700. Presentations 6,601 through 8,400 averaged 54.53 host FPS. Hitch logs recorded 63 foreground pipeline builds totaling 2,663 ms and 25 intervals over 50 ms.

**Second-course clear and reload (1.2.1).** Two 10,560-presentation clears used the same adaptive, short-poll, mode 3 executable and independent copies of the same two-seed save. The second clear used the native library, 865 pipeline records and 259 texture fingerprints saved by the first clear. Both runs reversed direction at presentation 6,600 to collect the seed. An intervening attempt missed that input cue, collected the seed late and stopped before the flagpole. It was excluded. The final replay recognized the seed area under both lighting conditions.

| Presentation range | First clear, host FPS | Warm clear, host FPS | Warm observed changes / refreshes |
|---|---:|---:|---:|
| 1,681 through 5,760 | 59.44 | 59.74 | 4,016 / 4,098 |
| 5,761 through 6,600 | 59.72 | 59.99 | 835 / 840 |
| 6,601 through 8,400 | 54.53 | 59.55 | 1,768 / 1,814 |
| 1,681 through 8,400 combined | 58.08 | 59.72 | 6,619 / 6,752 |
| 8,401 through 10,560 including map transition | 55.84 | 57.48 | 2,069 / 2,254 |

On the warm clear the final course section had no intervals over 50 ms and no foreground pipeline builds in hitch logs. Two intervals above 50 ms remained earlier in the course. The camera, input timing and system driver cache can vary. The peak working sets were 4,451 and 4,598 MiB. Both error logs were empty. The final map-only window (8,761 through 10,560) averaged 58.53 host FPS with 1,734 observed changes over 1,845 refreshes. Median window GPU span was 12.39 ms and several windows had 1.5 to 2 ms per frame between GPU command lists. Sustained 60 Hz remains open.

A map prompt check initially timed out after the script entered the course again. With the world-name banner as the reference, another copy of the first clear's save matched the map at frame 880 and ran through 1,800. The HUD showed four seeds, 46 coins, 22 purple coins and three lives before and after reload. All three files matched the first clear by SHA-256 on both reloads. Different clear runs produced different game data files.

**World map submission experiment (1.2.1).** Three launches reopened copies of the same four-seed save with 865 pipeline records and 259 texture fingerprints. The stationary map averaged about 649 draws per frame. In a representative 651-draw frame, the 1368 by 1368 depth pass ended at draw 102, a 720p prepass at 297 and a 189-draw color pass at 502. The ordinary adaptive schedule submitted at 297 and 502. The [three-prefix schedule](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows) added a submission at 102.

Each probe rotated four schedules every 120 presentations after 1,440 warmup frames. The first two used 720 presentations per schedule and the third reversed the order with 960 per schedule. Adaptive versus three-prefix host FPS was 57.80 versus 59.65, 58.45 versus 58.62 and 57.96 versus 59.49. Moving both thresholds to 100 and 300 yielded 54.17 FPS in the first probe. Splitting the color pass at draw 400 yielded 55.66 FPS with two prefixes in the second. In the third, four prefixes yielded 59.05 FPS and 916 observed changes over 975 refreshes, compared with 926 over 969 for three. In the second probe the three-prefix mode had fewer observed changes per refresh than adaptive (682/737 versus 699/740). These windows do not establish a steady 60 Hz result.

Two continuous runs used the same executable, three prefixes first, ordinary adaptive second. Presentations 1,441 through 4,320 averaged 58.70 and 58.52 host FPS respectively, with 2,770/2,944 and 2,784/2,953 observed changes per refresh. The mean of window P95 intervals was 19.60 versus 19.24 ms. The three-prefix schedule reduced CPU fence wait from 5.44 to 4.63 ms but increased recording from 9.16 to 9.65 ms and GPU gaps from 1.62 to 2.72 ms. Excluding intervals after captures, 10 of 14 guest intervals of at least 24 ms included over 4 ms of address waits with three prefixes, versus 3 of 5 with ordinary adaptive. Each run preserved the three save files by SHA-256. Keep ordinary adaptive for the test configuration until the display results improve.

The continuous three-prefix executable also cleared Piranha Plants on Parade with Red Yoshi from a fresh two-seed save copy. Presentations 1,681 through 8,400 averaged 59.61 host FPS with 6,632 observed changes over 6,764 refreshes. The slowest interval was 46.85 ms. The return transition had two intervals above 50 ms (72.10 and 57.99 ms). Presentations 8,761 through 10,560 averaged 57.84 FPS with 1,709 changes over 1,867 refreshes. A copy of this save reopened the four-seed map through 1,800 presentations and all three files matched the clear by SHA-256.

**Rejected attachment retention trials (1.2.1).** On the same map with ordinary adaptive submission, two temporary builds each rotated four policies every 120 presentations over frames 1,441 through 5,280. Allowing one extra unused submission for depth, feedback or both gave 58.73, 59.10 and 58.54 FPS versus 58.86 for the control. The feedback-only policy still averaged 1.32 new snapshots per frame versus 0.79 for the control. A separate trial kept the shared 64 MiB attachment budget and allowed color and depth to skip 8, 32 or 120 submissions. Host FPS fell from 58.40 to 58.15, 56.27 and 55.78. At 120, pool release time dropped from 0.80 to 0.21 ms but target creation time rose from 0.82 to 1.22 ms per frame. Neither trial changed the production pools.

**Shared storage staging (1.2.1).** The four-seed world map issued about 61 storage uploads per frame. With the same adaptive submission settings and a warmed pipeline library, a four-way probe alternated paths every 120 presentations, with 960 measured presentations per path after 1,440 warmup frames. Dedicated staging with per-copy mapping, persistent dedicated mappings, shared pages for all sizes and [shared pages through 64 KiB](../../../peanuts-docs/reference/rendering.md#small-shader-storage-uploads-on-windows) averaged 57.80, 57.63, 58.84 and 59.40 host FPS. The last two both spent 0.23 ms per frame staging storage. Large uploads were rare in this scene.

A second probe alternated shared, dedicated, dedicated and shared every 120 presentations for eight cycles, with 1,920 presentations per path. The shared path led in six cycles at two-decimal precision. These measurements include fence waits and scheduling variance.

| Map metric | Dedicated | Shared through 64 KiB |
| --- | ---: | ---: |
| Storage uploads (ms/frame) | 0.72 | 0.21 |
| Reflected binding including storage (ms/frame) | 4.49 | 3.73 |
| CPU recording (ms/frame) | 9.29 | 8.00 |
| GPU command list gaps (ms/frame) | 1.72 | 0.90 |
| CPU fence wait (ms/frame) | 5.18 | 6.75 |
| Mean of window P95 intervals (ms) | 19.63 | 18.17 |
| Host FPS | 58.29 | 59.13 |
| DXGI changes / refreshes | 1,844 / 1,976 | 1,892 / 1,948 |

With the shared path enabled continuously, the same map averaged 59.38 host FPS over presentations 1,441 through 4,320 with 2,845 changes over 2,910 refreshes. The earlier dedicated launch measured 58.52 FPS with 2,784 over 2,953. GPU span differed between launches. Nine of 14 guest intervals of at least 24 ms outside post-capture frames included over 4 ms of address waits on the shared run. Both the alternating two-way test and continuous shared launch left all three copied files unchanged by SHA-256.

The shared build cleared Piranha Plants on Parade with Red Yoshi and returned to the four-seed map. Presentations 1,681 through 8,400 averaged 59.67 host FPS (6,631 changes over 6,758 refreshes), similar to 59.72 on the preceding warm dedicated clear. Presentations 8,761 through 10,560 averaged 58.72 FPS (1,761 over 1,840). Peak working set was 4,755 MiB versus 4,598 MiB in that earlier run. The cause of the difference remains open. A fresh copy reopened the four-seed map at presentation 840 and reached 1,800 with all three save files matching the clear by SHA-256.

**Open long frames.** Frames 3,453 and 6,848 took 64.36 and 51.09 ms, including 41.38 and 28.26 ms of reflected binding time. Neither logged foreground pipeline creation or texture uploads. The binding total includes preparation and driver calls. The individual operation responsible remains unknown. The transition back to the map had 69.35 and 66.04 ms intervals at frames 8,451 and 8,486. These single-run differences do not establish a change in hitch frequency.

**Linear texture scan experiment (1.2.1).** A diagnostic second-course clear timed individual bindings over 0.5 ms. Between presentations 1,680 and 10,560, texture 38 crossed that threshold 8,290 times. This 16 MiB linear texture had 8,192 rows of 2,048 bytes. In a separate map run through presentation 2,160, the host compared the shadow even when [Windows write tracking](../../../peanuts-docs/reference/rendering.md#repeated-scans-of-cpu-visible-linear-textures-on-windows) reported clean storage. No comparison found a difference after a clean result. At presentation 1,921 the query took 0.037 ms and the query plus comparison took 1.926 ms. Writes during startup included 52 dirty pages at presentation 323.

The binding trace also found separate spikes. During the 67.06 ms interval at presentation 3,180, nine attachment bindings of target 13,221 each exceeded 0.5 ms. On return to the map, a single binding of texture 123,828 took 38.65 ms at presentation 8,471. The latter frame had 16.76 ms of texture allocation and 22.97 ms of uploads. These observations do not explain every earlier hitch.

With ordinary adaptive submission, continuous map runs through presentation 4,320 measured 58.94 FPS with tracking (2,799 changes over 2,932 refreshes) and 59.63 without (2,854 over 2,898), excluding the first 1,440 presentations. GPU span averaged 12.07 and 9.67 ms. An in-process probe kept the watched reservation and rotated four policies every 120 presentations, 960 per policy. Under adaptive submission, scanning versus polling yielded 58.25 versus 58.34 FPS, 938/989 versus 936/987 display changes per refresh and 18.99 versus 19.37 ms mean window P95. Polling cut reflected binding from 4.02 to 2.39 ms and recording from 9.03 to 7.26 ms. Final fence wait rose from 5.64 to 7.36 ms. Polling with thresholds 100/400 and 100/240/400 yielded 58.04 and 58.55 FPS respectively. Keep tracking opt-in.

A continuous tracked run reached the second-course flag and four-seed map. Presentations 1,681 through 8,400 averaged 59.66 host FPS (6,627 changes over 6,759 refreshes). Frame 3,217 took 102.86 ms including 78.16 ms in binding. The last 1,800 map presentations averaged 57.85 FPS (1,735 over 1,866). Peak working set was 4,778 MiB. The earlier untracked shared-upload run reached 4,755 MiB. A copy of the tracked clear reopened the four-seed map at presentation 840 and ran through 1,800. All three files matched the clear by SHA-256.

**Feedback resource reuse (1.2.1).** A map trace at presentation 1,501 showed seven reads from one 320 by 180 feedback source between draws 561 and 575, plus two other copies. A temporary build alternated [per-source reuse](../../../peanuts-docs/reference/rendering.md#repeated-attachment-feedback-on-windows) with separate snapshots in 120-presentation windows after 1,440 warmup presentations. With 1,920 presentations per mode, separate versus reused snapshots averaged 0.29 versus 0.06 new resources per frame and 0.35 versus 0.34 ms of GPU feedback copies. Host FPS was 59.22 versus 59.58 and mean window P95 was 18.24 versus 17.83 ms. DXGI observed 1,885 changes over 1,945 refreshes versus 1,891 over 1,934. Both used adaptive submission and shared storage uploads with write tracking off.

With per-source reuse throughout a Red Yoshi clear of Piranha Plants on Parade, presentations 1,681 through 8,400 averaged 59.78 FPS (6,626 changes over 6,746 refreshes). New feedback allocations averaged 0.03 per frame versus 0.14 on the earlier shared-upload clear. Peak working set measured 4,581 versus 4,755 MiB. The longest course interval was 42.08 ms. One transition interval took 51.17 ms including 8.90 ms of texture allocation and 13.63 ms of uploads. The last 1,800 map presentations averaged 58.41 FPS (1,744 over 1,849), below 58.72 on the earlier clear. The routes and pipeline warmup differed, so the change in long frames needs replication.

A copy of this four-seed save reached the map at presentation 880 and ran through 1,800. All three files remained identical by SHA-256. Reload presentation 1,635 had a 74.22 ms guest interval including 59.10 ms of address waits.

**Array and large BC prefetch (1.2.1).** A Piranha Plants on Parade trace found three 128 by 128 ASTC arrays registered at presentation 1,235. At presentation 1,510 the foreground spent 5.70, 12.97 and 23.36 ms staging them. On the way back, a 4,096 by 4,080 BC5 texture with 13 levels and 22,371,840 source bytes registered at 7,485 and first appeared at 8,182. Resource creation took 6.82 ms and staging took 13.23 ms. Both image types were outside the mode 3 filter.

Two [mode 4](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) clears used the same two-seed save, 865 pipeline recipes and 259 texture fingerprints in independent copies. Both verified all three prepared arrays and the BC5 texture at first use. The second build also limited private descriptor heaps to the preview path. A mode 3 control on that executable reached the course through presentation 1,920.

| Entry frame with 61 uploads | Texture allocation (ms) | Uploads (ms) | Host interval (ms) |
| --- | ---: | ---: | ---: |
| Mode 4 first clear | 9.60 | 35.85 | 110.42 |
| Mode 4 second clear | 7.42 | 37.45 | 107.11 |
| Mode 3 same executable as second clear | 11.28 | 72.60 | 146.71 |

The last two runs spent about 10.85 s each over presentations 1,081 through 1,680. A faster entry frame did not establish a shorter load. At the 312-draw return frame, allocation plus upload took 1.28 and 1.23 ms, with total host intervals of 35.59 and 35.94 ms. Snapshot registration earlier in the route took 7.03 and 3.31 ms on frames lasting 27.93 and 28.76 ms. The prior mode 3 feedback clear spent 22.53 ms on allocation plus upload in the corresponding 51.17 ms interval.

Presentations 1,681 through 8,400 averaged 59.56 and 59.71 FPS (6,626/6,770 and 6,639/6,754 display changes per refresh). The last 1,800 map presentations averaged 59.42 and 58.49 FPS. Peak working sets were 4,593 and 4,772 MiB. The second clear still had a 66.04 ms frame immediately after capture 6,900, with 37.74 ms of address waits. A fresh copy of the second save reopened the four-seed map at presentation 880 and ran through 1,800. All three files matched the clear by SHA-256. Mode 4 remains opt-in.

**Open main thread scheduling experiment (Windows 1.2.1).** On the four-seed map, presentations 1,441 through 4,320 contained 20 presenter address waits of at least 4 ms totaling 237.43 ms. The wait chain attributed 54.84 ms to wake-to-return on the main thread and 2.32 ms on the presenter. Another 128.48 ms on the producer remained unclassified.

With worker sharing enabled throughout, a temporary host alternated main thread affinity every 120 presentations after 1,440 warmup frames. Two runs in opposite orders each measured 1,920 presentations per policy. Allowing processor 7 while preferring 4 gave 59.45 and 59.49 host FPS versus 59.28 and 59.20 pinned to 4. DXGI observed 3,787 changes over 3,876 refreshes versus 3,767 over 3,887. With `DM_D3D12_PASS_SIZES=1`, the busiest color pass used a 1280x720 attachment in 3,626 of 3,840 presentations versus 3,451. Among windows entirely at that size the shared policy ran slightly slower (59.63 and 59.64 versus 59.74 and 59.81). The workload varies even at a fixed camera. Keep `DM_HORIZON_MAIN_SPARE=1` experimental.

A full mode 4 run with main sharing cleared Piranha Plants on Parade and returned to the four-seed map. Presentations 1,681 through 8,400 averaged 59.58 FPS (6,628 changes over 6,768 refreshes). The final 1,800 averaged 58.67 FPS (1,741 over 1,842). Both rates were within the range of the earlier mode 4 clears. Frame 8,169 took 56.13 ms with 30.52 ms recording and 18.99 ms submission. The 61-upload entry frame still took 118.10 ms. A fresh copy of the clear reached the map at 880 and ran through 1,800 with all three save hashes unchanged. The address trace confirmed the main thread running on processor 7 with host mask 0x90.

**Rejected attachment eviction trial.** On the same map, a separate temporary host counted attempts to exceed the 64 MiB or 64 entry pool caps and evicted the oldest skipped color targets under pressure. Over 960 presentations per policy there were no such attempts with either the usual one skipped submission or two. Allowing eight skips caused 682 evictions and averaged 59.28 FPS versus 59.66 for the control. Two one-skip policies that never diverged on eviction still differed by 0.69 FPS, with 895 versus 806 full-size passes. A small difference between short runs alone cannot establish a speedup.

**Array copy recording at course entry (Windows 1.2.1).** A temporary per-upload probe on the 61-upload, 337-draw entry frame measured 12.60 ms preparing footprints and staging data and 29.94 ms recording copies, barriers and retaining buffers. BC4 and BC5 accounted for 25.19 ms of the latter. Seven BC arrays had 105 layers and eight mip levels each.

[Mode 5](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) accepted 11 pre-recorded lists on that frame in both runs. The control and second mode 5 run used the same executable, separate copies of the same two-seed save and warm libraries, and both spare processor options. All three runs used adaptive early submission.

| Entry measurement | Mode 5 first | Mode 4 control | Mode 5 repeat |
| --- | ---: | ---: | ---: |
| Foreground uploads (ms) | 8.27 | 43.36 | 8.09 |
| Total recording (ms) | 41.02 | 87.24 | 44.59 |
| Submission (ms) | 27.36 | 24.99 | 24.75 |
| Host interval (ms) | 84.42 | 124.52 | 84.43 |
| Earlier array registration interval (ms) | 52.66 | 50.33 | 68.34 |
| Presentations 1,081 through 1,800 (s) | 12.97 | 12.80 | 12.55 |

The first-use hitch shrank, while total load time varied and registration still occupied a long frame. The entry frame occurred at 1,528, 1,605 and 1,627 respectively. Mode 5 remains opt-in.

The repeat cleared Piranha Plants on Parade and returned to the four-seed map. Presentations 1,681 through 8,400 averaged 59.72 host FPS (6,648 DXGI changes over 6,752 refreshes), with median window P95 of 17.94 ms and longest interval 34.52 ms. The return frame at 8,753 took 47.71 ms. Presentations 8,761 through 10,560 averaged 58.98 FPS, including the transition. After visual confirmation of the map at 9,300, the last 1,200 averaged 59.36 FPS (1,180 over 1,213). Peak working set was 4,714 MiB. A fresh copy of the clear reached the map at 840 and ran through 1,800. All three save files matched by SHA-256. The course timings do not establish a steady-state speedup or sustained 60 Hz output.

**Direct packed vertex uploads (Windows 1.2.1).** On the four-seed map, a four-way test rotated policies every 120 presentations after 1,440 warmup frames. At 960 presentations per policy the original and direct paths averaged 0.623 and 0.367 ms per frame in signed packed vertex handling. Host rates were 58.90 and 58.02 FPS, with 10 and 25 long intervals involving over 4 ms of address waits. Changing normalization arithmetic in the other two policies only saved 0.042 and 0.027 ms respectively, so the original division remains.

A second run compared the two original-arithmetic paths in reverse pairs, 1,920 presentations each. Direct uploads reduced packed conversion from 0.601 to 0.356 ms and total vertex preparation from 1.051 to 0.812 ms. The average GPU gap between lists fell from 1.027 to 0.553 ms. Host FPS rose from 59.41 to 59.94 (1,873/1,940 versus 1,889/1,921 observed changes per refresh). The busiest color pass used 1280x720 attachments on 1,774 versus 1,920 frames. For windows entirely at that size, packed conversion fell from 0.582 to 0.356 ms, with 59.77 versus 59.94 FPS. Only the reduction in [vertex preparation](../../../peanuts-docs/reference/rendering.md#vertex-draw-bases-and-storage-buffers-in-windows-dxil) repeated across runs.

With direct uploads and mode 5, a full Red Yoshi clear averaged 59.60 FPS over presentations 1,681 through 8,400 (6,664 changes over 6,765 refreshes), with median window P95 of 17.85 ms. Packed vertex time averaged 0.112 ms versus 0.191 on the previous mode 5 clear. The entry frame took 109.34 ms including 9.37 ms of foreground uploads. Return frame 8,160 took 50.25 ms with 26.11 ms recording and 19.45 ms submission. Frame 8,393 took 48.76 ms with 39.38 ms recording, no uploads and no pipeline lookups. The two clears returned to the map at different times. Over the final 1,200 presentations the busiest color pass used 1280x720 throughout, packed vertex time averaged 0.388 ms and host FPS reached 59.95 (1,196 changes over 1,201 refreshes). The GPU span also differed between runs (9.57 versus 12.20 ms). A copy of the clear reached the map at 880 and ran through 1,800 with all three file hashes unchanged.

**Color targets registered before replay (Windows 1.2.1).** A map trace found repeated 30x30 RGBA8 allocations outside a command list. Both loads used the same copied four-seed save, warm libraries, mode 5 and both spare processor options. Over presentations 961 through 1,560, [reusing registered targets](../../../peanuts-docs/reference/rendering.md#short-lived-color-target-allocations-on-windows) reduced new color allocations from 2.66 to 0.58 per frame and raised reuses from 7.04 to 9.08. Color handling fell from 0.532 to 0.192 ms and unused pool release from 0.402 to 0.146 ms. Host FPS was 59.00 and 59.74. Mean recording time rose from 8.45 to 9.15 ms. Registration is outside recording and the deferred clears run inside it. The measurements do not explain the earlier 39.38 ms recording spike.

The mode 5 repeat cleared Piranha Plants on Parade. Presentations 1,681 through 8,400 averaged 59.77 FPS (6,652 changes over 6,747 refreshes) with median window P95 of 17.94 ms. The 61-upload entry took 93.77 ms with 288 draws. The longest course interval was 34.10 ms. Frame 8,441 on return took 53.31 ms including 33.02 ms recording. The last 1,200 map presentations averaged 59.31 FPS (1,173 over 1,214). Just three of ten windows stayed at 1280x720 throughout, versus ten on the prior run. Those three averaged 59.83 FPS, with 0.37 new color targets per presentation versus 2.37 previously. A fresh copy of the four-seed save reached the map at 880 and ran through 1,800. All three file hashes matched the clear.

A temporary host then alternated the old and new registration paths every 120 presentations in the same process. Presentations 1,441 through 5,280 had no captures and the busiest pass stayed at 1280x720. Each path ran for 1,920 presentations. New color targets per frame fell from 2.369 to 0.369, color handling from 0.380 to 0.116 ms and unused pool release from 0.302 to 0.087 ms. Recording rose from 9.276 to 9.486 ms. Host rates were 60.03 and 60.00 FPS, with DXGI observing 1,919 changes over 1,919 and 1,920 refreshes respectively. Neither path had a guest interval of 24 ms or longer. This confirms less allocation work at the same resolution without a measurable steady-state rate gain.

**Open allocation spikes.** At presentation 3,216, 14 new color and four new depth targets coincided with 12.49 and 5.91 ms of color and depth handling in a 33.19 ms interval. The busiest pass changed size within that 120-presentation window, with 69 of 120 at 1280x720. At 9,216 on the map, six new color and four new depth targets coincided with 10.94 and 6.36 ms respectively. By contrast, at 3,339 recording took 26.38 ms with no new attachments and nine texture uploads totaling 12.67 ms. The counters include reuse and can overlap bindings.

**Attachment lifetimes on Windows 1.2.1.** A temporary map host rotated the normal pool and a 192 MiB, 128-entry pool allowing 64 skipped submissions every 480 presentations. Each policy ran for 1,920 presentations after warmup. New colors fell from 0.569 to 0.125 per frame, but rates were 59.79 and 59.71 FPS. The longer retention policy still had three intervals of at least 24 ms, compared with zero in the control. At frames 2,399 and 3,474 batches of new targets followed at least 360 consecutive full-size presentations. Earlier sizes had already expired.

To hold the request sequence fixed, a temporary ARM64 test replayed color and depth requests, retirement sizes and submission boundaries captured on the four-seed map. Over frames 800 through 2,160 the normal policy reproduced all 1,721 allocation misses. The [extended pool](../../../peanuts-docs/reference/rendering.md#short-lived-color-target-allocations-on-windows) (`DM_D3D12_RETAIN_TARGETS=1`) had 261 misses on that sequence. The test used the host admission and expiration code with resource metadata only. It checked byte accounting and entry limits after each event, then drained both pools with 601 empty submissions. Peak idle allocations were 47.75 and 256 MiB respectively. This comparison measures reuse potential without timing the driver.

Two Red Yoshi clears on the same executable used independent copies of the same two-seed save and warmed libraries with adaptive submission, mode 5 and both spare options. Extended retention ran first. Each run returned to the four-seed map. A copy of the extended clear reopened at presentation 880 and ran through 1,800 with three unchanged file hashes.

| Windows measurement | Default | Extended |
| --- | ---: | ---: |
| Host FPS, 1,681 through 8,400 | 59.82 | 59.87 |
| DXGI changes / refreshes in course | 6,640 / 6,741 | 6,662 / 6,735 |
| Course color allocations per presentation | 0.739 | 0.046 |
| Longest course interval (ms) | 43.21 | 36.22 |
| Host FPS, 8,401 through 10,560 | 59.18 | 59.36 |
| DXGI changes / refreshes including return | 2,109 / 2,189 | 2,094 / 2,183 |
| Host FPS, last 1,200 on map | 59.56 | 59.91 |
| DXGI changes / refreshes on map | 1,171 / 1,208 | 1,184 / 1,202 |
| Idle attachment peak (MiB) | 54.31 | 256 |
| Working set peak (MiB) | 4,525 | 4,734 |

Across course intervals of at least 24 ms, seven in the control and zero with extended retention spent at least 10 ms on combined color and depth handling. During the return and map window the counts were ten and seven. Extended frame 8,531 still spent 21.82 ms on attachments. The busiest pass used 1280x720 for 6,562 versus 6,651 course frames and 1,040 versus 1,183 of the final 1,200. The control served 683 pipeline warmup requests versus 590. Two runs with unequal workloads cannot establish a sustained speedup. Keep extended retention opt-in given the additional memory.

**Learned ASTC bursts (Windows 1.2.1).** A temporary foreground staging trace found six 512x512 ASTC images queued at presentation 397 and resumed at 803. Three resumed again at 1,245. None remained prepared at 3,378, when nine uploads took 12.69 ms in a 31.74 ms frame. Increasing only the deferred source limits to 384 jobs and 96 MiB in a test host let all six validate at 3,354. The 38-upload entry frame still spent 46.92 ms on uploads. A second temporary build raised the medium base pixel limit to 56 Mi. Eight earlier registrations resumed on their first-use frame and missed validation. Uploads on that frame took 17.73 ms.

Three runs on the same ARM64 executable used [mode 6](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows), mode 5, then mode 6, with independent copies of the same two-seed save, 259 fingerprints, 865 pipeline recipes, adaptive submissions, extended target retention and both spare options. A control attempt that entered the first course was excluded. The entry sample starts at the 61-upload frame and spans eight presentations. Hitch totals only include intervals of at least 24 ms.

| Piranha Plants on Parade | Mode 6 | Mode 5 | Mode 6 repeat |
| --- | ---: | ---: | ---: |
| Entry validations passed / attempted | 72/72 | 40/60 | 72/72 |
| First frame with 61 uploads (ms) | 81.87 | 93.83 | 105.10 |
| Second frame with 38 uploads (ms) | 63.96 | 95.62 | 30.57 |
| Foreground upload time on second frame (ms) | 3.25 | 52.75 | 2.84 |
| Entry uploads in hitch logs (ms) | 11.08 | 92.54 | 22.58 |
| Presentations 1,081 through 1,800 (s) | 12.56 | 12.47 | 12.46 |
| Uploads in hitch logs, 1,700 through 4,299 (ms) | 0.58 | 16.08 | 1.69 |
| Host FPS, 1,681 through 4,320 | 59.80 | 59.80 | 59.82 |
| Peak working set through 74 seconds (MiB) | 4,719 | 4,557 | 4,660 |

The six earlier images validated together at 3,378 and 3,612 in mode 6. Foreground upload savings repeated, but total loading time and steady FPS barely changed. The first mode 6 run still spent 33.90 ms in address waits on the second entry frame. Keep this option disabled when memory is tight.

The first run cleared the course. Presentations 1,681 through 8,400 averaged 59.85 host FPS (6,661 DXGI changes over 6,738 refreshes). The 352-draw return frame at 8,462 took 54.00 ms, including 32.52 ms recording and 18.78 ms submission. The final 1,200 on the map averaged 60.00 host FPS with 1,184 changes over 1,200 refreshes. A fresh save copy reopened the four-seed map at 880 and ran through 1,800. The three save files matched the clear by SHA-256.

**Smaller compressed uploads on Windows 1.2.1 (current, opt-in).** The first 61-upload frame in Piranha Plants on Parade included eight 1024 by 1024 signed BC5 images registered hundreds of presentations earlier. The trace also contained 267 registered 2D BC candidates of at least 256 KiB totaling 136 MiB before entry. [Mode 7](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) learned 66 small block fingerprints over 4,320 presentations. Two independent runs started with copies of that history. All three used the same 259 ASTC fingerprints, 865 pipeline recipes, two-seed save copies and mode 6 experiment settings apart from the prefetch mode.

| Entry metric | Empty block history | Learned | Learned repeat |
| --- | ---: | ---: | ---: |
| First frame with 61 uploads (ms) | 81.27 | 79.73 | 89.74 |
| Texture allocation on that frame (ms) | 3.30 | 0.50 | 0.84 |
| Foreground upload on that frame (ms) | 7.76 | 1.88 | 2.26 |
| Validations passed / attempted over eight frames | 72/72 | 98/98 | 98/98 |
| Upload time in those frames with intervals of at least 24 ms (ms) | 12.59 | 5.10 | 5.25 |
| Presentations 1,081 through 1,800 (s) | 12.55 | 12.40 | 12.74 |
| Host FPS, 1,681 through 4,320 | 59.82 | 59.77 | 59.83 |
| DXGI changes / refreshes in that window | 2,610/2,648 | 2,622/2,650 | 2,598/2,648 |

The learned runs each used 15 additional prepared images on the first frame. Upload work fell consistently. The load window and steady display rate showed no consistent improvement. Recording and submission still took 33.98 and 30.53 ms on the first learned run and 40.79 and 27.24 ms on the repeat.

The repeat cleared the course with Red Yoshi. Presentations 1,681 through 8,400 averaged 59.87 host FPS (6,656 DXGI changes over 6,735 refreshes), with median window P95 of 17.80 ms and a 35.55 ms maximum. Peak working set was 4,784 MiB. Presentations 8,761 through 10,560 averaged 59.67 host FPS (1,764 changes over 1,810 refreshes). Another copy reopened the four-seed map at 880 and reached 1,800. All three save files matched the clear by SHA-256.

**Retiring temporary resources after the fence (Windows 1.2.1, opt-in).** A 288-draw entry frame spent 11.62 of 11.70 ms of host completion releasing temporary resources. The [worker release experiment](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) then ran enabled, disabled and enabled on one executable with the same learned inputs. Each first frame had 61 uploads and 337 draws. Fence waits grew on both worker runs. The improvement was local to the hitch and did not shorten the fixed load window consistently.

| Entry metric | Worker | Synchronous | Worker repeat |
| --- | ---: | ---: | ---: |
| First frame (ms) | 70.94 | 82.63 | 68.68 |
| Foreground temporary release (ms) | 0.01 | 12.96 | 0.01 |
| CPU fence wait (ms) | 33.08 | 28.84 | 34.87 |
| Second frame (ms) | 28.34 | 33.17 | 26.23 |
| Presentations 1,081 through 1,800 (s) | 12.45 | 12.43 | 12.40 |

The worker repeat cleared the second course. Presentations 1,681 through 8,400 averaged 59.84 host FPS with 6,667 DXGI changes over 6,739 refreshes and a median window P95 of 18.16 ms. The longest interval was 42.29 ms, including 19.51 ms in storage binding. The return at 8,450 took 51.12 ms with 34 new color targets, 27.93 ms of recording, 18.05 ms waiting on the fence and 0.41 ms releasing temporaries. Presentations 8,761 through 10,560 averaged 59.64 host FPS with 1,777 changes over 1,811 refreshes. Peak working set reached 4,891 MiB. A copied save reopened the four-seed map at 920 and reached 1,800 with all three files matching the clear by SHA-256. The two full runs show no sustained FPS gain and the worker run had longer outliers. Keep this option experimental.

**Separate presentation allocator on Windows 1.2.1 (experimental).** On the four-seed map, a 120-frame window recorded 111 waits to reuse the allocator after a deferred flip, averaging 1.94 ms across all frames. The [separate presentation allocator](../../../peanuts-docs/reference/rendering.md#windows-waits-for-the-presentation-copy-before-queuing-the-flip) was tested with adaptive submission, mode 7, extended target retention, both spare settings and synchronous temporary release. Two continuous runs measured presentations 1,441 through 3,840. Separate then shared averaged 59.74 and 59.90 host FPS, with 2,385/2,411 and 2,387/2,404 DXGI changes per refresh. Separate eliminated 1.02 ms/frame of allocator waits but CPU fence waits rose from 7.10 to 7.39 ms. Neither run had a guest interval of at least 24 ms between the captures at 1,440 and 3,800 after excluding the first post-capture interval.

Two temporary hosts then alternated the paths in groups of four 120-frame windows on the same stationary map. The first used separate, shared, shared, separate. The second reversed the order. Each measured 2,400 presentations per path after 1,440 warmup frames without captures in the measured interval. Each path drew about 649 draws per frame. The separate path had a lower mean interval in nine of ten groups in each run at logged precision.

| Map metric | Separate | Shared | Shared reversed | Separate reversed |
| --- | ---: | ---: | ---: | ---: |
| Host FPS | 60.03 | 59.72 | 59.95 | 60.02 |
| DXGI changes / refreshes | 2,398/2,400 | 2,373/2,410 | 2,391/2,401 | 2,400/2,400 |
| Mean window P95 (ms) | 17.09 | 17.83 | 17.87 | 17.36 |
| Allocator wait (ms/frame) | 0.004 | 0.939 | 1.883 | 0.006 |
| CPU fence wait (ms/frame) | 7.63 | 6.98 | 5.85 | 7.26 |
| Guest intervals at least 24 ms | 0 | 2 | 1 | 0 |

All four map runs preserved three save files by SHA-256. The crossover result supports shorter waits before recording. The continuous runs do not establish a sustained display gain. Host FPS uses rounded interval reports and can slightly exceed 60.

The separate path cleared Piranha Plants on Parade with Red Yoshi. The 352-draw return frame came at 8,159 versus 8,453 in the earlier mode 7 shared run, so the comparison ends at 8,040. Over 1,681 through 8,040, separate versus shared averaged 59.83 versus 59.86 host FPS, with 6,317/6,378 versus 6,297/6,375 DXGI changes per refresh and median window P95 of 17.68 versus 17.79 ms. Excluding intervals immediately after captures, 14 versus 18 guest intervals reached 24 ms. Mean allocator wait fell from 4.68 ms to zero while CPU fence wait rose from 4.44 to 7.70 ms. There were 17 versus 13 extra refreshes and 43 versus 63 unobserved present IDs. The display counters do not prove every frame was shown.

On the map after the clear, presentations 8,761 through 10,560 averaged 60.03 host FPS with 1,792 changes over 1,799 refreshes and median window P95 of 17.43 ms. Peak working set reached 4,904 MiB. The return frame still took 40.92 ms. A fresh copy reopened the four-seed map at 880 and reached 1,800. All three files matched the clear by SHA-256.

**Background array copies (Windows 1.2.1, experimental).** In a temporary host, submitting each of 13 recorded uploads immediately on first use still left 21.79 ms between game command lists at the 61-upload entry to Piranha Plants on Parade. Submitting just before the consuming list gave 21.67 ms. Both GPU spans were 50.11 ms. All 13 arrays had registered at presentation 1,333 and first appeared at 1,623 in the immediate run. That experiment was removed.

Three runs on a second executable used independent copies of the same two-seed save and warmed libraries with mode 7, separate presentation, worker release and both spare settings. The [background array copy](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) runs accepted all 13 completed images at first use. The control submitted the same number of recorded lists. Each entry frame had 337 draws and 66 graphics library hits.

| Entry metric | Background | Control | Background repeat |
| --- | ---: | ---: | ---: |
| First frame (ms) | 45.38 | 67.98 | 47.53 |
| GPU span (ms) | 28.70 | 49.56 | 27.89 |
| Gaps inside GPU span (ms) | 0.14 | 21.64 | 0.02 |
| CPU fence wait (ms) | 11.94 | 45.17 | 23.14 |
| Graphics library hits (ms) | 9.86 | 1.41 | 1.42 |
| Second frame (ms) | 27.62 | 27.46 | 26.61 |
| Presentations 1,081 through 1,800 (s) | 12.42 | 12.33 | 12.41 |

The first background run also had a 139.94 ms interval at 1,241, before those array registrations, with 63.11 ms in five library hits. The longest preceding interval after 1,080 was 53.37 ms in the control and 59.42 ms in the repeat. The smaller entry hitch did not shorten the full window.

The repeat cleared the course and returned to the four-seed map. Presentations 1,681 through 8,040 averaged 59.74 host FPS with 6,321 DXGI changes over 6,387 refreshes and median window P95 of 17.51 ms. The 42.17 ms guest interval at 7,725 included 22.28 ms of address waits. The 352-draw return at 8,383 took 41.10 ms. Presentations 8,761 through 10,560 averaged 60.01 host FPS with 1,788 changes over 1,799 refreshes. Peak working set was 4,845 MiB. A copy reopened the map at 880 and reached 1,800 with all three save files matching the clear by SHA-256. Keep the option experimental given the earlier outliers and lack of steady FPS gain.

**History order and pipeline registration (Windows 1.2.1, experimental).** A temporary trace of Piranha Plants on Parade found that five adjacent graphics recipes at zero-based positions 201 through 205 registered and drew at presentation 1,226. Recipe 208 registered and drew at 1,529. Registration did schedule work but did not give the worker time to finish. Preparing one recipe per presentation in advance avoided all six slow lookups. With FIFO ordering, the initial queue still held hundreds of other states and startup retained a 464.12 ms interval. Sorting only by file order moved the delay to four compute lookups. These had registered at frame one but sat at positions 747 through 750 behind the old graphics-only history. They took about 523 ms together. [Interleaving the two histories](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay) kept the four lookups under 0.2 ms combined.

The first three runs used separate executable names with identical SHA-256, independent copies of the same starting two-seed save, native library and 865 recipes. All enabled separate presentation, mode 7, worker release and background array copies. The second launch inherited the lookahead option and is counted as a repeat. The third explicitly removed it and logged zero preparations. Fresh names do not guarantee a cold driver cache.

| Measurement | Lookahead | Lookahead repeat | Registration only |
| --- | ---: | ---: | ---: |
| First 1,080 presentations (s) | 18.41 | 18.31 | 19.10 |
| Longest interval through 1,080 (ms) | 67.37 | 102.34 | 485.40 |
| Total library time in hitches through 1,080 (ms) | 3.17 | 120.84 | 1,076.37 |
| Logged slow graphics hits from 1,081 through 1,800 | 0 | 0 | 6 |
| Longest interval from 1,081 through 1,800 (ms) | 51.19 | 52.36 | 145.84 |
| Presentations 1,081 through 1,800 (s) | 12.34 | 12.47 | 12.37 |
| States scheduled by 2,160 | 865 | 865 | 727 |
| Peak working set through 36 seconds (MiB) | 4,734 | 4,735 | 4,292 |

Use `DM_D3D12_PIPELINE_LOOKAHEAD=1` only with sufficient memory. The fixed course entry window did not get consistently shorter. The hit trace logs graphics preparation plus lookup at 1 ms or more and the hitch trace counts intervals of at least 24 ms.

A fourth launch with the same graphics objects and an updated self-test cleared Piranha Plants on Parade. The first 1,080 presentations took 18.46 seconds with a 58.73 ms maximum. Presentations 1,681 through 8,040 averaged 59.71 host FPS with 6,318 DXGI changes over 6,391 refreshes and median window P95 of 17.53 ms. Excluding the first interval after each capture, 18 guest intervals reached 24 ms. The 352-draw return took 41.35 ms. Presentations 8,761 through 10,560 averaged 60.00 host FPS with 1,790 changes over 1,800 refreshes. Peak working set reached 4,779 MiB. A fresh copy reopened the four-seed map at 920 and reached 1,800 with all three files matching the clear by SHA-256. These runs show an improvement in startup hitches only.

**Positive sleep precision (Windows 1.2.1, experimental).** A wait trace entered Piranha Plants on Parade and returned early to the map at 5,348. It is excluded from clear comparisons. Among presentations 1,681 through 5,347, eight presenter address waits of at least 4 ms totaled 42.01 ms. The presenter took 2.17 ms from signal to return and the analyzer left 34.28 ms on the main thread unclassified. At 5,439 a separate 22.60 ms wait overlapped four roughly 5 ms sleeps on worker 0x102e. The trace lacked requested durations and cannot establish how much of this delay the game requested.

**Return to the map (current).** A later full clear with requested durations and persistent readback mappings reached a 35.52 ms interval at 8,570. Presenter 0x1002 waited on the main thread 0x1000, which waited on worker 0x102e. The worker requested four consecutive 5 ms sleeps. Clipping each sleep to the presenter and main thread wait intervals gives 19.845 ms of requested sleep and 0.244 ms of overrun. Presenter wake to return took 0.018 ms. This explains most of the wait in this run. The condition the worker was polling remains open. The same run observed 3,959 changes over 3,960 refreshes during the capture-free interval from 1,921 through 5,880 with one unobserved ID and no presenter address wait of 4 ms or more.

A timing probe between 1,681 and 3,600 counted 3,506 requests for 20 microseconds. Creating, arming and waiting on, and closing the timer averaged 4.45, 510.46 and 3.43 microseconds respectively. A temporary host then alternated the timer and [bounded short sleeps](../../../peanuts-docs/reference/threads.md#windows-workers-yield-repeatedly-while-advancing-through-a-batch) every 120 presentations in groups of four with opposite orders in two runs. Presentations 2,401 through 6,240 measured 1,920 presentations per policy per run at a stationary second-course camera after movement. The two cameras differed, averaging about 439 and 416 draws. There were no captures inside the measured intervals.

| Metric | Timer | Short sleep | Timer reversed | Short sleep reversed |
| --- | ---: | ---: | ---: | ---: |
| Short sleep wall time summed across threads per 120 frames (ms) | 110.41 | 6.01 | 113.15 | 6.14 |
| Process CPU per frame (ms) | 12.28 | 12.14 | 13.01 | 13.05 |
| Mean window P95 (ms) | 16.98 | 16.99 | 17.48 | 17.45 |
| Host FPS | 59.99 | 59.99 | 59.99 | 60.00 |

Every policy recorded 1,920 DXGI changes over 1,920 refreshes in each run with no guest interval of at least 24 ms. The summed sleep times include concurrent workers. There was no consistent process CPU or stationary frame rate gain.

With `DM_HORIZON_SHORT_SLEEPS=1` and wait tracing off, Red Yoshi cleared the course. Presentations 1,681 through 8,040 averaged 59.72 host FPS with 6,310 DXGI changes over 6,390 refreshes and median window P95 of 17.69 ms. Excluding intervals immediately after captures, 22 guest intervals reached 24 ms versus 18 in the previous lookahead run. At 5,942, 17 new colors and three new depth targets accompanied 19.21 and 4.64 ms of target handling in a 39.50 ms interval. The 352-draw return took 40.39 ms. Presentations 8,761 through 10,560 averaged 59.96 host FPS with 1,791 changes over 1,801 refreshes. A fresh copy reopened the four-seed map at 880 and reached 1,800. All three files matched the clear by SHA-256. Keep short sleeps off for the normal benchmark.

**Longer attachment retention on Windows (current, optional).** A temporary trace of a two-seed start through presentation 10,572 captured 319,267 requests, retirements and submission boundaries in total. A metadata simulation reproduced the 1,388 new pool-eligible 2D allocations recorded by [retention mode 1](../../../peanuts-docs/reference/rendering.md#short-lived-color-target-allocations-on-windows). At a fixed 256 MiB idle cap, extending the lifetime from 600 to 4,800 submissions gave 1,212 misses. Raising the entry limit from 160 to 320 as well gave 1,114. Raising it again to 512 gave no further reduction. With the 320-entry policy, requests following presentations 1,680 through 8,039 needed 164 new color and 186 new depth targets versus 291 and 225. These are counts for the same sequence, independent of driver timing.

An untraced pool run with `DM_D3D12_RETAIN_TARGETS=2` and short sleeps off cleared Piranha Plants on Parade with Red Yoshi. Compare the earlier mixed lookahead clear using mode 1. Both used warmed caches and separate copies of the two-seed start. From 1,681 through 8,040, host FPS went from 59.71 to 59.84 and median 120-frame P95 from 17.53 to 17.04 ms. Guest intervals of at least 24 ms excluding the interval after a capture went from 18 to 16. In the replay hitch logs with the same capture exclusion, frames with new attachments went from seven to two (52 to eight new targets). The busiest color pass was 1280x720 on 6,244 versus 6,260 frames. DXGI changes went from 6,318/6,391 refreshes to 6,296/6,377, and peak working set from 4,779 to 4,908 MiB. This single comparison does not establish a display improvement.

At presentation 8,440 the guest interval was 43.58 ms with 33 new color targets (6.75 ms handling) and 19.05 ms CPU fence wait. The GPU span was 26.61 ms including 4.91 ms of list gaps. The four-seed map averaged 59.91 host FPS with 1,783 changes over 1,803 refreshes from 8,761 through 10,560. A separate copy reopened the map at 920, reached 1,800 and matched all three save files by SHA-256. Leave mode 2 optional.

**Layered targets on Windows (current, optional).** The same trace also had 108 allocations outside the 2D simulation, in four groups of 27. A separate shape trace on startup and map entry identified two 64-cubed volumes, 24 six-layer 64x64 images with two or five mips and one 12-layer 128x128 image with eight mips per group (8.6875 MiB total). A clear with [layered reuse](../../../peanuts-docs/reference/rendering.md#short-lived-color-target-allocations-on-windows) enabled via `DM_D3D12_REUSE_LAYERED_TARGETS=1` used retention mode 2 and the same warmed two-seed start. Compare the earlier mode 2 clear. Values below are per-frame hitch counters. Color time includes reuse and can overlap recording.

| Draws | New colors off / on | Color ms off / on | CPU fence ms off / on | Host ms off / on |
| --- | ---: | ---: | ---: | ---: |
| 341 | 27 / 0 | 5.74 / 0.14 | 18.29 / 28.23 | 39.72 / 42.24 |
| 338 | 37 / 10 | 8.49 / 1.85 | 18.58 / 18.19 | 63.57 / 66.54 |
| 352 | 33 / 5 | 6.75 / 0.67 | 19.05 / 28.96 | 43.55 / 41.21 |

From 1,681 through 8,040 the new run averaged 59.83 host FPS with 6,324 changes over 6,378 refreshes, median window P95 of 17.51 ms and 13 guest intervals of at least 24 ms excluding those immediately after captures. Combined idle target peak reached 263.88 MiB. The four-seed map averaged 59.96 host FPS over 8,761 through 10,560 with 1,790 changes over 1,801 refreshes. A copy reopened at 880, reached 1,800 and matched all three files by SHA-256. Color handling improved at scene changes. End-to-end timing was mixed, so leave the option off by default.

**Array feedback on Windows (resolved redundant copies, frame pacing open).** A clock calibration probe on a four-seed reload measured 12.79 ms between the CPU submitting the first list batch and its first GPU timestamp, a 21.36 ms GPU span and another 2.48 ms until the CPU returned from the final fence. The CPU began waiting at 8.81 ms, so its 27.82 ms wait overlapped these intervals. The first interval includes queued work and any preceding uploads. The last includes query resolution and fence completion. Triple buffering left the first interval at 12.42 ms on a similar 341-draw transition. Experiments with another direct queue and DXGI latency settings did not establish better sustained pacing. None changed the production queue configuration.

The original query budget covered only the first 253 passes. With more slots, passes 263 through 324 sampled and rendered to the same 128?128 color array with 12 layers and eight mips. Four independent ARM64 reloads used warmed caches, layered reuse and separate copies of the same four-seed save. Each matched a 341-draw transition with 364 passes and 71 timed feedback operations. [Array feedback](../../../peanuts-docs/reference/rendering.md#repeated-attachment-feedback-on-windows) refreshed 47 single subresources and 14 sets of six after the first full copy of the array. Measurements include barriers. The pass totals include the copies.

| Dirty subresources tracked | Full array copies | All feedback GPU ms | Passes 263?324 GPU ms | GPU span / list gaps ms |
| ---: | ---: | ---: | ---: | ---: |
| 0 | 62 | 12.556 | 14.523 | 27.29 / 4.48 |
| 1 | 15 | 3.149 | 5.052 | 13.32 / 0.02 |
| 2 | 15 | 3.162 | 5.080 | 13.34 / 0.02 |
| 8 | 1 | 1.296 | 3.192 | 11.46 / 0.02 |

The regular build with eight tracked subresources cleared Piranha Plants on Parade and returned to the four-seed map. The same settings as the layered clear above gave the following results without per-pass probes. GPU spans include command-list gaps.

| Draws | Host ms before / after | GPU span ms before / after | CPU fence ms before / after |
| ---: | ---: | ---: | ---: |
| 341 | 42.24 / 29.39 | 21.98 / 11.33 | 28.23 / 19.87 |
| 338 | 66.54 / 45.03 | 37.51 / 26.18 | 18.19 / 9.36 |
| 352 | 41.21 / 29.74 | 21.85 / 11.72 | 28.96 / 20.02 |

Presentations 1,681 through 8,040 averaged 59.96 host FPS with 6,331 changes over 6,364 refreshes. Guest intervals of at least 24 ms excluding those immediately after captures fell from 13 to six, while median window P95 rose from 17.51 to 17.68 ms. The busiest pass was 1280?720 on 6,328 frames versus 6,298 previously. Presentations 8,761 through 10,560 averaged 59.91 host FPS with 1,784 changes over 1,803 refreshes and four non-capture hitches versus two previously. The replay at 8,770 spent 15.21 ms handling targets with eight new allocations. A separate copy matched the four-seed map at 880 and ran through 1,800 with all three hashes unchanged. These single clears support the improvement at scene transitions. They do not establish a steady-state gain.

**Placed attachments on Windows (current, optional).** A fixed request trace still needed 12 new targets together at a resolution change even with 512 MiB of idle storage and 9,600 submissions of retention. A temporary ARM64 microbenchmark used that batch of ten color and two depth descriptions. Across 80 samples per path in alternating reverse pairs after warmup, median resource creation was 1.911 ms for committed storage and 0.089 ms with one already allocated heap. Recording, submitting and waiting took 2.272 and 0.949 ms in total, including aliasing barriers and explicit clears for placement. Preparing new 16 MiB heaps synchronously during gameplay then caused individual depth allocations to take up to 14.93 ms in the course. The implementation now prepares a spare on the texture worker. Enable [placement](../../../peanuts-docs/reference/rendering.md#short-lived-color-target-allocations-on-windows) with `DM_D3D12_PLACE_TARGETS=1`. A temporary self-test trace confirmed that with default retention the two replacement layouts occupied the same range while a neighboring range stayed live.

Red Yoshi cleared the course using independent copies of the two-seed start with the array feedback changes above. The middle column was an experiment removed after the map regression. The last column used 192 placements from 26 new heaps during the course and 61 placements from 12 new heaps on the map. No eligible allocation fell back in either window. Peak working set includes the rest of the process.

| Measurement | Committed | Synchronous heap | Worker spare |
| --- | ---: | ---: | ---: |
| Host FPS, 1,681?8,040 | 59.96 | 59.97 | 60.00 |
| Median window P95 ms | 17.68 | 17.49 | 17.00 |
| Course DXGI changes / refreshes | 6,331 / 6,364 | 6,336 / 6,363 | 6,314 / 6,360 |
| Course guest intervals ?24 ms excluding captures | 6 | 9 | 5 |
| Mean color + depth handling ms per frame | 0.150 | 0.096 | 0.076 |
| Host FPS, 8,761?10,560 | 59.91 | 59.67 | 59.91 |
| Map guest intervals ?24 ms excluding captures | 4 | 17 | 2 |
| Peak working set MiB | 4,902 | 5,009 | 4,861 |

The worker run had zero extra refreshes between consecutive observed present IDs in the course, with 46 unobserved IDs. The busiest color pass was 1280?720 in 6,318 of 6,360 frames. At 3,177 nine new targets accompanied 0.71 ms of target handling, but bindings took 15.29 ms and the 21.19 ms GPU span included 9.91 ms of list gaps. The guest interval reached 27.04 ms. A separate copy reopened the four-seed map at 920, reached 1,800 and matched all three save hashes. The single clear per policy and missed display observations leave sustained display cadence open.

**Real-time launcher preset (current, optional).** In a four-seed map probe the 2048?8192 glyph atlas took a median 1.69 ms to prepare over presentations 961?1,800 without write tracking. All 840 observations crossed the 0.3 ms binding threshold. With tracking only three crossed it. In a full clear using the placed attachment settings above plus write tracking, course binding fell from 2.80 to 1.59 ms per presentation while CPU fence wait rose from 9.70 to 10.87 ms. The map reached 60.00 host FPS over 8,761?10,560. A separate copy reopened at 880 and reached 1,800 with all three files unchanged.

A second source of binding stalls was feedback creation during resolution changes. A 1023?576 depth snapshot alone took 6.23 ms in the probe. Two 1,800-presentation launches with the same host, four-seed save and warm history compared [snapshot retention](../../../peanuts-docs/reference/rendering.md#repeated-attachment-feedback-on-windows) off and on. New snapshots fell from 194 to 19 and total creation time from 151.45 to 24.16 ms. The second run recovered 113 snapshots and reached 34.62 MiB idle. Request counts varied with dynamic resolution.

The launcher preset adds snapshot retention to the write-tracking configuration. It reached the parade seed about 300 presentations later, so the transition window includes both returns and the last 1,200 presentations isolate the stable map. These are single Red Yoshi clears with separate copies of the same starting save and warmed history.

| Measurement | Tracking only, no idle snapshots | Launcher preset |
| --- | ---: | ---: |
| Host FPS, 1,681?8,040 | 60.00 | 60.00 |
| Course median window P95 ms | 17.49 | 17.51 |
| Course changes / refreshes | 6,343 / 6,360 | 6,340 / 6,360 |
| Course guest intervals ?24 ms excluding captures | 3 | 3 |
| Host FPS, 8,041?9,360 | 59.50 | 59.37 |
| Host FPS, 9,361?10,560 | 59.99 | 60.00 |
| Stable map changes / refreshes | 1,196 / 1,200 | 1,195 / 1,200 |

The preset recovered 59 snapshots with no new creations in the course window. At presentation 8,860 a 33.19 ms guest interval included 13.99 ms of depth target handling, with no new feedback snapshots. The enclosing window reported one committed fallback. Neither a 60 Hz host average nor the snapshot savings establish uninterrupted display cadence. A copy reopened the four-seed map at 880 and reached 1,800 with three unchanged SHA-256 hashes.

**Early registration and heap initialization (current, experimental).** A temporary counter around each new attachment identified three 1920x1080 color resources registered before recording in the same frame. Each needed 8.0625 MiB, over the original placement limit. The real-time preset uses [placement mode 2](../../../peanuts-docs/reference/rendering.md#short-lived-color-target-allocations-on-windows). Set `DM_D3D12_PLACE_TARGETS=1` to restore the smaller heaps. Here are three warm clears from separate copies of the same two-seed save. The middle run kept heap zeroing for comparison. All three explicitly cleared each placement before use.

| Measurement | Mode 1 | Larger heaps with zeroing | Mode 2 |
| --- | ---: | ---: | ---: |
| Three full-HD allocations together, ms | 22.78 | 0.15 | 0.18 |
| Median worker heap creation, ms | 12.90 | 12.23 | 9.09 |
| Eligible allocations without a spare | 3 | 0 | 1 |
| Course host FPS, 1,681 through 8,040 | 60.00 | 59.98 | 59.99 |
| Course median window P95, ms | 17.73 | 16.97 | 16.97 |
| Course DXGI changes / refreshes | 6,335 / 6,360 | 6,311 / 6,362 | 6,315 / 6,360 |
| Course guest intervals at least 24 ms excluding captures | 1 | 6 | 1 |
| Transition intervals at least 24 ms excluding captures, 8,041 through 9,360 | 9 | 14 | 4 |
| Peak working set, MiB | 4,831 | 5,078 | 4,979 |

The mode 2 fallback was at presentation 1. The middle run had five slow frames between 1,715 and 1,758 during worker heap creation. The course needed 248, 164 and 83 new targets respectively, so the runs do not isolate the effect of skipping heap zeroing. Mode 2 had 45 unobserved IDs and zero extra refreshes between consecutive observed IDs in the course.

**Texture staging at the flagpole and worker timing (Windows 1.2.1).** In six of eleven warm clears the second registration of a 4096x4080 texture coincided with a guest interval of at least 24 ms. Registration holds the graphics lock. In an ARM64 memory benchmark with 28 measured samples per method, allocating, copying and releasing a 24 MiB vector took a median 4.87 ms versus 1.56 ms copying into existing storage. In a complete build the registration at 7,766 took 5.42 ms within a 25.55 ms guest interval. With [snapshot reuse](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows), registration at 7,798 reused all 22,371,840 bytes in 1.34 ms and first use validated at 8,511. That registration had no 24 ms hitch.

The first worker scheduling experiment started heap creation just before releasing idle resources. At 1,743 recording took 4.60 ms but submission took 33.95 ms with only 0.01 ms in the fence wait. Idle resource release averaged 4.51 ms in the 120 presentations ending at 1,800 versus 1.34 ms with immediate refills. This experiment was removed. Both runs cleared the course and independently reloaded the four-seed map through 1,800 with all three save hashes unchanged.

The current preset requests the refill after overlapping pool releases. All three builds used the same warm starting caches, separate copies of the same save and Red Yoshi. Counts below exclude intervals immediately following screenshots.

| Measurement | Immediate refill | Before pool release | After pool release |
| --- | ---: | ---: | ---: |
| Course host FPS, 1,681 through 8,040 | 59.99 | 59.96 | 60.00 |
| Course median window P95, ms | 17.05 | 17.74 | 17.00 |
| Course DXGI changes / refreshes | 6,317 / 6,361 | 6,336 / 6,364 | 6,317 / 6,360 |
| Guest intervals at least 24 ms, 1,681 through 1,920 | 4 | 10 | 0 |
| Guest intervals at least 24 ms, 1,921 through 8,040 | 3 | 1 | 1 |
| Transition host FPS, 8,041 through 9,360 | 59.90 | 59.41 | 59.59 |
| Transition intervals at least 24 ms | 4 | 7 | 6 |
| Peak working set, MiB | 4,948 | 5,275 | 4,447 |

In the last run the busiest pass was 1280x720 on 6,356 course frames. DXGI had 43 unobserved IDs and zero extra refreshes between consecutive observed IDs. The 26.52 ms frame at 7,808 had 1.29 ms of registration and 9.62 ms of host completion. The snapshot validated at 8,527. The transition still had nine extra refreshes. The final 1,200 map frames averaged 60.00 host FPS with 1,196 observed changes. The reload reached the four-seed map at 880 and ran through 1,800 with all three save hashes unchanged. These single clears leave transition variance, post-fence time and sustained display cadence open.

**Persistent readback mappings (Windows 1.2.1, current).** Two instrumented warm clears measured host completion in eight parts after the game submission fence. Across 10,560 presentations, [keeping readback resources mapped](../../../peanuts-docs/reference/rendering.md#repeated-shader-storage-and-timestamp-readback-on-windows) reduced shader storage publication intervals of at least 0.5 ms from 11 (maximum 13.76 ms) to zero. Timestamp publication still had ten such intervals (maximum 6.47 ms), down from 14 (maximum 19.24 ms). Mean host completion in the 53 course windows ending at 8,040 fell from 0.141 to 0.073 ms per frame.

The return texture was registered at 7,802 and 7,507 respectively. Counting from that event through the next 1,200 presentations including registration, guest intervals of at least 24 ms excluding captures fell from nine to six. The preceding 5,400 presentations had zero and two such intervals. The registration frames themselves took 25.85 and 33.04 ms with only 0.21 and 0.17 ms of host completion. These measurements establish lower readback cost but leave the registration hitch open.

A full build without the temporary probes used fewer screenshots. Presentations 1,921 through 5,880 ran without captures. Over these 66 seconds the host averaged 60.00 FPS and DXGI reported 3,960 changes over 3,960 refreshes with zero gaps, extra refreshes or failed polls. Median window P95 was 16.97 ms. All 6,360 busiest passes from 1,681 through 8,040 were 1280x720, averaging 60.00 host FPS with 6,349 observed changes and 11 unobserved IDs. Mean host completion was 0.072 ms. The different capture schedule prevents attributing the display improvement to mapping alone.

The 1,320 presentations through 9,360 averaged 59.85 host FPS with 1,313 changes over 1,323 refreshes. Four non-capture guest intervals reached 24 ms. The slowest at 8,556 took 32.39 ms including 17.23 ms of address waits. The last 1,200 map presentations had 1,200 changes over 1,200 refreshes. A separate copy reloaded the four-seed map at 880 and ran through 1,800 with all three save hashes unchanged. This warm clear establishes a continuous 60 Hz sample on this route. Transition stalls and repeatability elsewhere remain open.

**Background copies of 2D textures (Windows 1.2.1, experimental).** Two warm clears used temporary GPU timestamp pairs around foreground image uploads and sampled queue clock calibration after the fence. The array-only preset and [optional 2D copy mode](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) each staged 528 registrations. The latter consumed 322 completed 2D copies. No sampled job failed validation in these runs. The byte totals use guest layout sizes for copies on the game list.

| Measurement | Array copies | Array and 2D copies |
| --- | ---: | ---: |
| Course entry frame with 61 uploads | 1,544 | 1,494 |
| Foreground copy size, MiB | 40.09 | 0.51 |
| GPU time between foreground copy markers, ms | 6.125 | 0.082 |
| Entry interval, ms | 31.48 | 30.35 |
| Time for presentations 1,081 through 1,800, s | 12.205 | 12.413 |
| Frame sampling the large return texture | 8,468 | 8,484 |
| Foreground copy size, bytes | 23,074,304 | 1,024 |
| GPU time between foreground copy markers, ms | 1.018 | 0.007 |
| Return interval, ms | 27.37 | 26.17 |
| DXGI changes / refreshes, 8,041 through 9,360 | 1,292 / 1,327 | 1,293 / 1,321 |

The first GPU timestamp in the large return frame followed the CPU submission start by 12.14 and 11.52 ms, respectively. These gaps include any preceding queue work. A separate experiment with the original array policy moved only presentation to another direct queue. The game queue waited on the copy fence before reusing resources. This still left an 11.66 ms gap and a 27.37 ms return interval, with 16 non-capture guest intervals of at least 24 ms during presentations 1,681 through 8,040. That queue experiment was discarded. These results did not establish an overall loading improvement for unrestricted 2D copies. The later medium ASTC test below limits which images use that queue.

**Scram, Skedaddlers! on Windows 1.2.1 (current).** From a copy of the four-seed save, Red Yoshi entered the next course from the map. The first 522-draw frame took 398.90 ms, with 13 new graphics states taking 208.55 ms and 92 texture uploads taking 104.46 ms. A restart with the resulting library took 121.57 ms on that frame with zero new states. The first run past the checkpoint into the Wonder effect then encountered 49 new states costing 2,226.79 ms within non-capture hitches during presentations 1,921 through 6,240. Replaying with the movement history reduced that to one new state costing 110.26 ms. The automated input is wall-clock based and the exact path varies.

Temporary upload probes found one 128x128, 105-layer, eight-mip ASTC array registered 298 presentations before the first draw. Preparing and recording it on that draw took 35.62 and 1.35 ms. A budget probe measured a 26.68 MiB request with 8.75 MiB left in the 128 MiB pool. Before first use the worker had released 35.76 MiB still counted as pending. With [staging space returned after private copies](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows), the array resumed at 1,581 and was ready at 1,853. The following frame still decoded eight 512x512 textures in the foreground. Accounting for the released medium staging allocations in 2D copy mode let 17 completed 2D copies reach that frame in another run.

The next three full runs used independent copies of the first movement run's cache files and four-seed save. The entry pair had 522 and 416 draws. The first frame sampled 92 uploads including any completed on the worker. Playback measurements cover presentations 1,921 through 6,240, excluding capture-adjacent intervals only from the hitch counts. Memory is the process peak across the run.

| Measurement | Original array policy | Array staging credit | Credit and 2D copies |
| --- | ---: | ---: | ---: |
| First guest interval, ms | 130.30 | 73.15 | 47.22 |
| Foreground upload time, ms | 67.39 | 26.54 | 6.82 |
| Completed worker copies at first use | 11 | 12 | 79 |
| Next guest interval, ms | 55.76 | 48.41 | 23.64 |
| Host FPS during play | 59.90 | 59.94 | 59.95 |
| DXGI changes / refreshes | 4,303 / 4,327 | 4,291 / 4,324 | 4,285 / 4,324 |
| Guest intervals at least 24 ms | 3 | 11 | 10 |
| Guest intervals above 50 ms | 1 | 0 | 0 |
| Peak working set, MiB | 4,785 | 5,652 | 4,949 |

The two credit runs had no new graphics states in the measured hitches. Slow frames clustered near entry in the array-only run and near the Wonder effect with 2D copies. At 5,328 the latter had a 33.67 ms guest interval with 18.11 ms of address waits and zero texture uploads. These measurements establish lower foreground entry cost. The increased hitch counts, different routes and variable working sets leave steady pacing and memory effects open.

**Medium ASTC staging pressure (current, Windows 1.2.1).** Temporary upload probes on Scram, Skedaddlers! showed five 512x512 ASTC textures with ten levels queued at frame 1,484. By frame 2,400 the deferred queue had reached serial 16,576. The draw needed serials 16,622 through 16,626 and spent 16.71 ms on uploads. The upload counter includes prepared textures, so the probe identified foreground decodes separately. Copying only resumed images on the private queue removed the eight foreground 512x512 base-level decodes during movement but still left 15 failed prefetch validations near entry.

The real-time preset now uses [medium ASTC staging pressure relief](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows). Two runs of the same executable started with copies of the same four-seed save and 943-state cache. Both matched the map at 920 and began movement after matching frame 2,040. The new mode ran first. Neither run captured frames during loading. Entry is the 522-draw frame sampling 92 uploads.

| Third-course measurement | Array copies | Medium pressure relief |
| --- | ---: | ---: |
| Entry frame | 1,856 | 1,865 |
| Entry guest interval, ms | 75.78 | 54.31 |
| Entry foreground upload time, ms | 28.20 | 12.08 |
| Next two guest intervals, ms | 49.40 and 29.58 | Both below 24 |
| Failed prefetch validations, frames 1,400 to 1,899 | 15 | 0 |
| Host FPS, frames 1,441 through 2,040 | 57.79 | 58.45 |
| Guest intervals at least 24 ms during that window | 22 | 24 |
| DXGI changes / refreshes during that window | 567 / 623 | 574 / 616 |
| Peak working set over 3,360 frames, MiB | 5,466 | 5,499 |

The improvement is concentrated in texture bursts. The new mode still recorded 42.19 and 56.68 ms of address waits in frames 1,491 and 1,597. Both runs recorded 1,076 changes in 1,081 refreshes during presentations 2,041 through 3,120. A longer run with the same initial cache reached the Wonder effect. Presentations 1,921 through 6,240 averaged 59.99 host FPS with 4,312 observed changes over 4,320 refreshes and eight unobserved IDs. After excluding intervals immediately after captures, one guest interval reached 24 ms (24.04 ms at frame 5,046). This is warm-cache coverage. The first-visit pipeline stalls below remain open.

The same preset cleared Piranha Plants on Parade and reloaded the four-seed map with identical SHA-256 hashes for all three save files. The capture-free window from 1,921 through 5,880 recorded 3,960 changes over 3,960 refreshes. The longer 1,681 through 8,400 window averaged 59.99 host FPS with one 31.03 ms interval, including 15.96 ms of address wait. The map return window from 8,761 through 10,560 averaged 59.76 host FPS with five intervals of at least 24 ms, up from one in the earlier array-only run. The three longest had no uploads or pipeline builds. The exact transition timing varies between runs.

**Map return alignment (current).** The first 352-draw, four-upload hitch in the search range 8,400 through 8,800 was at 8,455 in the array-only run and 8,725 in the medium pressure run. The earlier fixed window starting at 8,761 therefore omitted different parts of the transition. With [event alignment](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows) (`--first 8400 --last 8800 --event 352 4 420`), the two runs had five and eight guest intervals of at least 24 ms without capture exclusions. Both recorded 1,439 observed changes over 1,440 refreshes and no long intervals from 9,121 through 10,560. This pair alone does not attribute the transition difference to staging.

**Retiring unused ASTC results (experimental).** In a warm Scram, Skedaddlers! probe, registering textures took 130.20 ms across frames 1,400 through 1,899. Allocating and copying 305 snapshots took 2.48 and 36.70 ms. Dropping 80 completed jobs during eviction took 69.61 ms. A separate probe with [worker retirement](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) handed off 74 jobs, reducing total registration time to 88.08 ms. The graphics lock wait for registration increased from 64.74 to 112.14 ms. These are sums across calls, not individual frame intervals.

Four runs of a single complete build used independent copies of the four-seed save and 943-state cache. They matched the map and course at 920 and 2,040. Queued times sum the registration log ticks for frames 1,400 through 1,899. Host and guest measurements cover the capture-free window 1,441 through 2,040. Peak memory covers 2,400 presentations.

| Run order | Queued jobs | Queued time, ms | Host FPS | Guest intervals at least 24 ms | Entry with 92 uploads, ms | Peak working set, MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Enabled A | 307 | 69.77 | 58.44 | 21 | 54.41 | 4,537 |
| Disabled A | 300 | 112.39 | 58.45 | 23 | 48.76 | 4,500 |
| Disabled B | 300 | 117.01 | 58.45 | 19 | 59.05 | 4,504 |
| Enabled B | 302 | 51.11 | 58.53 | 20 | 52.41 | 4,506 |

All four runs had zero failed prefetch validations. The lower registration cost did not consistently improve frame pacing, so worker retirement stays outside the real-time preset.

With worker retirement enabled, a three-seed run reached the map transition at 5,404. Six of the eight long intervals in the usual 1,921 through 5,880 window belonged to the transition. Waiting for a closer course image match before sending movement input reached the parade and the four-seed map. That run recorded 3,960 observed changes over 3,960 refreshes without a 24 ms guest interval in the same window. Its 420-frame return window starting at 8,430 had six long intervals. The 540-draw frame at 8,519 included a 22.27 ms address wait, similar to 22.31 and 21.94 ms for the earlier two policies. A later 48.38 ms interval at 8,896 had no uploads or pipeline builds. Both runs reloaded from separate save copies with three unchanged file hashes per run.

**First-visit pipeline stalls (current, Windows 1.2.1).** On the first run through Scram, Skedaddlers!, the shader pairs for two consecutive groups of new pipelines had registered in frame 1. Over 3,800 pairs were already registered by frame 1,200. The missing input was the exact draw state. One background worker still left waits of 189.63 and 263.27 ms on the two library hit paths in a diagnostic run.

With [submission scanning](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay), compare the two groups of seven states by their ordered signatures in history. Each run used a separately named copy of the same ARM64 build, the same four-seed save and independent copies of the same 883-state history and native library. Each group started with a live miss. Six other states per group were queued on each enabled run.

| Guest interval or window | Disabled | Enabled A | Enabled B |
| --- | ---: | ---: | ---: |
| First signature `d36bc5eafcdbe0f7`, ms | 253.92 | 181.20 | 146.37 |
| First signature `74728a3c5c5e1338`, ms | 337.63 | 171.72 | 140.45 |
| Combined time, ms | 591.55 | 352.92 | 286.82 |
| Host FPS, presentations 1,921 through 3,000 | 56.45 | 57.76 | 58.11 |
| Guest intervals above 50 ms in that window, excluding captures | 9 | 9 | 9 |

The enabled runs encountered the two groups in reverse order. The wall-clock jump sequence diverged later, so the 4,320-presentation averages cannot isolate the gain. The matched groups still exceed a 16.67 ms budget and the number of long intervals in the early window stayed the same. Repeating the same executable can benefit from driver caching even with a fresh copy of the original library.

With the disabled run's completed 943-state library copied into an enabled run, the game reached the Wonder effect. Presentations 1,921 through 6,240 averaged 59.95 host FPS with 4,305 observed changes over 4,323 refreshes, 15 unobserved present IDs and three extra refreshes between consecutive IDs. The longest run of complete 120/120 windows was 2,880 presentations. Seven guest intervals reached 24 ms after excluding captures. None exceeded 50 ms. At frame 2,333, 15 uploads cost 19.39 ms within a 44.34 ms interval. At frame 2,469 the CPU waited 35.75 ms on a fence within a 46.01 ms interval despite an 8.20 ms measured GPU span. Neither frame built a new pipeline. The source of the excess wait remains open.

With scanning enabled, Piranha Plants on Parade cleared and returned to the four-seed map. Presentations 1,921 through 5,880 had no screenshots, 3,960 observed changes over 3,960 refreshes and no guest intervals of 24 ms or longer. The longer window from 1,681 through 8,400 averaged 60.00 host FPS with 11 unobserved IDs. All three save files matched by SHA-256 after reloading a copy.

**Restoring local history (Windows 1.2.1, current).** A fresh test executable with no native library or pipeline history encountered 277 logged graphics pipeline misses through presentation 3,120. The run used the same texture histories and a separate copy of the same four-seed save as the recovery runs. Every one of the 411 signatures it recorded was already in the local 943-state history from the longer third-course run. With only this history, a new executable consumed 420 worker rebuilds by 3,360. With the matching native library as well, the third run reached the Wonder effect, used 586 warmed states by 6,240 and logged no pipeline misses. Driver caches may also affect cold runs.

| Prior local pipeline data | Host FPS through 3,120 | Logged misses through 3,120 | Host FPS from 2,041 through 3,120 |
| --- | ---: | ---: | ---: |
| None | 52.58 | 277 | 54.55 |
| History only | 58.98 | 1 | 59.94 |
| History and native library | 59.39 | 0 | 60.00 |

These runs used the earlier scan limited to existing attachments. All matched the course at presentation 2,040. The third run averaged 59.97 host FPS from 2,041 through 6,240, with 4,196 observed changes over 4,202 refreshes. The only non-capture guest interval of at least 24 ms lasted 27.30 ms. History helps on covered paths. A new scene can still require new states.

**Cold attachment scans (current).** An empty-cache probe skipped 267 of 337 draws at the title and 446 of 555 draws at map entry because the old scan required existing render targets. The recorded NVN target snapshots already contained the attachment descriptions. [Scanning the descriptions](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay) let the worker queue reach the old 32-state limit at all three bursts. The 522-draw course entry still compiled 36 states on the foreground thread and took 1,004.62 ms with that limit.

Each column below used empty native and history files or absent files, matching texture histories and copies of the same save. The two larger scans allowed up to 96 states per batch. The complete build waited longer on the map before moving to keep the input sequence clear of the map transition. A separate complete-build run entered the second course instead and is excluded from this comparison. Its title and map hitches were 162.96 and 771.09 ms.

| Measurement | Existing targets only | Snapshot probe | Complete build |
| --- | ---: | ---: | ---: |
| 337-draw title hitch, ms | 438.11 | 167.58 | 158.32 |
| 555-draw map hitch, ms | 2,056.94 | 764.91 | 787.82 |
| 522-draw course entry hitch, ms | 1,316.92 | 599.14 | 571.53 |
| Foreground builds on these frames | 36 / 63 / 68 | 1 / 4 / 1 | 1 / 4 / 1 |
| Host FPS through 3,120 | 52.58 | 54.49 | 54.67 |
| Guest intervals at least 24 ms excluding captures through 3,120 | 103 | 112 | 103 |
| Peak working set over 3,360 frames, MiB | 5,102 | 5,133 | 4,968 |

The complete build still spent 1,725 ms in logged slow pipeline hits through presentation 3,120. Parallel builds reduce the largest stalls but still have to finish before their draws. Third-course movement from 2,041 through 3,120 averaged 54.60 host FPS with empty starting caches versus 54.55 with the old scan.

Using copies of the local 104,904-byte native library and 943-state history with the complete build gave 59.39 host FPS through 3,120 and 60.00 over 2,041 through 3,120. The run reached the Wonder effect. The full movement window from 2,041 through 6,240 averaged 59.96 host FPS, with 4,178 observed changes over 4,203 refreshes, 22 unobserved IDs and three extra refreshes between consecutive IDs. Two non-capture guest intervals reached 24.64 ms. The run served 605 warmed requests without a logged graphics pipeline miss. These caches came from local gameplay on the same device. The test used separate save and cache copies and did not exercise new courses beyond this history.

**First compute use on Windows ARM64 (current).** The first frame registered 108 compute programs with 28 distinct names. On this device the first map dispatches spent over half a second compiling four states on the replay thread. With [compute prefetch](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay), registration queued 28 states with an empty history. Four runs used the same build in separate executable copies, fresh native pipeline caches and histories, matching texture histories and separate copies of the same save. The map anchor had 555 draws and 93 uploads. Times below are in milliseconds.

| Prefetch in run order | Four compute lookups | Map anchor | Next frame | Host FPS through 1,200 |
| --- | ---: | ---: | ---: | ---: |
| On | 0.249 | 556.24 | 76.78 | 54.97 |
| Off | 550.27 | 778.40 | 181.69 | 54.62 |
| Off | 551.84 | 783.93 | 180.42 | 54.80 |
| On | 0.244 | 513.98 | 75.13 | 55.94 |

The first pair entered the third course at presentation 2,040. Through 3,120 the enabled run averaged 54.77 host FPS versus 54.27 disabled. Non-capture guest intervals of at least 24 ms numbered 112 versus 109. Movement from 2,041 through 3,120 averaged 54.18 versus 53.46 FPS. Graphics compilation overlaps compute work. The first enabled map anchor still spent 459.44 ms on pipeline library hits while the graphics jobs finished. These cold runs do not establish smooth 60 Hz play.

**Third-course warm replays (current).** With the same 943-state starting history, the history-only and speculative builds both cleared the third course and returned to the map in separate 11,520-presentation runs. From 2,041 through 7,920 they averaged 59.98 and 59.97 host FPS respectively. Both encountered the same missing graphics state near the flagpole. The first built it in 26.88 ms and waited 22.80 ms for the next graphics state. The second took 32.56 and 21.77 ms. Both learned these two states. The second also queued 16 speculative compute programs despite having compute history. Non-capture guest intervals of at least 24 ms from 5,881 through 9,000 increased from 7 to 25. Run paths and the timing of the return to the map differed. This comparison cannot isolate a cause.

Using copies of the resulting 945-state history and native library, a replay triggered the Wonder effect, cleared the course and returned to the map. From 2,041 through 9,360 it averaged 59.91 host FPS with no graphics miss and nine non-capture guest intervals of at least 24 ms, the longest 38.26 ms. The final policy suppresses speculative compute compilation when compute history is present. It still queued 28 states on an empty history. A cold repeat took 521.77 and 75.90 ms on the two map frames with 0.242 ms across the four compute lookups. A separate reload of a third-course clear reached the world map through presentation 1,800 with no speculative compute work. All three save files matched their prior SHA-256 hashes.

**Final compute policy and third-course coverage (current).** Another route with 945 records encountered three foreground graphics builds of 101.77, 53.97 and 51.81 ms and added four graphics states in total. The automated input then kept jumping on the same slope, so its average does not measure course completion. A replay with varied jump durations and a copy of the resulting 949-state cache triggered the Wonder effect, reached the flagpole and returned to the map. It prepared the two flagpole states at presentations 538 and 539 and logged no graphics miss or speculative compute work. Different movement prevents attributing the entire difference to cache coverage.

| Host presentations | Mean host FPS | Observed DXGI changes / refreshes | Non-capture guest intervals at least 24 ms | Longest such interval |
| --- | ---: | ---: | ---: | ---: |
| 2,041 to 6,960, course through the goal | 59.95 | 4,907 / 4,924 | 12 | 32.95 ms |
| 2,041 to 9,360, including map return | 59.91 | 7,286 / 7,331 | 18 | 36.85 ms |
| 1 to 9,360, including startup | 59.74 | 9,107 / 9,398 | 55 | 64.14 ms |

The course interval had four extra refreshes between consecutive IDs and 13 unobserved IDs. The average does not guarantee one new image per refresh. The remaining intervals during the effect and return to the map need separate timing analysis.

**Live depth storage on Windows (resolved).** A diagnostic run on the third course recorded 209 new 1280x720 depth allocations with the same guest address, physical format and single mip. Each used 3,735,552 bytes and retired 213 presentations after its first bind. [Sharing the backing](../../../peanuts-docs/reference/rendering.md#live-depth-storage-aliases-on-windows) addresses the live allocations before the idle pool can recover them.

A pair of world-map reloads used separate copies of the same three save files and the same 949-state cache. Both matched the map at presentation 880 and retained all three SHA-256 hashes through 2,640. The new run joined 7,140 live aliases. Placed allocations fell from 459 to 435, new heaps from 28 to 26 and peak working set from 3,574 to 3,525 MiB. From 1,201 through 2,640 both observed 1,432 DXGI changes over 1,440 refreshes with no extra refreshes between consecutive IDs and no non-capture guest interval of at least 24 ms.

The first ordinary third-course clear with shared storage recorded 25,998 joins, 745 placements, 33 new heaps, zero pressure evictions and a peak working set of 4,564 MiB through presentation 9,360. The instrumented trace before sharing used 1,018 placements, 74 new heaps and 295 evictions and peaked at 5,391 MiB. Both reached the goal but their timings and input paths differed. From 2,041 through 7,920 the shared run averaged 59.998 host FPS with 5,873 observed changes over 5,880 refreshes and no non-capture guest intervals of at least 24 ms. Through 9,360 including map return this fell to 59.87 FPS with seven such intervals. The longest, 38.00 ms at 8,365, included 22.26 ms in guest address waits. The whole run including startup averaged 59.69 FPS.

A second ordinary clear again averaged 59.998 FPS from 2,041 through 7,920 with 5,879 observed changes over 5,880 refreshes and zero non-capture intervals of at least 24 ms. It peaked at 4,486 MiB. The run through map return from 2,041 to 9,360 averaged 59.96 FPS with six such intervals.

Two runs starting with the same 949-state cache and separate copies of the same save both triggered the Wonder effect, reached the goal by 6,960 and returned to the map. Jump timing differed, so these samples do not isolate the change in frame pacing. Both had zero logged graphics misses.

| Measurement | Separate depth resources | Shared depth storage |
| --- | ---: | ---: |
| Host FPS from 2,041 through 6,960 | 59.95 | 59.98 |
| Non-capture intervals at least 24 ms in this window | 12 | 2 |
| Observed changes / refreshes in this window | 4,907 / 4,924 | 4,912 / 4,921 |
| Host FPS from 2,041 through 9,360 | 59.91 | 59.91 |
| Non-capture intervals at least 24 ms through map return from 2,041 | 18 | 6 |
| Whole-run FPS through 9,360 | 59.74 | 59.71 |
| Placed attachments / new heaps through 9,360 | 1,081 / 71 | 745 / 32 |
| Pressure evictions | 430 | 205 |
| Peak working set in MiB | 5,286 | 4,551 |

The shared run still spent 6.02 ms on storage within 11.17 ms of binding at presentation 5,218. At 6,929 the 32.99 ms interval included 14.75 ms in guest address waits. The effect and map return remain open for pacing work. A separate copy of this clear reopened the map at presentation 920 and ran through 1,800 with all three save files unchanged by SHA-256.

**Small shader storage capacity reuse (Windows, current).** An ARM64 probe separated destination creation, copy staging and mapped readback creation. At presentation 1,939 they took 2.32, 0.13 and 0.84 ms respectively for 42 uploads including 38 new destinations and 12 new readbacks. Through 9,360 the probe recorded 382,797 small uploads, 7,157 destination creations and 4,620 readback creations. The probe missed the Wonder effect.

Four 2,640-presentation map reloads used the same executable, separate save and cache copies, and [capacity reuse and shared readback](../../../peanuts-docs/reference/rendering.md#small-shader-storage-uploads-on-windows) in the order below. All matched the world map at 920 and kept all three save hashes. Upload and binding costs are means for presentations 841 through 960. Bindings include uploads. Remaining metrics span the entire run.

| Storage policy | New buffers / readbacks | Upload ms | Binding ms | Host FPS | Extra refreshes between consecutive IDs | Peak working set MiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Exact | 3,117 / 2,030 | 1.41 | 4.39 | 59.52 | 20 | 3,570 |
| Pooled | 74 / 1 | 0.18 | 2.19 | 59.90 | 6 | 3,382 |
| Pooled | 74 / 1 | 0.17 | 2.15 | 59.90 | 6 | 3,382 |
| Exact | 3,189 / 2,080 | 1.36 | 4.24 | 59.79 | 10 | 3,499 |

From 1,201 through 2,640 all four runs averaged within 0.02 FPS of 60 with no non-capture guest intervals of at least 24 ms. The main gain was during map entry.

A third-course replay with the 949-state cache triggered the Wonder effect and returned to the map. It created 153 destination buffers and one readback, with 535,075 reuses and no logged graphics misses. The first dispatch of compute program `fc504b914a8f9f0e` was below the 23 ms guest logging threshold at presentation 4,954. In the prior shared-depth run the corresponding interval was 24.90 ms. Both replays reached the goal by 6,960 but the route timing differed. The pooled run averaged 59.98 FPS from 2,041 through 6,960 with four non-capture intervals of at least 24 ms versus two previously. Through map return from 2,041 to 9,360 it averaged 59.96 FPS with 7,297 observed changes over 7,324 refreshes, four extra refreshes between consecutive IDs, 23 unobserved IDs and seven such intervals. The full run including startup averaged 59.85 FPS and peaked at 4,488 MiB. A separate copy of its clear reopened the map at 920 and matched all three save hashes through 1,800. The effect and transition still have occasional long frames.

**Transition waits on Windows 1.2.1 (open).** In a warm third-course clear, presentation 9,077 took 35.96 ms. The presenter waited 22.15 ms on addresses. Its signal chain through the main thread led to a worker spending 19.85 ms in requested sleeps plus 1.21 ms of overrun. An independent main-thread trace at map and course entry found 15 and 20 ms requested within 37.32 and 34.14 ms intervals. On this build two main-thread audio polling paths call `nn::os::SleepThread` for one two-hundredth of a second while checking a completion bit or a completed count. The worker call site on return is unconfirmed. Keep the requested durations intact.

**Retired BC5 image at the flagpole (Windows 1.2.1, experimental).** Three warm third-course clears recorded 32.95, 32.99 and 29.84 ms at the second registration of a 4096x4080 BC5 image. Another clear without retention stayed below 23 ms there. With [retired BC reuse](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows), both clears matched all 22,371,840 bytes and sampled the retained image 714 and 719 presentations later. Registration took 1.62 and 6.08 ms within 23.82 and 36.05 ms intervals. The latter included 23.40 ms of command recording. First sample took place in 23.74 and 23.49 ms intervals. This eliminates a second upload but has no consistent pacing gain yet. Leave retention off by default.

Starting at presentation 2,041, these clears averaged 59.921 FPS through 13,680 and 59.901 FPS through 10,800 with 8 and 16 non-capture intervals of at least 24 ms. Both returned to the map. Routes differed. A separate checkpoint replay with 949 records created two graphics states in 76.37 and 37.54 ms. The second clear loaded the extended 951-state history and logged no foreground graphics misses. Exact draw coverage was not established. With retention off, the latter save reloaded to the map through 1,800 with three unchanged save hashes.

**Installed 951-state baseline (Windows 1.2.1, current).** With retention disabled, a Snapdragon 8cx Gen 3 replay cleared the third course and returned to the map. Presentations 1 through 10,800 averaged 59.808 host FPS. From 2,041 through 10,800 it averaged 59.935 FPS with median window P95 of 16.98 ms, 6 non-capture intervals of at least 24 ms, 9 extra refreshes between consecutive IDs and 27 unobserved IDs. The flagpole interval at 7,576 took 44.76 ms, with 19.92 ms recording, 3.86 ms submission and a GPU span of 9.12 ms including gaps. Registration took 1.25 ms. No foreground graphics pipeline miss was logged during the course. This is a warm single-route baseline, not evidence of a speedup over earlier runs.

**Alias validation during streaming (Windows 1.2.1, resolved repeated scans).** In a temporary trace, 18 vertex and index input misses taking at least 0.15 ms each on the flagpole registration frame spent 6.30 ms validating memory and 0.017 ms copying data. Four frames earlier 17 misses already spent 5.61 ms validating memory. In a separate entry trace covering presentations 1,441 through 1,560, 638 slow checks spent 29.39 ms acquiring the service lock and 131.09 ms testing access. The same window had 542 slow alias region queries totaling 130.95 ms. [Page-based access checks](../../../peanuts-docs/reference/memory.md#virtual-address-memory-on-windows-arm64) avoid these scans on the input path with 736 KiB of permission storage for this profile.

With independent copies of the same third-course save and 951-state history, a short run with page checks, a short control, and a long run with page checks matched the map at 920 and the course at 2,040. The earlier long control used the same inputs. In presentations 1,321 through 1,680:

| Windows alias checks | Host FPS | Non-capture intervals ?24 ms | Extra refreshes between consecutive IDs | Highest vertex + draw issue ms on logged hitches |
| --- | ---: | ---: | ---: | ---: |
| Region, earlier long run | 57.659 | 17 | 6 | 11.04 |
| Pages, short | 58.951 | 7 | 7 | 1.73 |
| Region, short | 57.870 | 15 | 5 | 11.31 |
| Pages, long | 58.812 | 7 | 7 | 1.61 |

The page-based long run cleared the course with 59.883 host FPS over 10,800 presentations and 59.960 from 2,041 onward. That latter window had median window P95 16.93 ms, 5 extra refreshes between consecutive IDs, 22 unobserved IDs and 6 non-capture intervals of at least 24 ms, the same count of long intervals as the earlier long control. At the 385-draw flagpole registration, recording fell from 19.92 to 4.28 ms and the interval from 44.76 to 28.57 ms, including 17.35 ms of address waits in this run. Routes differed. The worst course interval was 38.96 ms with 17.94 ms of address waits and 15.73 ms of recording. During the return transition one 352-draw submission waited 18.63 ms for its fence. These stalls remain open. The clear reloaded to the map through 1,800 with three unchanged save hashes.

**Castle panorama after the third course (Windows 1.2.1, current).** A camera move up the path led to a dialogue with about 920 draws per frame. At presentation 1,710 two adaptive submissions landed after draws 448 and 449. The latter gap measured 3.27 ms. A later 293-draw pass at 960x540 took 8.98 ms. A temporary probe rotated six submission schedules every 120 presentations in forward and reverse order for 720 presentations per schedule. The original averaged 50.53 FPS. Two target-boundary splits at thresholds of 400 and 700 averaged 56.19 FPS. Splitting within a pass yielded 55.81 to 56.61 FPS. The retained change uses [adaptive spacing at pass boundaries](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows).

Two continuous launches with the same executable, separate copies of the same save and 1,042 pipeline states held this dialogue over presentations 1,441 through 3,120. Both retained all three save hashes.

| Adaptive spacing | Host FPS | Median window P95 ms | Draws/frame | Record ms | CPU fence ms | GPU gaps ms | Observed changes / refreshes | Extra refreshes between consecutive IDs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| On | 55.06 | 19.88 | 920.2 | 7.11 | 9.62 | 1.43 | 1,599 / 1,830 | 134 |
| Off | 50.87 | 20.68 | 920.1 | 6.91 | 11.34 | 3.21 | 1,551 / 1,982 | 301 |

The on run split after 447 and 755 draws at 1,710. This still misses 60 FPS. The initial visit with 951 pipeline records added 41 in the dialogue sequence. Replaying with those records removed the 68.84 ms foreground build observed at 1,537. Crossing to the next map brought the total to 1,042. Continuing the dialogue added a further state that took 89.15 ms to build in a 112.90 ms frame. First visits without history remain open.

**Castle color pass (Windows 1.2.1, current).** On Snapdragon 8cx Gen 3, pass 26 at frame 1,710 spent 8.95 ms on 293 draws with per-draw queries. Draws using pixel shader `9e74ea3203251073` and equal-depth tests accounted for 6.33 ms. The same pass without draw queries took 8.78 ms in a separate run. Enabling [early depth tests](../../../peanuts-docs/reference/rendering.md#early-depth-tests-for-read-only-pixel-storage-on-windows) just for this module reduced the sampled draws to 3.53 ms while the target rose from 960x540 to 1280x720. Optimized DXIL for 42 base pixel modules differed only in the early-depth flag and hash. Four more candidates retained their original program.

Three separate launches used the same executable, 1,129 initial pipeline records and copies of the same save. The table covers frames 1,441 through 3,120 without per-draw queries. The pass sample is at 2,160. The 720p count is the number of presentations whose busiest color pass used 1280x720, out of 1,680. The last column counts extra refreshes between consecutive present IDs.

| Early tests | Host FPS | Median window P95 ms | Pass 26 ms | 720p count | Non-capture intervals at least 24 ms | Extra refreshes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| On | 59.71 | 17.26 | 6.67 | 1,671 | 0 | 6 |
| Off | 53.62 | 20.79 | 8.65 | 0 | 10 | 179 |
| On | 59.29 | 17.64 | 6.66 | 1,672 | 0 | 16 |

The control used 959x540 or 960x540 on 1,259 presentations. Startup and pipeline creation are outside these windows. The updated library added eight pipeline records. Both improved runs still missed some refreshes.

The installed 1,137-state library cleared the third course and returned to the map. Frames 2,041 through 7,920 averaged 59.987 FPS with one non-capture interval at least 24 ms (44.16 ms). Extending through 10,800 gave 59.977 FPS. Including startup gave 58.09 FPS, with 324.48 ms of address waits in the worst 326.19 ms interval. Source save hashes matched. Course entry remains open.

**Retained packed vertices in the castle panorama (Windows 1.2.1, current).** On the Snapdragon 8cx Gen 3, a temporary probe alternated [cross-frame packed vertex reuse](../../../peanuts-docs/reference/rendering.md#vertex-draw-bases-and-storage-buffers-in-windows-dxil) over frames 1,441 through 5,280 with 1,129 learned pipelines. Each of eight groups contained four 120-frame windows in on/off/off/on order. No captures occurred inside the comparison. Both policies saw two non-capture guest intervals of at least 24 ms.

| Reuse | Host FPS | Median window P95 ms | Packed ms | Vertex ms | Upload MiB/frame | Draws/frame | GPU gaps ms | Extra refreshes between consecutive IDs |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| On | 55.06 | 19.44 | 0.302 | 0.939 | 5.71 | 918.9 | 1.50 | 171 |
| Off | 54.47 | 19.35 | 0.609 | 1.246 | 9.35 | 920.8 | 1.66 | 192 |

Six of eight groups favored reuse in mean FPS. Separate launches also reduced packed time from 0.626 to 0.293 ms. Their 51.90 versus 55.83 FPS includes unrelated variation in recording time. The smaller within-run difference is the better estimate. P95 did not improve. The panorama remains below 60 FPS.

The installed preset cleared the third course and returned to the map with unchanged source saves. Frames 2,041 through 7,920 (entry to flagpole) averaged 59.987 FPS with one non-capture interval of at least 24 ms, one extra refresh between consecutive IDs and 11 unobserved IDs. The route differed from the earlier clear. Through frame 10,800 the mean from entry was 59.974 FPS. Including startup it fell to 58.08 FPS. Frame 1,506 spent 494.40 of 496.17 ms in address waits and the GPU span was 0.66 ms.

Two additional launches traced entry with reuse on then off. Frames 1,321 through 2,040 averaged 58.63 and 58.95 FPS, peaking at 78.68 and 75.68 ms. Presenter waits of at least 4 ms totaled 606.60 and 671.63 ms. Unclassified time on thread `0x1000` directly blocking `0x1002` accounted for 423.14 and 428.66 ms. Neither run reproduced the half-second interval. The cause of that outlier and the work inside those main-thread intervals remain open.

**Regression with 1,043 states (Windows 1.2.1, current).** The installed real-time preset cleared the third course and returned to the map. Presentations 2,041 through 10,800 averaged 59.981 host FPS with median window P95 17.51 ms, 6 non-capture intervals of at least 24 ms and 2 extra refreshes between consecutive IDs. Including startup, the mean fell to 59.761 FPS with 48 such intervals. The worst was 105.95 ms with 101.03 ms in address waits. Two more runs through 3,120 with spacing off then on recorded 105.30 and 63.42 ms peaks. In both, the last 1,080 presentations averaged within 0.01 FPS of 60 with no non-capture interval reaching 24 ms. Entry variability remains open. The new world map reloaded through presentation 2,160 with three unchanged save hashes.

**Badge House streaming (Windows 1.2.1, current).** Starting at the first world map after the third course, the first 247-draw frame with 49 uploads took 448.88 ms on a new route. It spent 122.26 ms allocating textures and 302.16 ms uploading them. History grew from 1,043 to 1,092 pipeline records and learned the sampled images. On warm replays the final batch of 19 one-megapixel textures arrived shortly before first use. Serial background decode left six or seven images unfinished in two controls. With two pool helpers until the queue fell below four entries, both runs missed only the final image. Extending [parallel ASTC prefetch](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows) through the end of the batch gave these results on separate copies of the same save and 1,092-state library.

| Helpers | Frames from registration to use | Valid at first sample | Entry frame ms | Host FPS, 1,801 to 2,400 | Extra refreshes between consecutive IDs |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 2 | 13 | 32/32 | 28.06 | 59.74 | 3 |
| 2 | 12 | 30/32 | 54.41 | 59.53 | 5 |
| 3 | 13 | 32/32 | 28.24 | 59.72 | 3 |
| 0 | 34 | 30/32 | 54.58 | 59.29 | 8 |
| 3 | 16 | 32/32 | 27.44 | 59.63 | 4 |

One run with a failed screenshot write missed the map cue and was excluded. The real-time preset uses three helpers. With 1,119 records, the installed host validated 32/32 on the same frame in 28.40 ms. The room averaged 59.98 FPS over presentations 2,401 through 5,400. On the first launch from this path, three earlier pipeline library hits still cost 344.06 ms combined on a single frame. Cache availability does not guarantee a warm driver.

**Parachute Cap practice (Windows 1.2.1, resolved pipeline rejection).** Moving inside the Badge House or jumping in practice could trigger 0x80070057 for shader pair `ea87b53ee7974abacb267dec7b9815cc` and pipeline `8c8466f868a77ea6`. Changing blend, depth or render targets did not help. Isolating the vertex layout exposed an RGBA8 color at offset 14. With [aligned vertex uploads](../../../peanuts-docs/reference/rendering.md#unaligned-nvn-vertex-attributes-on-windows), the first run added the pipeline to history and finished practice. Reloading the resulting save copy returned to the Badge House map node.

Two 9,120-presentation runs averaged 59.12 and 59.59 FPS including startup. The second loaded the same 1,129 recipes and finished with the identical set. Frames 2,401 through 4,320 in the room averaged 59.99 FPS. Frames 5,521 through 9,120 covering practice and the map averaged 59.33 FPS. Across the second run 43 non-capture intervals reached 24 ms, peaking at 53.36 ms. The three original save hashes were unchanged. Sustained 60 FPS remains open.

**Third-course regression with 1,129 states (Windows 1.2.1, current).** With three ASTC helpers, frames 2,041 through 6,480 (entry to flagpole) averaged 59.983 host FPS with median window P95 17.81 ms, no non-capture interval reaching 24 ms, one extra refresh between consecutive IDs and four unobserved IDs. The course cleared and the game returned to the map. Extending the window through 10,800 gave 59.975 FPS with four such intervals. Including startup gave 59.732 FPS with 49. Frame 1,638 spent 144.90 of 146.65 ms in address waits, with a GPU span of 0.56 ms. The dependency behind that wait remains open.

**Badge practice and Here Come the Hoppos (Windows 1.2.1, current).** On native ARM64 with the FIFO graphics lock and the same DXIL, indoor badge practice averaged 59.999 FPS over frames 2,401 through 4,320. DXGI observed 1,920 changes over 1,920 refreshes. A separate reload of the post-practice save copy averaged 59.993 and 60.002 FPS in the free movement area over frames 1,201 through 2,040 and 2,041 through 3,000. None of these windows had a non-capture guest interval of at least 24 ms. Practice entry still peaked at 159.05 ms including 91.5 ms in an address wait.

Entry to Here Come the Hoppos over frames 1,201 through 2,040 averaged 56.392 FPS on the first visit and 59.804 and 59.727 FPS on two returns. The first visit peaked at 221.52 ms including 161.23 ms waiting on an address, with no pipeline creation or texture upload in that frame. The returns peaked at 29.97 and 29.77 ms with 3 and 14 non-capture intervals of at least 24 ms. Frame 1,853 on the second return took 27.40 ms with 52 uploads. The host history and OS file cache both had a chance to warm up. The cause of the first entry stall remains open.

The two returns used the same timed run and jump inputs from matched starting images. Over frames 2,041 through 8,400 the first traversal averaged 59.986 FPS with three non-capture intervals of at least 24 ms. Frames 2,686 and 3,208 spent 21.04 and 9.38 ms uploading textures. Frame 7,018 spent 18.25 ms creating a pipeline. With the learned history the repeat averaged 59.999 FPS with zero such intervals. DXGI saw 6,356 changes in 6,360 refreshes with four unobserved IDs and no extra refresh between consecutive IDs. Mean GPU spans were 6.91 and 6.88 ms. Movement diverged and the repeat ended on a badge menu, so the comparison excludes the tail. Both runs reached 10,800 presentations with all three source save hashes unchanged. The intermediate history retains all previous records and increases pipelines from 1,137 to 1,158, ASTC fingerprints from 464 to 487 and small block fingerprints from 208 to 222.

**Bulrush Coming Through! entry (Windows 1.2.1, current).** With wait tracing on both visits, frames 1,321 through 2,040 improved from 58.559 to 59.613 FPS with 13 and 8 non-capture intervals of at least 24 ms. The matching 318-draw, 50-upload frame moved from 1,783 to 1,787 and took 140.69 then 29.01 ms. The first frame included a 41.43 ms pipeline lookup hit and 112.26 ms between GPU lists. Texture allocation fell from 23.48 to 4.05 ms, uploads from 51.63 to 6.06 ms and pipeline hit time from 42.83 to 1.22 ms. Driver and file cache effects were not isolated. Peak entry time on the repeat was 31.81 ms. Both stationary windows from 2,041 through 3,360 averaged 59.988 FPS with 1,320 observed DXGI changes over 1,320 refreshes. The expanded history used in the repeat contains all records above plus five pipeline states, eight ASTC fingerprints and four small block fingerprints. Both runs preserved all three source save hashes. First-visit stalls remain open.

**Bulrush Coming Through! traversal and upload costs (Windows 1.2.1, current).** Four launches used the same executable, separate copies of the same post-practice save, 1,163 pipeline recipes and the same native library. With [shared staging](../../../peanuts-docs/reference/rendering.md#windows-texture-uploads-stall-on-staging-allocation) off, on, on and off, the 318-draw entry frame reported 50 uploads including 28 completed private copies each time. Upload time was 4.80, 3.65, 3.49 and 5.80 ms respectively. The last three frames took 26.78, 26.69 and 27.27 ms. The first took 352.00 ms including 327.60 ms in pipeline hits. Ten slow lookups matched recipes offered at frames 577 through 620 but still cost over a millisecond each at frame 1,801. The queue measurements below isolate the delay. The four launches do not establish an overall loading speedup.

The first traversal cleared the course and returned to the map. At frames 2,126 and 2,192, pipeline creation plus lookups took 100.86 and 173.75 ms in guest intervals of 109.90 and 183.81 ms. Uploads took less than a millisecond in each. The repeat used the new staging path and learned history (1,208 pipelines, 513 ASTC and 232 small block fingerprints). Both runs started moving from matched images. Frames 2,041 through 6,480 averaged 59.570 and 60.003 FPS with 13 and 1 non-capture intervals of at least 24 ms. The repeat peaked at 25.61 ms. DXGI observed 4,440 changes over 4,440 refreshes with no missing IDs. Median window P95 stayed near 17.7 ms. The repeat reached the flag earlier. The comparison includes cache and route differences.

Across all 10,800 presentations, including startup and return to the map, the two runs averaged 59.696 and 59.953 FPS with 58 and 22 non-capture intervals of at least 24 ms. The repeat peaked at 41.23 ms. Both runs averaged 59.424 FPS over entry frames 1,321 through 2,040. The installed build reloaded a copy of the cleared save onto the course marker with the completion flag visible. Frames 1,201 through 1,800 averaged 59.995 FPS with no non-capture intervals of at least 24 ms. Source hashes for all three save files matched before and after each run.

**Map after Rolla Koopa Derby (Windows 1.2.1, current).** On the first 435-draw frame with 72 uploads, five 128-square and five 64-square ASTC images accounted for 68,427 of about 82,200 foreground upload ticks. The first learning pass took 45.46 ms. Three follow-up launches used copies of its history with 1,318 pipeline recipes, 611 ASTC fingerprints and 266 block fingerprints. The same binary ran with small ASTC prefetch enabled, disabled, then enabled again.

| Small ASTC prefetch | Validated images | Foreground upload calls | Upload time (ms) | Record time (ms) | Host interval (ms) | Peak private MiB |
|---|---:|---:|---:|---:|---:|---:|
| On | 46 | 34 | 1.42 | 16.10 | 31.79 | 4,404 |
| Off | 35 | 45 | 8.55 | 27.08 | 40.40 | 4,513 |
| On | 46 | 34 | 1.67 | 17.46 | 31.45 | 4,486 |

Eight validated uploads still recorded copies on the foreground thread, so the two counts overlap. Each run reached 1,200 presentations with matching map captures and unchanged source save hashes. The first map draw still exceeded a 60 Hz refresh interval.

**Upload burst submission (Windows 1.2.1, current).** The second map frame with 65 uploads consistently left the GPU waiting for the last list. The [upload burst option](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows) submitted a third prefix after draw 490 of 552 or 399 of 461. Eight 1,200-presentation launches used one instrumented executable, independent six-seed save copies and identical 1,322-record histories. Runs 1?4 inherited worker prefetch retirement from the test environment. Runs 5?8 used the regular realtime environment with the order reversed. No failed prefetch validations or red lines were recorded.

| Run | Burst | Draws | GPU gap after second prefix (ms) | Host interval (ms) |
|---|---|---:|---:|---:|
| 1 | Off | 552 | 11.14 | 33.66 |
| 2 | On | 552 | 2.85 | 24.83 |
| 3 | On | 552 | 3.21 | 25.24 |
| 4 | Off | 461 | 11.36 | 35.90 |
| 5 | On | 552 | 4.51 | 28.39 |
| 6 | Off | 552 | 9.76 | 33.56 |
| 7 | Off | 461 | 11.46 | 29.23 |
| 8 | On | 461 | 5.68 | 22.64 |

The mean host interval fell from 33.09 to 25.28 ms. This single event remains above the 16.67 ms budget. The 461-draw variant has only one enabled sample. The preceding map frame with 32 uploads also submitted a third prefix without a consistent improvement.

The host without temporary probes reproduced a 25.73 ms map interval at frame 978 (552 draws, 3.45 ms total GPU list gaps). A 10,800-frame Rolla Koopa Derby run averaged 59.937 FPS with p95 16.96 ms. Eleven of 14 non-capture intervals of at least 24 ms were in frames 1?2,040, with three during clear and return. Frames 2,041?5,040 averaged 59.995 FPS with 3,000 DXGI changes over 3,000 refreshes. Across the whole route 74 IDs were unobserved and one poll failed. A single complete run does not isolate a whole-route gain.

**Third submission on a draw burst (Windows 1.2.1, resolved experiment).** A separate four-run test captured GPU timestamps at each list boundary. The control title frame ended the first two lists after 96 and 192 draws, only 4.04 ms into an 11.66 ms GPU span. With fewer than 96 draws on the preceding submission, the experiment allowed a third prefix at the first pass boundary at least 64 draws after the second, if that second boundary was at or before draw 256. All launches started with the same histories and save copies.

| Third prefix | Title, 337 draws (ms) | Map, 32 uploads (ms) | Course, 54 uploads (ms) | Gap after second prefix on next map frame, 65 uploads (ms) |
|---|---:|---:|---:|---:|
| Off | 29.31 | 30.57 | 27.08 | 12.22 |
| On | 31.05 | 31.71 | 29.04 | 11.19 |
| On | 31.15 | 30.70 | 29.63 | 7.69 |
| Off | 30.24 | 31.06 | 28.65 | 8.68 |

The extra list reached draw 256 on both title frames, but neither the title nor course entry improved. On the 65-upload map frame the previous draw count was already high, so this experiment left its submissions unchanged. With 461 draws, the second list ended at draw 268. With 552 draws, it ended at 244. The long gap before the final list was present in both cases.

**First submission after light frames (Windows 1.2.1, resolved experiment).** Four 2,400-frame launches used identical initial histories, six-seed save copies and the same temporary executable. After fewer than 96 draws in the previous submission, the experimental path allowed the first pass boundary with at least 16 draws and 3 ms elapsed to trigger an early submission, then used a 96-draw second threshold. With the change off, on, on and off, the first 54-upload course frame took 29.01, 27.33, 27.20 and 27.81 ms. The 3 ms trigger did not fire on any of these four frames. The 337-draw title frame took 31.01, 38.58, 40.34 and 30.19 ms. The two middle frames showed 10.48 and 10.14 ms between GPU lists, but only the second of these moved the first boundary below 96 draws. These observations do not establish a causal regression or a gain. The time trigger was removed.

**Small temporary batches at course entry (Windows 1.2.1, resolved experiment).** A 37.19 ms entry frame spent 10.21 ms in temporary release with 54 uploads, including 11 foreground texture uploads. A temporary host compared the usual minimum of 16 resources for worker release with a minimum of one. Each run started with copies of the same six-seed save and 1,322-record history. The entry sample is the first 54-upload frame of Rolla Koopa Derby. Fence wait and GPU span overlap.

| Minimum resources | Draws | Release (ms) | Record (ms) | Fence wait (ms) | GPU span (ms) | Hitch (ms) | Intervals at least 24 ms, frames 1,201?2,040 excluding captures |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 16 | 344 | 0.14 | 12.16 | 13.59 | 11.12 | 27.14 | 5 |
| 1 | 344 | 0.01 | 15.42 | 10.36 | 11.74 | 27.45 | 7 |
| 1 | 344 | 0.01 | 12.89 | 14.64 | 10.74 | 28.85 | 4 |
| 16 | 338 | 0.20 | 13.40 | 15.05 | 11.03 | 30.08 | 2 |

Neither control reproduced the original release spike. The lower threshold reduced synchronous release time without a consistent interval improvement, so it was removed. All four runs had zero failed prefetch validations and 360 DXGI changes on 360 refreshes in frames 2,041?2,400. Those frames cover the stationary spawn. The remaining entry cost includes substantial CPU recording and fence waits. The same issue occurs on the first 337-draw title frame, before player input.

**First spring effect prediction (Windows 1.2.1, current).** Pipeline `0e4739c0ceb0689d` used a new vertex shader with a fragment shader that already had two matching states in the 1,318-record history. Four launches used copies of this same history, texture hints and seven-seed save, with prediction on, off, off and on. Separate executable names do not ensure a cold driver cache. Frames 2,041 through 3,480 included both springs and the gate opening.

| Prediction | FPS | Non-capture intervals at least 24 ms | Extra refreshes observed | Unobserved IDs |
|---|---:|---:|---:|---:|
| On | 60.006 | 0 | 0 | 1 |
| Off | 59.791 | 1 (108.15 ms) | 5 | 3 |
| Off | 59.829 | 1 (107.36 ms) | 4 | 5 |
| On | 59.997 | 0 | 0 | 0 |

Both long intervals coincided with the same pipeline miss. Only one of 32 predictions was used in each enabled run. All four runs produced identical sets of 1,322 recipes. With the effect already recorded, four additional launches (off, on, on, off) through 840 presentations averaged 39.96 process CPU seconds off and 40.11 on. Window detection to 840 presentations averaged 16.34 s off and 16.44 s on. This small sample cannot establish a startup improvement. The realtime preset enables prediction to reduce first-use stalls. Previously unseen fragment shaders and ambiguous states can still stall.

With the 1,322-record history, a separate 10,800-frame Rolla Koopa Derby run averaged 59.923 FPS (p95 17.01 ms). Fourteen of 18 non-capture intervals at least 24 ms occurred by frame 2,040, with the remaining four during clear and map transition. Frames 2,041 through 5,040 averaged 59.997 FPS with 3,000 DXGI changes on 3,000 refreshes. Across the entire run DXGI missed 50 IDs. The route already had the necessary pipelines, so differences from previous runs do not isolate a prediction benefit.

**First presentation warmup (Windows 1.2.1, current).** With the 1,318-record prioritized history, the first foreground pipeline lookup could still encounter over 400 queued jobs before presentation-based lookahead ran. Eight independent launches using fresh executable names compared post-present lookahead and a 16-record initial batch in ABBA then BAAB order. Fresh executable names do not guarantee a cold driver cache. All runs used identical initial histories and seven-seed save copies. The first 360 presentations included no captures.

| Mean per launch | Post-present only | Initial batch |
|---|---:|---:|
| Window detection to 120 presentations (s) | 4.547 | 4.315 |
| Pipeline history lookups of at least 1 ms | 1.50 | 0 |
| Time in those lookups (ms) | 17.93 | 0 |
| Intervals at least 24 ms | 2.50 | 2.25 |
| Peak interval (ms) | 30.02 | 30.08 |

The installed build with 1,322 records completed Rolla Koopa Derby and returned to the map. All 10,800 presentations averaged 59.898 FPS with 24 non-capture intervals of at least 24 ms. The prior run had 16. Frames 2,041 through 5,040 averaged 59.995 FPS with 3,000 observed changes in 3,000 refreshes. Both slowest intervals included address waits and no pipeline lookup. Four subsequent 2,400-frame tests of the same installation used the same initial save copies and history, with the initial batch off, on, on and off. Through frame 2,040 the long interval counts were 11, 9, 11 and 9. No history lookup reached 1 ms. DXGI polls missed more present IDs with the batch (155 and 153 versus 54 and 50). These runs support a startup benefit on fresh launches but do not establish better steady-state display pacing.

**Spring platforms and eighth seed (Windows 1.2.1, current).** The first successful two-spring launch triggered an unseen effect as the Hoppo landed in the pit. Frame 2,485 took 127.24 ms, including 111.67 ms creating pipeline `0e4739c0ceb0689d`. The pipeline scan found no other upcoming states. The repeat used a copy of the learned library and history. Frames 2,041 through 3,240 covered both springs, gate opening, bounce and seed collection at 59.995 FPS with no non-capture interval at least 24 ms. DXGI observed 1,199 changes in 1,200 refreshes with one unobserved ID. The 5,280-frame run including a return to the map and re-entry averaged 59.987 FPS. Reloading the resulting save copy showed eight seeds and the course completion mark. The installed history contains the previous ordered records followed by four new recipes, nine additional ASTC fingerprints and two additional block fingerprints. First use of unseen pipelines remains open.

**Shader binding index and first map pipelines (Windows 1.2.1, current).** A native benchmark traversed all 12,817 keys and compared SHA-256 over binding records, constants, vertex inputs and vertex types. The digest matched. With 99,920 bindings, the two tables occupied 3,218,368 bytes. The old traversal made 195,482 process reads in 1,531 ms. Three indexed runs including table initialization each made 7,567 reads in 39 to 43 ms. The first 120 presentations in a baseline, indexed, indexed, baseline sequence took 4.96, 4.66, 4.63 and 4.90 s from window detection. Through 2,160 presentations process reads averaged 199,723 before and 119,802 after. These are process I/O counts, not physical disk operations.

One indexed launch stalled for 153.54 ms on map entry. Three foreground pipeline library hits consumed 122.11 ms on that frame. A second trace using a new executable name reproduced the same six slow foreground signatures across the launch. Five were at zero-based history positions 975, 976, 978, 979 and 990. The [history ordering tool](../../../dm/tools/windows_pipeline_order.py) prioritized the common records in a separate history. All 1,318 records and compute positions were retained. The host does not automatically reorder existing histories.

Four independent seven-seed launches used fresh executable names and the same native library. Each reached the Parachute Cap I overlay. New names do not guarantee a cold driver cache. Counts exclude captures and use a 24 ms threshold.

| History | FPS over 2,160 frames | Slow foreground hits | Long intervals | Peak (ms) | Extra refreshes between consecutive IDs |
|---|---:|---:|---:|---:|---:|
| Prioritized | 60.034 | 2 | 15 | 35.13 | 1 |
| Original | 59.092 | 6 | 46 | 169.46 | 30 |
| Original | 59.783 | 6 | 11 | 145.78 | 10 |
| Prioritized | 60.022 | 1 | 13 | 32.86 | 1 |

The five late records stopped blocking on both repeats. The peak improved in both pairs. Long interval counts varied, including a pair with two more long intervals under the prioritized order.

The installed indexed build with prioritized history completed 10,800 presentations at 59.942 FPS. Frames 2,041 through 5,040 had 3,000 changes in 3,000 refreshes at 60.000 FPS. The run had 16 non-capture long intervals versus 14 and 11 on earlier builds. Its 36.29 ms peak included a 31.56 ms foreground lookup at frame 18. That state moved from position 7 to 12. A follow-up kept the first eight records fixed in the outer two of four runs. The lookup did not recur in either arm and each policy totaled 24 long intervals. The installed order remains unchanged. Reloading the completed save copy showed seven seeds and reached the badge challenge. The source saves remained byte-identical.

**Graphics lock queueing on reload (Windows 1.2.1, open).** Four 2,160-presentation traces reached the Parachute Cap I overlay with the same seven-seed source and main thread spare. The first trace counted 1,935 texture initialization waits of at least 1 ms that began during queue submission. A trial allowed fresh sampled objects to initialize without taking the graphics lock. It kept the lock for reused objects and render targets. Times below sum reported waits across threads and can overlap. The long interval count covers the first 2,040 presentations and excludes captures.

| Initialization | Initialization waits (s) | Registration waits (s) | All graphics waits (s) | Intervals at least 24 ms |
|---|---:|---:|---:|---:|
| Locked | 24.51 | 7.11 | 37.11 | 12 |
| Local | 3.05 | 19.87 | 28.74 | 15 |
| Local | 2.60 | 20.17 | 30.55 | 11 |
| Locked | 24.65 | 6.53 | 38.25 | 8 |

Registration still needed the renderer for prefetch. Much of the time moved there and the long interval count increased overall. The local initialization experiment was removed. A follow-up combined local initialization with deferred publication of descriptors ineligible for prefetch. Four launches without wait tracing reached the same challenge. Both policies totaled 26 long intervals across two launches. The separate publication path was removed.

**Main thread scheduling (Windows 1.2.1, experimental).** On the seven-seed reload, the presenter waited on the main thread during startup. Eight launches alternated the default spare and the full same-class pool in ABBA then BAAB order. In frames 1 through 600, presenter waits of at least 5 ms averaged 71.50 ms total with the spare and 42.75 ms with the pool. The main thread's direct wake-to-return component within those waits fell from 14.81 to 3.25 ms. Intervals of at least 24 ms rose from 2 to 3 per launch under tracing.

With chain tracing disabled, eight 1,200-frame launches reached the same character confirmation screen. The spare and pool had 6 and 7 non-capture long intervals across four launches each. Four further 2,160-frame launches used image matching to advance from the map into Parachute Cap I. Both policies totaled 19 long intervals in two runs. Mean peaks were 33.88 and 30.86 ms. Keep the main thread on its existing spare by default. Lower nested waits alone did not predict fewer long frames.

**Medium BC pressure (Windows 1.2.1, current).** At the 344-draw entrance to Rolla Koopa Derby, eight BC5 images were registered 110 to 250 frames before first use. All eight had learned fingerprints but failed admission. Four 2,400-frame launches with the same save and initial histories tested the [rolling BC window](../../../peanuts-docs/reference/rendering.md#learned-bc-image-rejected-by-the-windows-prefetch-budget) in off, on, on, off order.

| Entry measurement | Off | On | On | Off |
|---|---:|---:|---:|---:|
| Valid prefetches out of 54 | 35 | 43 | 43 | 35 |
| Upload time (ms) | 5.19 | 0.79 | 0.78 | 5.16 |
| Recording (ms) | 17.64 | 12.28 | 13.50 | 18.04 |
| CPU fence wait (ms) | 9.76 | 14.86 | 13.70 | 8.62 |
| Guest interval (ms) | 28.76 | 28.64 | 28.61 | 27.88 |
| Peak sampled private memory (MiB) | 5,680 | 5,631 | 5,641 | 5,528 |

Both pairs totaled 21 non-capture intervals of at least 24 ms through frame 2,160. The improvement in recording did not consistently shorten this frame. On the seven-seed Break Time course with two spring platforms, one run per setting gave 33 then 40 valid prefetches out of 52, 16.08 then 6.79 ms of uploads and a 44.80 then 31.41 ms interval. That single comparison includes run-to-run variation.

The real-time preset enables the window. Two 10,800-frame runs with the same starting histories cleared the course and returned to the map at 59.992 and 59.936 FPS. Frames 2,041 to 5,040 showed 3,000 changes in 3,000 refreshes both times. The 54-upload entry took 27.49 and 28.84 ms. The previous run without the window had 19 non-capture intervals of at least 24 ms and a 33.46 ms peak. These runs had 14 and 11 such intervals but higher peaks. The first peaked at 36.03 ms during a section overlapping host tests. The isolated repeat peaked at 41.14 ms on startup frame 527 with 31.76 ms in guest address waits and no texture uploads. Reloading a copy of the second save showed seven seeds and reached the Parachute Cap I challenge. Original save hashes stayed unchanged.

A separate 2,160-frame comparison with the DXGI VSync variable absent shortened the entry to 23.33 ms but averaged 58.464 FPS with 45 extra refreshes between consecutive observed IDs. Keep DXGI pacing enabled. A value of zero still selects it because the host tests for presence.

**Worker affinity during loading (Windows 1.2.1, current).** Eight launches used the same binary and copies of the seven-seed save, 1,318 pipeline recipes, 616 ASTC fingerprints and 266 block fingerprints. Each reached the Parachute Cap I overlay. The pool used host processors 4 through 7. The first worker preferred 6. The main thread continued to prefer 4 with spare 7. Each run covered 2,160 presentations, including startup, map and challenge loading.

| Worker policy | Wait tracing | Presenter waits at least 10 ms | Total time in those waits (ms) | Nested wake to return (ms) | Non-capture intervals at least 24 ms |
|---|---|---:|---:|---:|---:|
| Pool | On | 9 | 127.8 | 34.5 | 14 |
| Spare | On | 16 | 230.5 | 88.4 | 18 |
| Spare | On | 14 | 207.1 | 71.7 | 17 |
| Pool | On | 6 | 86.2 | 5.9 | 10 |
| Spare | Off | ? | ? | ? | 17 |
| Pool | Off | ? | ? | ? | 10 |
| Pool | Off | ? | ? | ? | 13 |
| Spare | Off | ? | ? | ? | 23 |

Without wait tracing, total address wait time within non-capture intervals of at least 24 ms fell from 391.81 to 163.88 ms across 4,320 frames per policy. DXGI reported 12 extra refreshes between consecutive observed IDs with the single spare and 3 with the pool. Unobserved IDs were 190 and 200 respectively, so this does not establish an exact displayed frame count. The route measures reloads on one eight-processor machine. Frame timing and wake latency can vary with other work on the system.

The installed v35 host cleared Rolla Koopa Derby with the same starting save, pipeline and texture histories as v33. A separate launch read the seven-seed map from a copy of the new save. The 10,800-frame host mean rose from 59.867 to 59.904 FPS. Non-capture intervals of at least 24 ms fell from 29 to 19, including 17 during the first 2,040 presentations. The longest interval fell from 66.76 to 33.46 ms. The latter included 25.20 ms of command recording and 0.84 ms of address waits. Frames 2,041 through 5,040 averaged 59.997 FPS, with all 3,000 changes observed over 3,000 refreshes. The median of 120-frame P95 intervals in that window increased from 17.01 to 17.77 ms. The final 2,400 map frames averaged 59.992 FPS with all 2,400 changes observed. These are individual full runs, with different timings of the scripted jumps and coin pickups.

**Sampled texture placement (Windows 1.2.1, current).** Six 2,160-frame launches used independent copies of the same save and v32 cache. The first two pairs alternated on and off. After sharing the range search with attachment placement and adding timing for faster bursts, the last pair ran in reverse order. The first two enabled runs each placed 244 images on three 4 MiB pages. Twenty-five placements were on the map draw and ten on the challenge entrance draw.

| Placement | Map allocation (ms) | Map interval (ms) | Challenge allocation (ms) | Challenge interval (ms) | Peak private MiB |
|---|---:|---:|---:|---:|---:|
| On | 1.13 | 31.68 | 0.25 | 30.03 | 5,354 |
| Off | 3.06 | 32.37 | unreported | <24 | 5,228 |
| On | 0.92 | 29.26 | unreported | <24 | 5,328 |
| Off | 2.53 | 26.04 | unreported | <24 | 5,156 |
| Off | 3.33 | 32.65 | 1.55 | 22.65 | 5,288 |
| On | 1.03 | 28.35 | 0.24 | 23.40 | 5,268 |

Map allocation improved in each pair. The interval and process peak varied. The first enabled challenge frame included 9.49 ms of guest address waits and 10.38 ms of CPU fence waits. Placement leaves those waits open.

On the installed v33 host the first map and challenge intervals were 27.87 and 21.16 ms, with 0.83 and 0.27 ms allocating sampled textures. The challenge attempts and retries from frame 2,161 through 4,800 averaged 59.999 FPS with 2,635 observed changes over 2,640 refreshes and no non-capture guest intervals of at least 24 ms. The second gap remained uncleared.

A separate 10,800-frame run from six seeds cleared Rolla Koopa Derby and reached the seven-seed map. The host averaged 59.867 FPS overall. Frames 2,041 through 5,040 averaged 59.998 FPS with all 3,000 changes observed over 3,000 refreshes, including 2,640 frames without captures. The last 2,400 frames averaged 59.993 FPS. Of 29 non-capture intervals of at least 24 ms, 27 occurred by frame 2,040. The worst was 66.76 ms at frame 1,410 with 45.06 ms of address waits. A 48.71 ms interval at frame 1,453 included 32.51 ms releasing temporary resources. Both runs preserved the three source save hashes.

A separate 2,160-frame reload of a copy of the resulting save showed seven seeds on the map. With wait tracing, frame 894 took 48.19 ms, including 35.38 ms waiting on an address, zero texture uploads and zero pipeline creations. The presenter waited through 0x1000 on 0x1030 for 35.06 ms of unclassified time. Thread handles refer only to this trace. What the producer was doing remains open.

On another 2,160-frame launch with producer tracing, the 16 presenter address waits of at least 10 ms totaled 240.63 ms. Nested signal-to-return intervals accounted for 98.70 ms and mutex arbitration for 42.23 ms. Intersecting graphics lock queue time with these chains reassigned 15.15 ms from unclassified time without changing the total. Frame 1,325 included 6.91 ms waiting for the graphics lock and 6.31 ms in mutex arbitration on a nested producer. This trace used a different launch and cannot explain the earlier frame 894 directly.

**BC5 prefetch at challenge entry (Windows 1.2.1, current).** The 2048-square signed BC5 image sampled at frame 1,740 matched the history at registration on frame 1,387. It needed 16,826,384 bytes with only 868,216 available. Increasing the shared budget to 128 MiB left 845,432 bytes available in a separate run. That experiment was discarded. The following 2,160-frame tests used the same binary with separate copies of the v31 cache and save. The entrance draw had 231 draws and 40 uploads in each run.

| Spare slot | Prepared images | Foreground uploads (ms) | Recording (ms) | Host interval (ms) | Peak private MiB |
|---|---:|---:|---:|---:|---:|
| On | 30 | 0.90 | 10.42 | 26.22 | 5,307 |
| Off | 29 | 4.43 | 15.85 | 24.78 | 5,187 |
| On | 30 | 1.30 | 10.98 | 25.54 | 5,228 |

Both enabled runs finished the BC5 copy before use. The foreground time reduction reproduced. The whole frame was slower in both enabled runs. Peak process memory includes other allocations and does not measure the slot in isolation.

The installed v32 run validated the same BC5 image at first use and completed its private copy. The entrance frame took 24.82 ms with 1.08 ms of uploads and 7.56 ms of texture allocation. Over 5,400 presentations the host averaged 60.017 FPS with 14 non-capture intervals of at least 24 ms. Frames 2,161 through 4,800 averaged 60.001 FPS with 2,640 observed changes in 2,640 refreshes and zero such intervals. This covers attempts and retries through the second gap. Source save hashes remained unchanged.

**Foreground decoder setup after the map (Windows 1.2.1, current).** With small image prefetch alone, the first foreground calls for formats 138 and 121 moved to the challenge entrance. Three 4-square images cost 4.95 and 4.58 ms combined in two traversals. Over frames 2,161 through 5,400 the runs averaged 60.003 and 59.996 FPS, each with 3,239 observed changes over 3,240 refreshes. The full runs averaged 59.898 and 59.988 FPS with 34 and 12 non-capture intervals of at least 24 ms.

Two 2,160-frame runs with identical starting histories isolated decoder prewarming. With it enabled the three uploads took 0.096 ms against 5.53 ms disabled. Total upload time on the 231-draw entrance frame was 5.67 versus 8.97 ms, and the host interval was 25.98 versus 28.90 ms. The earlier 435-draw map intervals were 30.90 and 29.58 ms. Peak private memory was 5,244 and 5,166 MiB respectively. This pair does not isolate memory overhead from run-to-run variation.

The installed v31 preset carried 1,318 pipeline records, 616 ASTC and 266 block fingerprints. In the 5,400-frame check, the map draw took 28.26 ms. The three small images took 0.076 ms together at the course entrance. That frame still took 39.35 ms including 14.82 ms allocating textures and 7.94 ms uploading one 2048-square BC image. Across the full run the host averaged 59.997 FPS with 20 non-capture intervals of at least 24 ms. During active jumps and retries (2,161 through 4,800) the mean was 59.998 FPS with all 2,640 changes observed in 2,640 refreshes and no such intervals. The input sequence fell short of the second landing. The source save hashes matched after exit.

**Parachute Cap I floating platforms (Windows 1.2.1, current).** From an eight-seed save copy, Red Yoshi reached the yellow ledge, jumped through the blue flower and opened the cap. The floating platforms over the second gap first appeared with a 75.09 ms guest interval at frame 2,602. Pipeline `c965782db490f3e8` took 56.46 ms to create. Uploading 15 textures took another 7.11 ms. The associated fragment shader already had 14 history records with six different states, so the unambiguous-state predictor could not infer this new vertex pair. The v48 Windows configuration uses the unchanged v47 executable and an extended local history. Four additional pipeline recipes and eight additional ASTC fingerprints brought the totals to 1,326 and 633, with 268 block fingerprints unchanged.

The table covers frames 2,281?3,000 in three launches with the effect visually confirmed. The route started after matching the badge overlay and the spawn independently. Input timing and capture schedules varied. A replay missing the flower is excluded.

| History | FPS | DXGI changes / refreshes | Unobserved IDs | Non-capture intervals at least 24 ms |
|---|---:|---:|---:|---:|
| Before effect | 59.749 | 709 / 723 | 11 | 1 |
| Learned copy | 60.018 | 720 / 720 | 0 | 0 |
| Installed copy | 60.000 | 720 / 720 | 0 | 0 |

The installed copy reached the next island near the checkpoint flag. Frames 2,281?4,560, including retries and idle time, averaged 59.996 FPS with 2,280 observed changes over 2,280 refreshes and no non-capture interval at least 24 ms. The source save hashes matched after each run. The challenge is not cleared. The first warm replay had a separate 42.81 ms interval at 4,557 while stationary after a retry. No pipeline creation or texture upload occurred then. This remains open, as do transition stalls before play and first use on a fresh history.

**Parachute Cap I challenge (Windows 1.2.1, current).** After Rolla Koopa Derby, the first 231-draw course frame with 40 uploads took 67.00 ms. The 1,303-pipeline history covered 17 of 22 ASTC samples. Uploads took 36.19 ms and one new pipeline took 2.93 ms. An experimental change to retire cheaper speculative decodes first left the same five misses in both runs (89.16 ms enabled, 80.93 ms disabled) and was discarded. With the five new texture fingerprints and eight new pipeline records, all 22 samples were ready on entry (30.59 ms, 6.81 ms uploading). Allocation still took 11.29 ms.

On the first traversal a fall triggered two guest intervals of 138.41 and 95.86 ms. The first included 63.92 ms creating one pipeline and 61.22 ms in six library hits. The second included 86.93 ms creating another pipeline. Frames 2,161 through 5,400 averaged 59.717 FPS with five non-capture intervals of at least 24 ms. Carrying forward the complete history (1,318 pipeline records, 587 ASTC and 266 block fingerprints), a repeat averaged 59.999 FPS over the same range, with no such intervals. DXGI observed 3,238 changes in 3,240 refreshes, with two unobserved IDs. Jump timing varied between runs. These measurements cover attempts and retries, not a completed challenge.

The installed history was retested on a separate save copy. All 22 samples were ready on entry (24.41 ms with 5.65 ms in uploads). The cap opened and the player landed across the first gap. The active input window from frame 2,161 through 4,560 averaged 59.995 FPS with 2,398 observed changes over 2,400 refreshes and one 27.46 ms guest interval. Neither this interval nor the later 34.43 ms interval involved a pipeline creation or texture upload. Frames 2,161 through 5,400 averaged 59.996 FPS with two non-capture intervals of at least 24 ms (27.46 and 34.43 ms). DXGI observed 3,237 changes over 3,240 refreshes with three unobserved IDs. The final part includes standing still after the scripted input ended. All 5,400 presentations averaged 59.987 FPS, with the three source save hashes unchanged.

**Rolla Koopa Derby with the final v27 map order (Windows 1.2.1, current).** The 1,284-record preset cleared the course, saved and returned to the map. Fewer screenshots were taken during traversal. Frames 2,041 through 5,040 averaged 59.817 FPS with five non-capture intervals of at least 24 ms. This route learned 14 additional pipelines. Frame 2,887 took 119.13 ms including 102.00 ms creating one pipeline and 0.13 ms uploading a texture. Across 10,800 presentations the mean was 59.915 FPS. The last 2,400 frames on the map averaged 59.997 FPS with 2,400 DXGI changes over 2,400 refreshes. The three source save hashes matched.

**ASTC admission and refill at Rolla Koopa Derby entry (Windows 1.2.1, current).** Six separate launches used identical copies of the native library and 1,298 pipeline recipes from that run, plus the pre-course texture histories (515 ASTC and 232 small block fingerprints). The driver cache was left intact. Runs used the three policies below in order and then in reverse. The measured frame had 344 draws, 54 uploads and no new pipelines. The entry window covers frames 1,201 through 2,040. A duplicate refill counts a repeated speculative enqueue of the same serial within the window.

| Policy | Draw frame (ms) | Entry FPS | Misses among 29 large ASTC samples | Duplicate refills |
| --- | --- | --- | --- | --- |
| Original | 114.86 / 83.55 | 59.509 / 59.717 | 9 at 512 and 1 at 1536 | 3 / 6 |
| Reserve for pending releases | 75.97 / 82.41 | 59.855 / 59.793 | 9 at 512 and 1 at 1024 | 3 / 3 |
| Also admit 512-square candidates | 62.10 / 59.69 | 59.788 / 59.926 | 3 at 1024 | 90 / 84 |

The 1536-square image had been queued more than 200 frames before the draw in two original traces. Smaller candidates repeatedly used the space released by earlier copies. Giving pending releases priority moved the remaining miss to a 1024-square image. Pausing speculative refills only on presentations with evictions still produced 116 duplicates. A trial with another 4 times 1,048,576 base pixels available hit all 29 images in 29.12 ms. Small images useful to the draw had needed up to two speculative refills. The [retained policy](../../../peanuts-docs/reference/rendering.md#deferred-astc-images-skipped-when-staging-space-returns-gradually) uses this extra headroom and limits repeated speculative refill of small images.

Four runs on one binary used the original and new policies in alternating pairs. All used the same pipeline and pre-course texture histories as above. Hits count nine 512-square, nineteen 1024-square and one 1536-square image. The entry interval count excludes the interval after each capture and uses a 24 ms threshold. Peak private bytes were sampled every half second.

| Policy | Draw frame (ms) | Texture allocation / upload (ms) | Hits | Entry FPS | Long intervals | Duplicate refills | Peak private MiB |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Off | 105.08 | 23.16 / 61.58 | 19 | 59.646 | 4 | 5 | 5,563 |
| On | 28.96 | 2.58 / 5.28 | 29 | 59.932 | 4 | 68 | 5,570 |
| On | 33.60 | 3.71 / 6.55 | 29 | 60.009 | 4 | 67 | 5,587 |
| Off | 95.48 | 14.45 / 57.63 | 19 | 59.712 | 3 | 4 | 5,471 |

The largest entry stall improved at the expense of additional speculative work. There was no consistent reduction in the number of long intervals. The entry window still includes frames over the 16.67 ms budget.

Two installed v28 runs with 1,298 pipelines, 580 ASTC fingerprints and 262 block fingerprints cleared the course and returned to the map. Both averaged 60.000 FPS over frames 2,041 through 5,040 with 3,000 DXGI changes in 3,000 refreshes. The subset from 2,401 through 5,040 had no intermediate captures, averaged 59.999 and 60.001 FPS and had no intervals at least 24 ms. The complete 10,800-presentation means were 59.867 and 59.903 FPS with 34 and 24 non-capture intervals of at least 24 ms. The earlier v27 map run used a different history and had a slightly higher overall mean. The first v28 run peaked at 61.20 ms including 49.93 ms of address wait on startup. The second peaked at 62.08 ms including 49.02 ms building a pipeline on return. The two final 2,400-frame windows averaged 59.993 and 59.992 FPS with all 2,400 changes observed in each. Each traversal preserved the three source save hashes.

Copies of both cleared saves reloaded at the completion marker. The second reload used a separate expanded history with all five newly observed states, 1,303 in total. Frames 1,201 through 1,800 averaged 59.988 FPS in both reloads with no non-capture intervals at least 24 ms. Both preserved the source save hashes. The expanded preset has only been tested through map reload. First encounters, startup and scene transitions remain open.

**Northern path and Rolla Koopa Derby (Windows 1.2.1, current).** A copy of the Bulrush clear used ten flower coins to remove the rock. During frames 2,041 through 3,000 the first visit averaged 58.352 FPS with five non-capture intervals at least 24 ms. The 112.30 and 177.63 ms intervals included 96.93 and 166.30 ms in pipeline creation and lookups. A repeat from the same save with 18 more pipeline recipes averaged 60.002 FPS with no such intervals. The unlocked path survived a save reload. The northern map averaged 59.996 FPS over frames 1,321 through 2,400.

On the first visit to Rolla Koopa Derby, a 344-draw frame with 54 uploads took 477.37 ms including 125.11 ms allocating sampled textures and 300.51 ms uploading. The next frame took 139.89 ms including 121.01 ms in pipeline creation and lookups. With learned history the 344-draw frame took 29.13 ms including 3.07 and 5.46 ms allocating and uploading. There were 35 completed background copies versus six on the first visit. Driver cache effects were not isolated. The first traversal averaged 59.862 FPS over frames 2,041 through 5,040 with nine non-capture intervals at least 24 ms. It reached the flag and returned to the map. Two new pipeline groups on the return took 102.41 and 90.19 ms. The full 10,800 presentations averaged 59.719 FPS.

**Rolla Koopa Derby entry with no course texture history (Windows 1.2.1, current).** Eight fresh processes used separate copies of the unlocked save, 1,282 pipeline records, 515 ASTC fingerprints and 232 small block fingerprints. All compared the 344-draw frame with 54 uploads and 58 library hits. The original policy and admission-only experiment ran in opposite orders on two builds. Later builds also traced actual samples. The driver and OS file caches were left intact.

| Policy | Frame time (ms) | Upload time (ms) | Validated 1024x1024 images out of 19 |
| --- | --- | --- | --- |
| Original | 375.78 / 288.89 | 245.04 / 210.15 | Untraced / 3 |
| Independent admission only | 330.25 / 427.20 | 237.16 / 284.30 | Untraced / 0 |
| Also release staging early | 172.47 / 222.01 | 124.69 / 144.57 | 11 / 11 |
| Also [retain evicted sources](../../../peanuts-docs/reference/rendering.md#medium-astc-textures-evicted-before-first-use-on-windows) | 116.88 / 96.53 | 66.48 / 57.54 | 19 / 19 |

The last two runs restored eight and eleven of the 19 images from deferred sources. Both still decoded a 1536x1536 image on the draw path. Over entry frames 1,201 through 2,040 they averaged 59.651 and 59.722 FPS with six and seven non-capture intervals of at least 24 ms. The original runs had nine and three. The worst frame improved while short stalls remained.

The installed build with full history (1,282 pipelines, 570 ASTC and 262 small block fingerprints) cleared the course and returned to the map. Its 344-draw entry frame took 37.44 ms. The repeat over frames 2,041 through 5,040 averaged 59.982 FPS. DXGI saw 2,995 changes over 3,001 refreshes with five unobserved IDs and one extra refresh between consecutive IDs. Its one non-capture interval of at least 24 ms included 22.02 ms waiting on an address. The 10,800-frame mean was 59.837 FPS with 34 such intervals. Peak time was 96.57 ms on the starting map. These runs differ in learned history and movement. The repeat added two pipeline recipes and four ASTC fingerprints. Reloading a copy of the cleared save preserved the completion marker. Frames 1,201 through 1,800 averaged 59.995 FPS. All source save hashes matched before and after each launch.

The final map preset keeps all 1,284 pipeline records and 574 ASTC and 262 small block fingerprints. Four fresh executable copies ran 2,400 frames each from the same unlocked save. The original order peaked at 86.2 ms. Prioritizing two recurring foreground lookups shifted the stall to a third map pipeline, peaking at 107.0 ms. With all three moved forward, peaks were 48.5 and 41.7 ms. The four runs averaged 59.499, 59.536, 59.609 and 59.750 FPS with 27, 26, 18 and 22 non-capture intervals of at least 24 ms. Only the first draw still claimed a slow history lookup on both final runs. Driver state was not reset. This order has been checked through course entry. The longer traversal above used the earlier order.

**Pipeline history backlog at Bulrush entry (Windows 1.2.1, current).** Eight 2,400-presentation launches on an eight-logical-processor device used fresh executable names, the same 1,208 recipes and native library, and separate copies of the post-practice save. Fresh names do not guarantee a cold driver cache. The first build compared one worker with three at normal priority in reverse order on the repeat. The second tested one and two below-normal helpers in the same order. [Warmup queue timing](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay) identified 34 and 24 slow foreground hits in the single-worker runs. In the first run, replay spent 590.15 ms on 17 of these through frame 1,200, with up to 559 jobs still queued after a lookup.

| History helpers | 318-draw entry frame (ms) | Whole run FPS | Non-capture intervals at least 24 ms | At least 50 ms | Peak (ms) |
| --- | --- | --- | --- | --- | --- |
| None | 351.70 / 221.06 | 57.916 / 58.703 | 32 / 30 | 12 / 10 | 352.01 / 221.08 |
| Two normal | 27.12 / 26.80 | 59.226 / 59.598 | 54 / 42 | 5 / 2 | 73.18 / 92.66 |
| One below normal | 27.00 / 28.31 | 59.310 / 59.591 | 39 / 21 | 1 / 2 | 162.38 / 127.4 |
| Two below normal | 28.69 / 28.41 | 59.002 / 59.538 | 52 / 39 | 4 / 1 | 62.72 / 64.40 |

The real-time preset uses one below-normal helper. Both low-priority choices eliminated slow matching lookups in frames 1,321 through 2,040. One helper had fewer long intervals overall, though two reduced the worst startup stall. No run changed the source save hashes. Startup waits and the first encounter with unrecorded states remain open.

The installed build with the original order completed 10,800 presentations at 59.900 FPS. The 182.65 ms peak at frame 831 included foreground hits of 48.41 and 95.35 ms. Over frames 2,041 through 7,440, the course and finish averaged 60.001 FPS. DXGI observed 5,395 changes over 5,400 refreshes with five missing IDs. The only non-capture interval at least 24 ms was 32.05 ms at frame 7,105. The same two pipeline signatures were slow on the map in both earlier single-helper runs. Their zero-based positions were 1,133 and 1,135 in a history accumulated across several routes.

A separate history copy moved those two records behind the first graphics state. All 1,208 records were preserved. Three more 2,400-presentation runs used the new, original and new orders. Slow foreground hits numbered 1, 3 and 1. Peak non-capture intervals were 52.4, 127.1 and 75.2 ms. Host averages were 59.689, 59.689 and 59.714 FPS with 22, 20 and 22 non-capture intervals of at least 24 ms. The two map lookups stopped blocking on both repeats, though the overall count of long intervals did not improve. The installed ordered history also reloaded a copy of the cleared save with the completion flag visible. Frames 1,201 through 1,800 averaged 59.995 FPS with no non-capture intervals at least 24 ms. All three source save hashes matched after both traversal and reload.

**Graphics mutex contention during third-course entry (Windows 1.2.1, current).** A temporary lock probe clipped main-thread lock waits to presenter address waits of at least 4 ms ending in frames 1,321 through 2,040. In one launch, command registration spent 191.40 ms waiting and 0.27 ms holding the lock. After isolating command registration, crop and interval updates waited 178.87 and 37.06 ms. After isolating those updates as well, submission waited up to 70.43 ms for the renderer. With FIFO renderer handoff the longest measured submission wait was 5.95 ms. Shader registration then spent more time queued. These probes perturb scheduling and include separate launches. The retained [locking changes](../../../peanuts-docs/reference/rendering.md#windows-command-recording-stalls-during-resource-registration) also release the recording table before GPU execution.

Without the temporary probes, a same-session original-lock control reached its first 92-upload frame 405 presentations after the first course texture queue event. The installed new build took 410 presentations. Frames 1,321 through 2,040 averaged 59.59 and 59.92 FPS respectively, with 8 and 4 non-capture intervals of at least 24 ms. The peaks were 71.31 and 44.90 ms. The earlier 326 ms interval did not recur in the control, so its cause is still open.

The new build cleared the course and returned to the map with source save hashes unchanged. Frames 2,041 through 7,440 averaged 60.00 FPS with no non-capture intervals reaching 24 ms. DXGI observed 5,398 changes over 5,400 refreshes, with two unobserved present IDs. The complete 10,800-frame run averaged 59.987 FPS with 12 such intervals, peaking at 54.73 ms. A separate castle panorama regression at frames 1,441 through 3,120 averaged 59.96 FPS. All 1,680 busiest color passes used 1280x720. DXGI recorded one extra refresh between consecutive present IDs and two unobserved IDs. No non-capture interval reached 24 ms.

**Course entry page faults (Windows 1.2.1, open).** Even without retention, an entry frame took 163.01 ms, including 152.28 ms traced through the main thread to unclassified worker time. In a separate run, samples spanning a 98.44 ms address wait counted 14,944 process faults, 58.29 MiB of working set growth and 1.93 MiB of process reads. A working set watch grouped faults by instruction and 16 MiB range, counting groups of at least 16 per sample. Two adjacent guest heap initialization stores accounted for 27,932 faults from the map through early play. Alias and host allocations also contributed. The counts include demand-zero faults and do not measure time lost to paging. Three diagnostic runs with retention off averaged 59.996 FPS over presentations 2,041 through 3,120 with no non-capture interval reaching 24 ms.

**Second-course regression check after staging credit (current).** With array-only private copies, Piranha Plants on Parade averaged 60.00 host FPS with 6,356 observed changes over 6,360 refreshes in presentations 1,681 through 8,040. The 66 seconds without screenshots from 1,921 through 5,880 again had 3,960 changes over 3,960 refreshes. The last 1,200 map presentations also had one change per refresh. The transition from 8,041 through 9,360 averaged 59.50 FPS with six non-capture intervals of at least 24 ms. The 2D copy experiment matched the capture-free interval and stable map but the transition averaged 58.97 FPS with 16 such intervals. It reached the flagpole texture registration 337 presentations earlier, so the fixed windows differ in scene content. Both runs cleared the course and reloaded the four-seed map on separate copies through 1,800 with all three save files unchanged by SHA-256. The launcher retains the array-only setting. To test 2D copies set `DM_D3D12_PREFETCH_ARRAY_COPIES=2` before starting the launcher.

After removing the experimental uniform cache, the Windows replay again entered Piranha Plants on Parade with the sampled view cache, 60 Hz DXGI pacing, deferred present copy and seeded pipeline library enabled. Red Yoshi ran and jumped across the note blocks and collected three coins. The final 120-presentation window had a host mean of 17.36 ms and P95 of 18.53 ms, with 116 observed display changes over 124 refreshes. The run used a copied two-seed save and ended at 4,680 presentations with a clean error log.

With the real-time clock, early submissions and the persistent cache enabled, a copied two-seed save reached Piranha Plants on Parade. Red Yoshi traversed note blocks and pipes and collected three coins. One late 120-presentation window measured P50 17.10 ms, P95 19.79 ms and a mean of 18.11 ms. The scripted run ended after 13,440 total presentations with a clean error log. This earlier run stopped before the song. The later Red Yoshi run above completed the course.

### Android real-time FPS on 1.2.1

The Android profile defaults to 60 FPS and offers Game owned plus 20/30/40/45/60/90/120. Numeric targets use the measured frame duration, so a higher target does not intentionally speed up the game. Actual performance depends on the scene. Game owned requires restart and keeps the original interval-based timing. This reviewed plan requires the exact 1.2.1 main build; it is not applied to other game versions.

The clock derives from [MacNativeGames' Wonder implementation](https://github.com/ly05010419/MacNativeGames/blob/f7fda5e32a532e5101fee10c2a1fb5c207d6056c/games/wonder/runtime/game_patches_wonder.c), pinned at `f7fda5e32a532e5101fee10c2a1fb5c207d6056c`, under the [MIT notice](FPS-LICENSE.txt). Both nine-word blocks at `main+0xc5a28` and `main+0xc5a8c` match the owned main exactly. The loader validates all original words before changes and relocates reads to an auxiliary data page. Each present publishes a single atomic 64-bit pair: elapsed seconds multiplied by 60, and elapsed seconds. Five-frame averaging smooths hitches; samples below 1 ms or above 250 ms reset the averaging window, and the averaged step is bounded at 1/15 second. The NVN host supplies interval 1. Original game, pack and save files are unchanged.

This does not copy the older 1.0.1 static 120 FPS constants or its manual dialogue/cutscene cheat toggles. The real-time clock has a different mechanism; complete dialogue, Wonder-effect, musical-level and Bowser coverage remains open. All 18 sites match the owned binary. Focused checks pass, including both branch blocks executed in an Android ARM64 fixture at all six requested rates and a 120 target with 60 actual frames adding up to real time. A bounded Turnip run reached roughly 118–119 FPS on title/character selection, then lost foreground; course and dialogue correctness are not established.


- **Current:** 60 fps with a dynamic present interval. The game times every frame (`main+0xcfd24`); after a frame that ran past one vertical sync it sets present interval 2 for the next frame and sets its own time step to the interval (a float at `main+0x36ceff0`), so that frame catches up 2/60 s (Mario 1.2.1 on the iPhone). A user's 2-minute iPhone session switched 123 times, mostly for one frame.
- **Resolved:** in `display` mode those frames were shown for 16.7 ms and the game visibly jumped ahead ("sometimes the speed increases when jumping"). In `game` mode (the default since 2026-10-15) the display link keeps a frame whose period is over 25 ms on screen for its whole period (`g_link_hold_until` in `nvn_mtl.m`), and the 30 fps target waits until interval 2 has held for a full second (`nvn_game_fps` in `hle_nvn.c`), so one-frame switches no longer flip the display-link mode. `DM_TEST_PRESENT_LAG=90,30` (30 ms before every 90th present) makes Mario do this on the Mac; run it with `DM_WINDOW=1` to get the display link.
- `core_preempt` stays off: with it Mario's loader threads waited for busy decompression threads and its first frame moved from 0.6 to 2.9 s. The shared [wake-triggered handoff](../../../peanuts-docs/reference/threads.md#same-core-wake-handoffs) applies with it off: a 2026-10-26 boot smoke check reached the first frame in 1.36–1.56 s versus 1.31–1.50 s with the old host (three fresh saves each, no current shader libraries; this checks startup scheduling, not rendering performance). Logs are in the NSP work folder's `wake-handoff-check/`.
- The precise `SleepThread` (`sleep_precise`, found on Metroid Dread) took Mario's frame-time p95 from 19.7 to 18.4 ms.
- The spin-wait rewrite finds 175 loops in `main`; the store rule added one more in each build.

## Rendering

Game-specific findings; the general host changes they led to are listed under [Found on this game](#found-on-this-game).

- **Resolved: tall blue / textured panels flickering over the fountain.** Mario writes the same uniform slot twice in a row each frame (4 bytes of −1, then 16 bytes of wave coefficients). Without an intra-encoder barrier the writes occasionally landed in reverse order, the fountain's GPU wave simulation (a 512×1 RGBA16F texture, render → copy back → splash pass every frame) ran with −1 as its self coefficient, diverged to ±65504, and its vertex shader pushed the water surface to the top of the screen. How it was found ([05, Intermittent rendering glitches](../../../peanuts-docs/agents/05-debugging.md#intermittent-rendering-glitches)): screenshots of frames 4430–4590 scored by a metric tuned to the glitch (long vertical straight edges in a sky region: ≈1.0 against ≈0.3), a control run, `DM_NVN_SKIP_FS` bisection, `DM_NVN_CBDUMP` showing byte-identical inputs, then `DM_NVN_T2T_TRACE` and a numpy re-implementation of the shader step: a coefficient of −1 instead of 1.81 explained every bad texel. `DM_NVN_BLIT_ORDER=0` reproduces it.
- **Resolved: the whole picture darker and more saturated (Mac and iPhone).** Mario's last pass writes the `RGBA8` swapchain texture through an `RGBA8_SRGB` view (`TextureViewSetFormat` 0x38 on a 0x25 texture); the host attached the base texture and stored the linear values unencoded (against a Switch screenshot, 0.55 → 0.26, 0.75 → 0.52). It is the only such view, 1 of 80 passes in a course frame.
- **Resolved: menus and dialogue boxes with no text.** Glyphs are rasterized on the CPU into a linear 2048×8192 R8 texture (flags IMAGE | LINEAR) in a CPU-visible pool; the font atlas is sampled with the swizzle (1, 1, 1, R), without which glyphs were white boxes.
- **Resolved: a black sky.** Four 64×1 RGBA16F sky colour ramps are CPU-written linear textures.
- **Resolved: a black band and flicker (iPhone; Mac runs of the scene looked clean).** Mario writes the byte 1 at `NVNcommandBuffer` +0x10 (`main+0x4da5c`, `main+0xb8dec`), which was the low byte of the host's `end`. Each write shrank the 512-byte material setup blocks, their recordings overflowed into host segments, `GetCommandMemoryUsed` returned 0, the game marked the setups empty and skipped calling them, and draws ran with the previous draw's vertex buffers (out-of-range vertices, NaN). `cmd_t` now reserves the byte (`nvn_flag10`).
- `NVNprogram` is smaller in Mario than the 0xC0 bytes in `nvn.h`: a 168-byte host record corrupted the next object (a crash in SHA-256 on the code address 0x16300), so `prog_t` stays 112 bytes.
- Mario calls `nvnProgramSetShaders` for some programs with a code address not yet mapped, so such a stage is hashed at its first draw.
- Its transient render targets are new texture objects every frame over the same storage, never finalized; without sharing host textures by `(pool, offset, description)` they leaked about 13 MB a frame.
- 8-bit index buffers in its full-screen passes and final copy; scissored zero clears of sub-rectangles of small targets (pyramid levels packed into 480×272, 256×256 and 64×36 targets); a depth clear scissored outside a pass, which the host still clears whole (`depth-stencil clear with a scissor or partial stencil mask, cleared whole`).
- Its 4×4 fallback textures (black, white, transparent, red) are filled with `nvnTextureWriteTexels`; since they upload from guest memory, materials that sample the default white texture got slightly brighter.
- **Resolved: flickering black and neon green 16×16 blocks in courses and dialogue (Mac: Apple M6, v0 and 1.2.1; Apple M1, 1.2.1, [seedds/nxnative#377](https://github.com/seedds/nxnative/issues/377)).** Black or (0, 252, 0), aligned to the 16-pixel grid, sometimes only part of a tile; most visible on the speech bubbles (edges, corners, between words), also in the lower left of the first course; title screen and menus clean. Two full-screen passes sample the 1920×1080 RG11B10F scene they render into (`a7e5c6fd501cf21f`, blended, from `GameAglShader`; `22a61cb1ec732aef`, agl's `agl_technique_pfx`), the same keys in v0 and 1.2.1; with both snapshotted the 1.2.1 log names only these two (`ser=4190`, format 92), 2 snapshots a frame. Screenshots counted by a detector of solid grid-aligned tiles that differ from their surroundings and from the same tile in the screenshots before and after: v0, the first course's opening dialogue, with `DM_NVN_FB_SNAP=0` 6 of 160 screenshots, with `DM_NVN_FB_SNAP=all` 0 of 80, with only these two keys 0 of 120, and 0 of 150 with them in the profile; 1.2.1 from #377's save, the Poplin's dialogue in the Badge House (route in [Mac routes](#mac-routes)), 23 of 158 with `DM_NVN_FB_SNAP=0` (22 black and 4 green tiles) and 0 of 158 with the profile. The two snapshots cost about 0.05 ms of submit and 0.3 ms of GPU time a frame there (GPU p50 3.95 → 4.27 ms); snapshotting every shader instead raised submit time from 1.4 to 4.0 ms. The iPhone had shown no magenta blocks from them. The profile listed both in a `feedback_snap` key until the host found such draws itself ([Same-pass feedback read through a snapshot](../../../peanuts-docs/reference/rendering.md#same-pass-feedback-read-through-a-snapshot): both write the attachment they sample): on 2026-10-30 (Apple M6, 1.2.1, the opening course from a fresh save, screenshots every 8 frames from frame 2,400) the same detector found blocks in 4 of 97 screenshots with `DM_NVN_FB_SNAP=0` and in 0 of 160 without a list, the log naming these two shaders.
- Uniform updates inside a pass: attachment loads and stores unchanged by the deferred updates (its updates already covered what the draws read).
- It ships agl's BC4 block encoder `0544282c162305db` (the shader Tears of the Kingdom draws into a BC4 3D texture).
- Mario keeps NVN's GL depth mode (near = −w).

## Shaders

- 12,811 shaders in v0 and 16,268 across both versions; 16,266 compile. In v0 the main `bfsha` held only 4,888 of the 12,811.
- **Resolved (2026-11-13): an Android pack stopped with "the dump's shaders lack 3451 of the 16268".** Each version's RomFS has its own build of the shader archives (`Shader/SecredUber.Product.100.product.Nin_NX_NVN.bfsha.zs`: 5,680,494 bytes in v0, 5,677,524 in 1.2.1), and the map is their union: 12,811 keys in v0, 12,817 in 1.2.1, 9,360 in both, none outside them. `pack_android.py` splits only the version it packs, so a dump of either version lacked the other's keys. `shader_optional.tsv` now names them (made from a v0 and a 1.2.1 split of the same dump); a 1.2.1 split then lists its 3,451 in `_absent.tsv` and the library leaves them out. The targeted split is not taken for this profile (its map names `/v327680/…` sources), so the split reads every RomFS file: about 75 s on a PC.
- Containers: `Shader/*.bfsha` (BNSH), `Lib/agl/*.sarc` + `Shader/Secred.sarc` (agl BAHS `sharcb`), `Effect/*.esetb` (BNSH), `Layout/*.blarc` (BNSH) and two BNSH inside `main`. Groups in `game.tsv` (`SecredUber`, `agl`, `effect`, `layout`).
- Texture handles at `0x20 + 8 × slot` (the docs call it "Mario's binding layout"). 38% of texture reads go through handles stored in the game's uniform buffers (`fp_t_cb7_2A`: word 0x2A of c[7] = uniform slot 4), the binding kinds `tex_ubo` / `samp_ubo`.
- Many shaders share a control section and differ in code, so keys hash both.
- All 71 compute shaders have a header (magic `0x12345679`) and zero padding, instructions at +0x100. Fed from +0x30 at first, 12 compute shaders (particles, post effects) translated into an endless loop that hung the GPU at the first gameplay scene.
- 2 agl post-effect compute shaders still produce SPIR-V that SPIRV-Cross cannot parse (7 before the compute start-offset fix).
- Integer vertex inputs: 529 of 4,854 vertex shaders are re-translated with `uint` inputs (skinned models read bone indices as integer bits; without it every character was stretched into streaks).
- Pairs: 331 of 9,043 vertex / pixel pairs failed to link before `vs_pad` (the opening course used none of them; later levels did, about 11,500 failed builds in one 11-minute session). The offline link check: 8,712 linked / 331 failed before, 9,043 / 0 after, 14,603 / 0 for the v0 + 1.2.1 tables.
- Vertex format `RGB10A2SN` (0x69) → `MTLVertexFormatInt1010102Normalized`.

### Offline pipeline archive probe

**Current: Mac build evidence; device acceptance open.** [PR #653](https://github.com/seedds/nxnative/pull/653) reports a `pso_offline.py --gpu g19p` probe of the contributor's Wonder shader build on an Apple M2 Pro with toolchain `metalfe-32023.922`: 3,698 pairs gave 3,697 bases in a 67 MB archive, built in 113 s including 27.5 s of planning. One layer-writing pair was left to the device; no pair declared function constants. Opening the archive on an iPhone, hybrid rendering, cold preparation time, steady GPU time and peak device memory remain unmeasured. Wonder's `pso_mtl4` default remains off pending device acceptance.

## Audio

- The `sdk` carries the audio renderer (SDK 16): the host switches it to CPU rendering with manual execution and drives it from a guest thread, no IPC ([Running the SDK's own renderer on the CPU](../../../peanuts-docs/reference/audio.md#running-the-sdks-own-renderer-on-the-cpu)).
- **Resolved:** Mario updates the renderer twice in a row at start-up; with a real audio device the first frame came after both, and the light limiter later crashed on a null state pointer (`ApplyLightLimiterEffect`, `sdk+0x228494`). The `AudioRenderSystem::Update` hook renders a catch-up frame first when nothing was rendered since the last update.

## Services and survey

- `main` imported 1,107 symbols, 692 of which D2R never imported (`nn::audio` 197, `nn::hid` 48); 172 of the host's 186 hook names then existed in its `sdk`. Its SVC set was a subset of D2R's.
- NVN entry points: the loader (`main+0x1070910`) calls `GetProcAddress` per name and stores through the GOT (`nvn_slots_got.py`). It fetched 534 functions and called 236; 79 were new to the host (CommandBuffer 31, Texture 15, Buffer 10, Sampler 10).
- Its device setup checks `nvnDeviceGetInteger(API_MAJOR/MINOR)` and returns silently on a failed check.
- Files: `System/Resource/ResourceSizeTable.*.rsizetable` (RESTBL), `Font/*.bfarc`, `Mals/<Region><lang>.sarc`, `Voice/Resource/<Region><lang>`; `*.zs` is plain zstd with no dictionary; BYML version 7.
- Fonts: SDK 16 and `main` imports `ScalableFontEngineHelper::Decode`, so the shared font is served as BFTTF (marker + size + TTF). Controller-button icons in text come from the Nintendo-extension font (`GameMsg/Key.msbt`: U+E0E0–E0F0, U+E0AB–E0AE, U+E090–E097, U+E100/E101), served from `make_ext_font.py`'s `nintendo_ext.ttf`.
- **Resolved:** a crash indexing a per-core table with index −2 in Mario's font engine (`main+0x107dbc0`): threads created with ideal core −2 now resolve to the process default core.
- Focus handling mode 2 (focus notifications are sent). Mario never throws C++ exceptions.
- Ghidra: `main` (28 MB) took about 35 minutes to analyse, 138k functions.

<!-- PEANUTS begin: picture shapes -->
## Picture shapes (Android)

**Untested.** Game settings › Display offers **Fill the screen** on 1.2.1 through 1 `aspect_plan` row that nobody has seen on a device (the game is not in `peanuts/aspect-tested.tsv`, and the Fill choice says so). They are every place this build's main has the packed 1920x1080 sizes in code and the 16/9 float words, from a scan of the code on 2026-11-21 with each expected word read on the pack; no community patch stands behind them. With Fill the 3D view may follow the screen, the HUD and menus may not, or the game may draw wrongly or not start. Fit and Stretch are unchanged. Open: every screen, at any shape.

<!-- PEANUTS end -->

## Mac routes

- `DM_KEYS="12:A,14:A,20:A,26:A,32:A"` reaches the opening course.
- Frame capture and replay ([development.md](../../../peanuts-docs/development/development.md#frame-capture-and-replay)): with that route, `DM_NVN_CAPTURE=3000:1:<file>` (Toadette's welcome dialogue on the opening course; 873 regions, 257 MB) replays bit for bit in 8 fresh replays of 8 (2026-10-29, M4 Pro); only counter reports differ in the pools. `DM_DETCLOCK` cannot be used for it: the game stops presenting at about frame 150, waiting for guest time.
- v0 with a fresh save, step by step through `DM_CTL`: `L+R~0.3` at the title, then `A` (New Game), `A` (one player), `LUp~0.2` and `A` (a character), `A` (OK); about 15 s later the course's opening dialogue, where `shot` lines every 0.35 s gave the black-block counts in [Rendering](#rendering).
- 1.2.1 from [#377](https://github.com/seedds/nxnative/issues/377)'s save (World 1, at the Badge House on the map), through `DM_CTL` from about 35 s after start: `L+R~0.3`, `A` (the user), `A` (one player), `A` (Mario), `A` (OK); on the map `A` enters the Badge House, then `LLeft~0.8` and `LRight~0.9`, and the Poplin's dialogue opens; screenshots every 0.3 s there gave the 1.2.1 counts.

## Found on this game

- Windows ARM64 shader loading: [repeated shader binding metadata reads](../../../peanuts-docs/reference/rendering.md#repeated-windows-shader-binding-metadata-reads).

- Challenge entry tested [sharing processors of the preferred efficiency class](../../../peanuts-docs/reference/threads.md#windows-guest-workers-inherit-the-lowest-numbered-host-cores).
- Challenge reload used [graphics lock timing in producer chains](../../../peanuts-docs/reference/threads.md#windows-address-arbitration-scans-the-guest-heap).
- Map and challenge entry exposed [small foreground sampled texture allocations](../../../peanuts-docs/reference/rendering.md#small-windows-sampled-texture-allocations-during-recording).
- Parachute Cap I exposed [a learned BC image rejected by the Windows prefetch budget](../../../peanuts-docs/reference/rendering.md#learned-bc-image-rejected-by-the-windows-prefetch-budget).
- Parachute Cap I exposed [first foreground ASTC context allocation](../../../peanuts-docs/reference/rendering.md#first-foreground-astc-decode-after-windows-prefetch).
- World map entry exposed [small ASTC decodes on the foreground thread](../../../peanuts-docs/reference/rendering.md#small-astc-textures-decoded-during-windows-draws).
- Rolla Koopa Derby exposed [incremental ASTC staging releases](../../../peanuts-docs/reference/rendering.md#deferred-astc-images-skipped-when-staging-space-returns-gradually).
- Rolla Koopa Derby exposed [medium ASTC eviction before first use](../../../peanuts-docs/reference/rendering.md#medium-astc-textures-evicted-before-first-use-on-windows).
- Bulrush Coming Through! exposed [Windows texture upload stalls](../../../peanuts-docs/reference/rendering.md#windows-texture-uploads-stall-on-staging-allocation).
- Third-course entry exposed [Windows command recording stalls during resource registration](../../../peanuts-docs/reference/rendering.md#windows-command-recording-stalls-during-resource-registration).
- The castle color pass benefited from [early depth tests for read-only pixel storage](../../../peanuts-docs/reference/rendering.md#early-depth-tests-for-read-only-pixel-storage-on-windows).
- Windows castle panorama used [cross-frame packed vertex reuse](../../../peanuts-docs/reference/rendering.md#vertex-draw-bases-and-storage-buffers-in-windows-dxil).
- Badge House and Parachute Cap practice on Windows ARM64 used [unaligned NVN vertex attributes](../../../peanuts-docs/reference/rendering.md#unaligned-nvn-vertex-attributes-on-windows).
- Windows ARM64 startup: [virtual address memory](../../../peanuts-docs/reference/memory.md#virtual-address-memory-on-windows-arm64), [CPU boost requests](../../../peanuts-docs/reference/services.md#cpu-boost-requests-during-windows-sdk-startup), [display VSync events](../../../peanuts-docs/reference/services.md#display-vsync-events-on-windows) and [large guest entry frames](../../../peanuts-docs/reference/threads.md#large-guest-entry-frames-on-windows).
- Windows ARM64 startup hang in `Set Keycodes`: [repeated NSO constructors](../../../peanuts-docs/reference/rewriter.md#repeated-nso-constructors-on-windows).
- Windows ARM64 worker startup: [SDK stack bounds](../../../peanuts-docs/reference/threads.md#sdk-stack-bounds-on-windows).
- Windows ARM64 graphics startup: [display textures as swap-chain sources](../../../peanuts-docs/reference/rendering.md#nvn-display-textures-as-windows-swap-chain-sources) and [NVN timestamp reports](../../../peanuts-docs/reference/rendering.md#nvn-timestamp-reports-on-windows).
- Windows ARM64 first scene: [child command lists](../../../peanuts-docs/reference/rendering.md#nvn-child-command-lists-on-windows), [attachment formats and window crop](../../../peanuts-docs/reference/rendering.md#nvn-attachment-formats-and-window-crop-on-windows), [blend state per attachment](../../../peanuts-docs/reference/rendering.md#nvn-blend-state-per-attachment-on-windows) and [shader stage masks](../../../peanuts-docs/reference/rendering.md#nvn-shader-stage-masks-on-windows).
- Windows ARM64 settings and time services: [SDK language comparisons](../../../peanuts-docs/reference/services.md#sdk-language-comparisons-on-windows) and [time zone location](../../../peanuts-docs/reference/services.md#time-zone-location-on-windows).
- Windows ARM64 indexed startup draws: [eight-bit index buffers](../../../peanuts-docs/reference/rendering.md#eight-bit-nvn-index-buffers-on-windows).
- Windows ARM64 startup textures: [sampled ASTC textures](../../../peanuts-docs/reference/rendering.md#sampled-astc-textures-on-windows).
- Windows ARM64 shader linkage: [register alignment between graphics stages](../../../peanuts-docs/reference/rendering.md#register-alignment-between-windows-graphics-shader-stages).
- Windows ARM64 local-user setup: [qualified-user enumeration](../../../peanuts-docs/reference/services.md#qualified-local-users-on-windows).
- Windows ARM64 point-sprite programs: [point sprites in DXIL](../../../peanuts-docs/reference/rendering.md#point-sprites-in-windows-dxil).
- Windows ARM64 environment map and depth setup: [mip and slice render targets](../../../peanuts-docs/reference/rendering.md#mip-and-slice-render-targets-on-windows).
- Windows ARM64 consecutive draws: [repeated attachment feedback](../../../peanuts-docs/reference/rendering.md#repeated-attachment-feedback-on-windows).
- Windows ARM64 linear texture scans: [write tracking](../../../peanuts-docs/reference/rendering.md#repeated-scans-of-cpu-visible-linear-textures-on-windows).
- Windows ARM64 map recording time: [small shader storage uploads](../../../peanuts-docs/reference/rendering.md#small-shader-storage-uploads-on-windows).
- Windows ARM64 postprocessing and vertex draws: [texture handles in uniform buffers](../../../peanuts-docs/reference/rendering.md#nvn-texture-handles-in-uniform-buffers-on-windows) and [vertex draw bases and storage buffers](../../../peanuts-docs/reference/rendering.md#vertex-draw-bases-and-storage-buffers-in-windows-dxil).
- Windows ARM64 opening area device reset: [reflected texture view dimensions](../../../peanuts-docs/reference/rendering.md#reflected-texture-view-dimensions-on-windows) and [dynamically indexed guest constants](../../../peanuts-docs/reference/rendering.md#dynamically-indexed-guest-constants-on-windows). The DRED trace identified SecredUber fragment shaders `c1044499387cbc27` and `04cc0b856d3bd324` that read a light count from a 45,056-byte bound range. With both binding changes and default DRED settings, a fresh save passed the previous reset points and continued beyond frame 2,370.
- Windows ARM64 opening area frame time: [descriptor and attachment churn](../../../peanuts-docs/reference/rendering.md#descriptor-and-attachment-churn-during-windows-replay).
- Windows ARM64 third-course depth allocation bursts: [live depth storage aliases](../../../peanuts-docs/reference/rendering.md#live-depth-storage-aliases-on-windows).
- Windows ARM64 first-course frame time: [short-lived color target allocations](../../../peanuts-docs/reference/rendering.md#short-lived-color-target-allocations-on-windows).
- Windows ARM64 first-course CPU and GPU overlap: [early submission](../../../peanuts-docs/reference/rendering.md#cpu-recording-serializes-with-gpu-replay-on-windows).
- Windows ARM64 higher presentation rates: [a verified real-time frame clock](../../../peanuts-docs/reference/rendering.md#real-time-game-timing-above-a-two-refresh-interval-on-windows).
- Windows ARM64 first-course movement and Bulrush history backlog: [graphics pipeline compilation](../../../peanuts-docs/reference/rendering.md#graphics-pipeline-compilation-stalls-windows-gameplay).
- Windows ARM64 exit after the opening cinematic: [immediate play report transmission](../../../peanuts-docs/reference/services.md#immediate-play-report-transmission-on-windows).
- Windows ARM64 map load: the opening cinematic committed a save, then map rendering selected a 1280×720 `RG16F` attachment. After adding the format, the test save restarted directly at the map and accepted navigation to the first course. [Native attachment formats](../../../peanuts-docs/reference/rendering.md#mip-and-slice-render-targets-on-windows)
- Windows ARM64 black title screen: [the full-screen quad and clip depth](../../../peanuts-docs/reference/rendering.md#the-windows-compositor-clips-an-nvn-full-screen-quad).
- Windows ARM64 scene loading: [reflected compute dispatch](../../../peanuts-docs/reference/rendering.md#reflected-nvn-compute-dispatch-on-windows). The first course uses effect compute shader `e71b83a9e5dbc57b` with four writable storage bindings and four sampled textures.
- Windows ARM64 shader build: [physical storage writes](../../../peanuts-docs/reference/rendering.md#physical-storage-writes-in-windows-dxil).
- Windows ARM64 presentation delay: [DXGI frame intervals stall the present copy](../../../peanuts-docs/reference/rendering.md#dxgi-frame-intervals-stall-the-windows-present-copy).
- Windows ARM64 controller prompt: [L/R controller assignment](../../../peanuts-docs/reference/services.md#lr-controller-assignment-on-windows) and [the SDK vibration batch](../../../peanuts-docs/reference/services.md#vibration-values-flushed-by-the-sdks-vibration-graph).
- Windows ARM64 new game: [application save provisioning](../../../peanuts-docs/reference/services.md#application-save-provisioning-on-windows).

- [Version-specific pixel shaders in an Android build](../../../peanuts-docs/reference/shaders.md#other-versions-pixel-shaders-return-during-android-translation). <!-- PEANUTS -->
- [Version-specific pixel shaders in an Android build](../../../peanuts-docs/reference/shaders.md#other-versions-pixel-shaders-return-during-android-translation). <!-- PEANUTS -->

- **Resolved: button icons as "?" on Android** ("Press ? + ? to start"): [Button icons drawn as "?" on Android](../../../peanuts-docs/reference/services.md#button-icons-drawn-as--on-android).
- **One save file only:** its save files are per user, and a new one is made for a user the user selector offers without a save; the host had one user. [More than one user, each with a save of its own](../../../peanuts-docs/reference/services.md#more-than-one-user-each-with-a-save-of-its-own) (the launcher's Settings › Users); not yet checked in the game.

- [Offline pipeline archive missing for the device GPU](../../../peanuts-docs/reference/shaders.md#offline-pipeline-archive-missing-for-the-device-gpu): archive targets can follow profile metadata while iOS Metal 4 remains opt-in; [the probe above](#offline-pipeline-archive-probe) records the build evidence and open device checks.
General host changes first needed here; each applies to every game:

- **Resolved: Mac launcher metadata matches native defaults**: [A Mac front end's default settings change Metal execution paths](../../../peanuts-docs/reference/packing.md#a-mac-front-ends-default-settings-change-metal-execution-paths), found by metadata generation and source inspection; no gameplay measurement.
- [A capture refused after a change to the reflection structs](../../../peanuts-docs/reference/nvn-objects.md#a-capture-refused-after-a-change-to-the-reflection-structs).
- **zstd files inside a RomFS image** (`shader_split.py` `unzs`): [The zstd command given a path inside the image](../../../peanuts-docs/reference/packing.md#the-zstd-command-given-a-path-inside-the-image).
- **Function matching for opt-in cuts across updates**: [Function-matched cuts](../../../peanuts-docs/reference/rewriter.md#function-matched-cuts-for-unregistered-builds). Shared rewriter support first verified on Wonder; its heap workaround and enrollment have since been removed.
- **NVN on Metal basics** in [rendering.md](../../../peanuts-docs/reference/rendering.md): [8-bit index widening](../../../peanuts-docs/reference/rendering.md#8-bit-index-buffers), [texture swizzles](../../../peanuts-docs/reference/rendering.md#texture-swizzle-through-swizzled-metal-views) (`nvn_fmt_to_mtl`, `img_fit`), [format-changing render-target views](../../../peanuts-docs/reference/rendering.md#render-target-views-that-change-the-format) (`attach`, `present_raw_src`), [storage-shared transient targets](../../../peanuts-docs/reference/rendering.md#transient-render-targets-shared-by-storage), [inline uniform updates as in-order copies](../../../peanuts-docs/reference/rendering.md#inline-uniform-updates-as-ordered-gpu-copies) snapshotted at encode (`mtl_sub_update`), [CPU-written linear textures](../../../peanuts-docs/reference/nvn-objects.md#linear-textures-in-cpu-visible-pools) on the pool buffer (`tex_linear`), [integer vertex inputs](../../../peanuts-docs/reference/rendering.md#integer-vertex-inputs) (`int_inputs`, `vfmt_for_ct`), [intra-encoder barriers](../../../peanuts-docs/reference/rendering.md#metal-4-does-not-order-operations-inside-one-encoder) (`blit_buf`, `DM_NVN_BLIT_ORDER`), [zero-filled new textures](../../../peanuts-docs/reference/rendering.md#new-textures-start-as-zero) (`tex_zero_fill`), [scissored zero clears](../../../peanuts-docs/reference/rendering.md#scissored-colour-clears) (`clear_rect_zero`), [vertex output padding from shader pairs](../../../peanuts-docs/reference/shaders.md#pixel-shader-inputs-the-vertex-shader-does-not-write) (`vs_pad`, `shader_pairs.tsv`), [virtual pools aliased onto one physical pool](../../../peanuts-docs/reference/nvn-objects.md#virtual-memory-pools-mapped-onto-one-physical-pool).
- **Binding layout and handles in uniform buffers** (`NVN_RB_TEXU` / `NVN_RB_SAMPU`): [04, section 3](../../../peanuts-docs/agents/04-graphics.md#3-find-the-binding-layout-by-census); the compute code start: [Compute code with and without a header](../../../peanuts-docs/reference/shaders.md#compute-code-with-and-without-a-header).
- **The SDK's audio renderer in-process** and the catch-up frame between two updates: [Running the SDK's own renderer on the CPU](../../../peanuts-docs/reference/audio.md#running-the-sdks-own-renderer-on-the-cpu), [At least one rendered frame between two updates](../../../peanuts-docs/reference/audio.md#at-least-one-rendered-frame-between-two-updates).
- **Compact buffer bindings keep model heaps within their budgets**, **memory partition** (`mem_init`), **virtual NVN pools**: [Model heaps sized by command records](../../../peanuts-docs/reference/memory.md#model-heaps-sized-by-the-hosts-command-record-sizes), [Partitioning the guest block between alias region, stacks and heap](../../../peanuts-docs/reference/memory.md#partitioning-the-guest-block-between-alias-region-stacks-and-heap), [Virtual memory pools mapped onto one physical pool](../../../peanuts-docs/reference/nvn-objects.md#virtual-memory-pools-mapped-onto-one-physical-pool).
- **Update imports diffed before the first run**, **fixed-address code gated by `module_t.build_id`**, **BFTTF shared font** (`hle_sdk16.c`), **the extension font**, **`GetCommandMemoryUsed` counting host segments**, **`NVNcommandBuffer` +0x10** (`nvn_flag10`), **`prog_t` size**: [A game update imports SDK calls the base game did not](../../../peanuts-docs/reference/services.md#a-game-update-imports-sdk-calls-the-base-game-did-not), [Code inherited from another title at fixed addresses](../../../peanuts-docs/reference/services.md#code-inherited-from-another-title-at-fixed-addresses), [Shared font address: BFTTF header or bare TTF](../../../peanuts-docs/reference/services.md#shared-font-address-bfttf-header-or-bare-ttf), [Nintendo-extension glyphs for button icons](../../../peanuts-docs/reference/services.md#nintendo-extension-glyphs-for-button-icons), [What `GetCommandMemoryUsed` counts](../../../peanuts-docs/reference/nvn-objects.md#what-getcommandmemoryused-counts), [Inlined SDK code writes into `NVNcommandBuffer` +0x10](../../../peanuts-docs/reference/nvn-objects.md#inlined-sdk-code-writes-into-nvncommandbuffer-0x10), [Host records must fit the game's SDK object sizes](../../../peanuts-docs/reference/nvn-objects.md#host-records-must-fit-the-games-sdk-object-sizes).
- **Exclusive windows** (fall-through exit first, Mario had 82): [Exit stub order in exclusive windows](../../../peanuts-docs/reference/rewriter.md#exit-stub-order-in-exclusive-windows). **Ideal core −2**: [Ideal core −2 resolves to the process default core](../../../peanuts-docs/reference/threads.md#ideal-core-2-resolves-to-the-process-default-core).
- **Present-interval holds** (`g_link_hold_until`, `nvn_game_fps`): [Frames of a dynamic present interval held on screen and at the acquire](../../../peanuts-docs/reference/frame-rate.md#frames-of-a-dynamic-present-interval-held-on-screen-and-at-the-acquire).
- **Glitch detector before bisection**: [05, Intermittent rendering glitches](../../../peanuts-docs/agents/05-debugging.md#intermittent-rendering-glitches); **offline pipeline link check**: [05](../../../peanuts-docs/agents/05-debugging.md#offline-pipeline-link-check).

## Open

- On the Mac, Mario's menu and dialogue text render blank (fine on the iPhone), per development.md's known gaps.
- dm/games/README.md says the heap check turns "Wonder's 1.44 GB" request into a 0xc0000000 alias region; 03 says it asks for 1.47 GB, and the profile's alias region is 0xB8000000.
- Several addresses in 02 and 03 (`main+0x1070910`, `main+0x107dbc0`, `main+0x4da5c`, `main+0xb8dec`, `main+0xcfd24`, `main+0x36ceff0`) do not name their build; the present-interval ones are from 1.2.1.
- 2 agl post-effect compute shaders do not translate.
