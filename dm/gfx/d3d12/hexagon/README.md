# Experimental Hexagon v68 upscaling

This backend targets Windows ARM64 on SC8280X. It runs a small, single-frame
network on the Hexagon compute DSP's HVX vector units. It does not require
QNN, a Windows ML provider, or a driver change.

## Build and run

Use the regular Windows ARM64 build with the additional
`-HexagonSdk $env:HEXAGON_SDK_ROOT` parameter. Point the variable at the
[Hexagon SDK](https://softwarecenter.qualcomm.com/catalog/item/Hexagon_SDK)
root containing `incs`, `ipc` and `tools`. Tested with 6.7.0.0 and Hexagon
Tools 21.0.04. QAIC generates the DSP dispatch code in the build folder.
Keep `libpeanuts_sr_skel.so` beside the Windows executable. Builds without
the SDK can still run the other upscalers.

Select the host in Launcher settings. Under Display choose
**Hexagon NPU (HVX, experimental)** and a scene or window larger than the
source. The launcher sets `ADSP_LIBRARY_PATH` only for that child process.
A successful call logs `Hexagon v68 HVX SR` and the actual input size.
The spatial scene hook preserves the HUD where a game profile identifies
the correct pass. Otherwise the presentation path scales the composed
image, including the HUD. Black bars stay outside the active rectangle.

## Frame generation

Build the host and skeleton together. The new QAIC method 3 uses the same
SC8280X session as method 2 but a separate payload. Select **Hexagon HVX
(experimental)** on the **Frame generation** tab. Hexagon upscaling and
frame generation are mutually exclusive in this version.

The GPU packs 256 x 144 luma from each completed SDR frame. The worker
keeps the previous luma and sends both planes and one guard row to v68.
Each 128-byte vector estimates motion in 32 adjacent 4 x 8 tiles by
minimizing absolute differences over a +/-4 pixel search in both axes.
The output is a 64 x 18 RGBA8 texture containing biased forward and
backward offsets. This is an HVX kernel, with no QNN dependency.

The presentation thread consumes the exact preceding pair, using three
source images and one extra frame of latency. A late result costs the
intermediate frames for that pair. The thread never waits for DSP inference
during steady-state presentation. The shader estimates displacement per
2 x 2 output quad, reduces inconsistent flow and falls back toward the
nearer source for large color differences. This can cause local judder.

Use `DM_LSFG_PROFILE=1` on the host for queue timestamps. The GPU samples
are per captured source frame and exclude CPU waits, display scanout and
FastRPC. The HVX log reports matched pairs, late pairs and average RPC time.
For direct host A/B tests, `DM_LSFG_GLOBAL_BARRIERS=1` restores global
LSFG UAV barriers and `DM_LSFG_DOUBLE_BUFFER=1` restores two display buffers.
These diagnostic variables can be set after calling `launch_spec`.

### Standalone checks

Compile `dm/gfx/tests/windows_hvx_flow.cpp` for Windows ARM64 and link
Advapi32. Run next to the matching skeleton with its directory in
`ADSP_LIBRARY_PATH`. It checks known translations and reports RPC percentiles.
Compile `dm/gfx/tests/windows_lsfg.cpp` with the host output include path,
`lsfg_pacer.o`, D3D12, DXGI, User32 and Advapi32. Set `DM_LSFG_MULT=4`,
and either `DM_LSFG_HVX=1` or `DM_LSFG_PATH` pointing at a private LSFG
cache. With no arguments it checks synthetic translations. Four consecutive
top-down 1920 x 1080 BGRA BMPs measure RGB midpoint error on frame three
using frames two and four, with frame one for history. This skipped-frame
test measures reconstruction error, not input-to-photon latency.

## Asynchronous presentation

D3D12 packs square-root luma into an aligned R8 texture and copies it to
a readback buffer. A worker waits for the submission fence, runs FastRPC
and publishes the 2x result. Four slots protect pending GPU and DSP work.
The worker drops superseded requests. Presentation uses the newest result
matching the source rectangle and pass, at most two presents old. If none
is ready it uses FSR 1 without waiting.

The GPU compares the prediction to the matching packed input. It suppresses
quantization noise, fades the correction when the current luma differs and
applies bounded gain to the current RGB. This preserves the current frame's
color gradients. Only the detail correction can lag behind camera movement.
Equal-luma motion can still transfer stale detail.

Set `DM_HEXAGON_STATS=1` to log cumulative counts every 120 attempts.
`composed` counts selected predictions, `age2` counts two-frame-old
selections and `skipped` counts missing free input slots. `reused` counts predictions
sampled a second time without another upload. Mean RPC time
includes mapping and unmapping for selected predictions, excluding the
worker's GPU wait. Compare successive counts for steady-state coverage.

## Device test

From the repository root in PowerShell, set `$out` to the build folder.
Use an ARM64 LLVM MinGW compiler.

```powershell
aarch64-w64-mingw32-clang++.exe -std=c++20 -O2 -static -DNOMINMAX -I dm/gfx/d3d12 windows/host/tests/hexagon_sr.cpp -o "$out/sr-test.exe"
$env:ADSP_LIBRARY_PATH = $out
& "$out/sr-test.exe"
```

The executable requires a successful DSP invocation and compares every
output sample against a separate scalar implementation. It also checks
that a dark ramp stays within the composition noise floor at every 2x phase. It fails on an
unavailable device. It never renders a CPU substitute.

## Model

`train.cpp` generates synthetic high-resolution edges and bars at different
angles, then box filters them to obtain training inputs. Each low-resolution
pixel contributes eight differences from its neighbors. Eight ReLU features
feed four residuals in raster order. The model predicts 2x luma only.
`weights.h` holds the frozen signed Q6 coefficients. To retrain, build
`train.cpp` with a C++20 compiler and save its standard output. Check the
int16 accumulator bounds and rerun the device test after changing weights.
The current model has no temporal history or motion compensation.
