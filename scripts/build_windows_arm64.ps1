param(
    [string]$Compiler = 'aarch64-w64-mingw32-clang++.exe',
    [string]$ShaderCompiler = 'dxc.exe',
    [string]$FontPython = 'python.exe',
    [string]$AstcEncoderSource,
    [string]$OutDir = (Join-Path ([IO.Path]::GetTempPath()) 'banana-native-arm64'),
    [switch]$Run
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$compilerCommand = Get-Command $Compiler -CommandType Application -ErrorAction SilentlyContinue
if (-not $compilerCommand) {
    throw "[RED] LLVM MinGW ARM64 compiler not found. Pass -Compiler with the path to aarch64-w64-mingw32-clang++.exe."
}
$output = (New-Item -ItemType Directory -Force -Path $OutDir).FullName
$exe = Join-Path $output 'PeanutsNative-D3D12-Preview.exe'
$fontPythonCommand = Get-Command $FontPython -CommandType Application -ErrorAction SilentlyContinue
if (-not $fontPythonCommand) { throw '[RED] Python with fontTools is required for the shared button icon font. Pass -FontPython with the Python executable.' }
& $fontPythonCommand.Source (Join-Path $repo 'dm/tools/make_ext_font.py') --c-header `
    (Join-Path $output 'nintendo_ext_font.h') (Join-Path $repo 'dm/third_party/fonts/NotoSans-Regular-subset.ttf')
if ($LASTEXITCODE) { throw '[RED] Cannot build the shared button icon font. Install fontTools in the Python environment selected by -FontPython.' }
Copy-Item -LiteralPath (Join-Path $repo 'dm/third_party/fonts/OFL.txt') -Destination (Join-Path $output 'NotoSans-OFL.txt')
$dxc = Get-Command $ShaderCompiler -CommandType Application -ErrorAction SilentlyContinue
$dxcPath = if ($dxc) {
    $dxc.Source
} elseif ($ShaderCompiler -eq 'dxc.exe') {
    $kits = Get-ItemPropertyValue 'HKLM:\SOFTWARE\Microsoft\Windows Kits\Installed Roots' -Name KitsRoot10 -ErrorAction SilentlyContinue
    if ($kits) {
        Get-ChildItem (Join-Path $kits 'bin') -Directory |
            Where-Object { $_.Name -match '^\d+\.\d+\.\d+\.\d+$' } |
            Sort-Object { [version]$_.Name } -Descending |
            ForEach-Object { Join-Path $_.FullName 'arm64\dxc.exe' } |
            Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
            Select-Object -First 1
    }
}
if (-not $dxcPath) { throw '[RED] DirectX Shader Compiler not found. Pass -ShaderCompiler with the path to dxc.exe.' }
$shaders = @(
    @{ Profile = 'cs_6_0'; Entry = 'main'; Source = 'windows/host/selftest_compute.hlsl'; Symbol = 'selftest_compute_dxil' },
    @{ Profile = 'cs_6_0'; Entry = 'bounded_constants'; Source = 'windows/host/selftest_compute.hlsl'; Symbol = 'selftest_bounded_constants_dxil' }
    @{ Profile = 'cs_6_0'; Entry = 'write_image'; Source = 'windows/host/selftest_compute.hlsl'; Symbol = 'selftest_write_image_dxil' }
    @{ Profile = 'vs_6_0'; Entry = 'vertex_main'; Source = 'windows/host/selftest_graphics.hlsl'; Symbol = 'selftest_vertex_dxil' }
    @{ Profile = 'vs_6_0'; Entry = 'vertex_color'; Source = 'windows/host/selftest_graphics.hlsl'; Symbol = 'selftest_color_dxil' }
    @{ Profile = 'ps_6_0'; Entry = 'feedback_main'; Source = 'windows/host/selftest_graphics.hlsl'; Symbol = 'selftest_feedback_dxil' }
    @{ Profile = 'ps_6_0'; Entry = 'fragment_main'; Source = 'windows/host/selftest_graphics.hlsl'; Symbol = 'selftest_fragment_dxil' }
    @{ Profile = 'vs_6_0'; Entry = 'vertex_main'; Source = 'windows/host/sprite_preview.hlsl'; Symbol = 'sprite_vertex_dxil' }
    @{ Profile = 'ps_6_0'; Entry = 'fragment_main'; Source = 'windows/host/sprite_preview.hlsl'; Symbol = 'sprite_fragment_dxil' }
    @{ Profile = 'vs_6_0'; Entry = 'vertex_main'; Source = 'dm/gfx/d3d12/texture_blit.hlsl'; Symbol = 'texture_blit_vertex_dxil' }
    @{ Profile = 'ps_6_0'; Entry = 'fragment_main'; Source = 'dm/gfx/d3d12/texture_blit.hlsl'; Symbol = 'texture_blit_fragment_dxil' }
    @{ Profile = 'ps_6_0'; Entry = 'fragment_depth'; Source = 'dm/gfx/d3d12/texture_blit.hlsl'; Symbol = 'texture_blit_depth_dxil' }
    @{ Profile = 'ps_6_0'; Entry = 'fragment_depth_stencil'; Source = 'dm/gfx/d3d12/texture_blit.hlsl'; Symbol = 'texture_blit_depth_stencil_dxil' }
)
foreach ($shader in $shaders) {
    $header = Join-Path $output ($shader.Symbol + '.h')
    $source = Join-Path $repo $shader.Source
    & $dxcPath -T $shader.Profile -E $shader.Entry -WX -Fh $header -Vn $shader.Symbol $source
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
$sources = @(
    (Join-Path $repo 'windows/host/amiibo_platform.cpp')
    (Join-Path $repo 'windows/host/audio_out.cpp')
    (Join-Path $repo 'windows/host/guest_audio.cpp')
    (Join-Path $repo 'windows/host/wasapi_output.cpp')
    (Join-Path $repo 'windows/host/guest_code.cpp')
    (Join-Path $repo 'windows/host/guest_shaders.cpp')
    (Join-Path $repo 'windows/host/graphics_bridge.cpp')
    (Join-Path $repo 'windows/host/guest_fixture.S')
    (Join-Path $repo 'windows/host/nso_module.cpp')
    (Join-Path $repo 'windows/host/horizon.cpp')
    (Join-Path $repo 'windows/host/hipc.cpp')
    (Join-Path $repo 'windows/host/movie_platform.cpp')
    (Join-Path $repo 'windows/host/hid_input.cpp')
    (Join-Path $repo 'windows/host/raw_gamepads.cpp')
    (Join-Path $repo 'windows/host/launcher_input.cpp')
    (Join-Path $repo 'windows/host/selftest.cpp')
    (Join-Path $repo 'windows/host/sprite_preview.cpp')
    (Join-Path $repo 'dm/gfx/d3d12/nvn_d3d12.cpp')
)
$flags = @(
    '--target=aarch64-w64-mingw32', '-D_WIN32_WINNT=0x0A00', '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', '-static', '-municode'
    '-I', (Join-Path $repo 'windows/host')
    '-I', (Join-Path $repo 'dm/gfx/d3d12')
    '-I', (Join-Path $repo 'dm/gfx/nvn')
    '-I', (Join-Path $repo 'dm/gfx/nvn/include')
    '-I', (Join-Path $repo 'dm/gfx/tex')
    '-I', $output
)
if ($AstcEncoderSource) {
    $astcSource = Join-Path (Resolve-Path -LiteralPath $AstcEncoderSource).Path 'Source'
    if (-not (Test-Path -LiteralPath (Join-Path $astcSource 'astcenc.h') -PathType Leaf)) {
        throw '[RED] -AstcEncoderSource must name the root of the Arm astc-encoder 5.3.0 source tree.'
    }
    $flags += '-DNVN_D3D12_ASTC', '-DASTCENC_DECOMPRESS_ONLY', '-DASTCENC_NEON=1', '-I', $astcSource
    $sources += Get-ChildItem -LiteralPath $astcSource -Filter 'astcenc_*.cpp' -File |
        Sort-Object Name | Select-Object -ExpandProperty FullName
    Copy-Item -LiteralPath (Join-Path $AstcEncoderSource 'LICENSE.txt') -Destination (Join-Path $output 'astcenc-LICENSE.txt')
}
# The guest SDK encodes some IPC buffer addresses in 39 bits. Use the standard
# ASLR range for this host so Windows places the main thread's stack below it.
$layoutObject = Join-Path $output 'nvn_tex.obj'
& $compilerCommand.Source '--target=aarch64-w64-mingw32' -x c -std=c11 -O2 -Wall -Wextra -Werror -c (Join-Path $repo 'dm/gfx/nvn/nvn_tex.c') -o $layoutObject
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$swizzleObject = Join-Path $output 'nvn_deswizzle.obj'
& $compilerCommand.Source '--target=aarch64-w64-mingw32' -x c -std=c11 -O2 -Wall -Wextra -Werror -c (Join-Path $repo 'dm/gfx/tex/nvn_deswizzle.c') -o $swizzleObject
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$vpx = Join-Path $repo 'dm/third_party/libvpx'
$movieObjects = (New-Item -ItemType Directory -Force -Path (Join-Path $output 'movie-objects')).FullName
$movieSources = @(Get-ChildItem -LiteralPath $vpx -Filter '*.c' -File -Recurse | Sort-Object FullName | ForEach-Object FullName)
$movieSources += Join-Path $repo 'dm/host/hle_movie.c'
$movieSources += Join-Path $repo 'dm/peanuts/peanuts_amiibo.c'
Push-Location -LiteralPath $movieObjects
try {
    & $compilerCommand.Source '--target=aarch64-w64-mingw32' -x c -std=gnu11 -O2 -D_WIN32_WINNT=0x0A00 `
        -I (Join-Path $repo 'windows/host') `
        -I $vpx -I (Join-Path $vpx 'config') -I (Join-Path $repo 'dm/third_party/stb_vorbis') -c @movieSources
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
} finally {
    Pop-Location
}
$movieCompiled = $movieSources | ForEach-Object {
    Join-Path $movieObjects ([IO.Path]::GetFileNameWithoutExtension($_) + '.o')
}
Copy-Item -LiteralPath (Join-Path $vpx 'LICENSE') -Destination (Join-Path $output 'libvpx-LICENSE.txt')
Copy-Item -LiteralPath (Join-Path $vpx 'PATENTS') -Destination (Join-Path $output 'libvpx-PATENTS.txt')
Copy-Item -LiteralPath (Join-Path $repo 'dm/third_party/stb_vorbis/LICENSE') -Destination (Join-Path $output 'stb_vorbis-LICENSE.txt')
& $compilerCommand.Source @flags @sources $layoutObject $swizzleObject @movieCompiled '-Wl,--disable-high-entropy-va' -ld3d12 -ldxgi -luser32 -lgdi32 -lbcrypt -lwinpthread -lwinmm -o $exe
if ($LASTEXITCODE) { exit $LASTEXITCODE }
Write-Output $exe
if ($Run) {
    & $exe --self-test
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    & $exe --test-present
    exit $LASTEXITCODE
}
