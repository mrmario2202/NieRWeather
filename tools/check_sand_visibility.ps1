$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
# Before/after baseline: the v0.6.0 shader source (its sand path is the one 0.9.0 shipped).
$baseline = Join-Path $root "tests/fixtures/shaders_v060.h"
if (-not (Test-Path -LiteralPath $baseline)) { throw 'missing tests/fixtures/shaders_v060.h' }
$c = @('src\plugin\vtidx.c','src\third_party\minhook\src\buffer.c','src\third_party\minhook\src\hook.c','src\third_party\minhook\src\trampoline.c','src\third_party\minhook\src\hde\hde64.c')
$objs = @()
foreach ($source in $c) {
    $obj = Join-Path $out ('sand_check_' + [IO.Path]::GetFileNameWithoutExtension($source) + '.o')
    & $zig cc -target x86_64-windows-gnu -O2 -c (Join-Path $root $source) -o $obj
    if ($LASTEXITCODE) { throw 'sand visibility check C dependency failed' }
    $objs += $obj
}
$cpp = @('common','config','zones','game','weather','audio_out','footsteps','hud','devtools') | ForEach-Object { Join-Path $root "src\plugin\$_.cpp" }
$cpp += (Join-Path $root 'src\third_party\weather_audio.cpp')
$exe = Join-Path $out 'sand_visibility_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\sand_visibility_check.cpp') @cpp @objs -lole32 -luser32 -lgdi32 -ldxguid -o $exe
if ($LASTEXITCODE) { throw 'sand visibility check compile failed' }
& $exe $baseline
if ($LASTEXITCODE) { throw 'sand visibility checks failed' }
