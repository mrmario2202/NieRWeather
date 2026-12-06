# Builds NieRWeather.dll with the portable Zig toolchain (no Visual Studio needed).
#   powershell -ExecutionPolicy Bypass -File build.ps1 [-Install]
param([switch]$Install, [switch]$Public)
$ErrorActionPreference = 'Stop'
if ($Install -and (Get-Process NieRAutomata -ErrorAction SilentlyContinue)) {
    throw 'Close NieR normally before installing. Use tools/install.ps1 for settings-preserving backup and hash verification.'
}
$root = $PSScriptRoot
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null

$units = @('common','config','zones','game','weather','audio_out','footsteps','render','hud','main')
# private development builds add the test channel (not part of the public source)
$dev = -not $Public -and (Test-Path (Join-Path $root 'src\plugin\devtools.cpp'))
if ($dev) { $units += 'devtools' }
$cpp = $units | ForEach-Object { Join-Path $root "src\plugin\$_.cpp" }
$cpp += Join-Path $root 'src\third_party\weather_audio.cpp'
$c = Join-Path $root 'src\plugin\vtidx.c'

# C translation units: vtable indices from SDK C headers, MinHook
$mh = 'buffer','hook','trampoline' | ForEach-Object { Join-Path $root "src\third_party\minhook\src\$_.c" }
$mh += Join-Path $root 'src\third_party\minhook\src\hde\hde64.c'
$objs = @()
foreach ($f in $mh) { $o = Join-Path $out ([IO.Path]::GetFileNameWithoutExtension($f) + '.o'); & $zig cc -target x86_64-windows-gnu -O2 -c $f -o $o; if ($LASTEXITCODE) { throw "$f failed" }; $objs += $o }
& $zig cc -target x86_64-windows-gnu -O2 -c $c -o (Join-Path $out 'vtidx.o')
if ($LASTEXITCODE) { throw 'vtidx.c failed' }

$args = @('c++', '-target', 'x86_64-windows-gnu', '-shared', '-O2', '-std=c++17', '-fno-exceptions',
          '-Wall', '-Wno-unused-function', '-Wno-missing-braces') + $(if ($dev) { @('-DNIERWEATHER_DEVTOOLS') } else { @() }) + @(
          '-o', (Join-Path $out 'NieRWeather.dll')) + $cpp + $objs + @((Join-Path $out 'vtidx.o'), '-lole32', '-luser32', '-lgdi32', '-ldxguid')
& $zig @args
if ($LASTEXITCODE) { throw 'build failed' }
Get-Item (Join-Path $out 'NieRWeather.dll') | Select-Object Name, Length, LastWriteTime

if ($Install) {
    $game = 'C:\Program Files (x86)\Steam\steamapps\common\NieRAutomata'
    $dst = Join-Path $game 'data\mods\plugins\NieRWeather'
    New-Item -ItemType Directory -Force $dst | Out-Null
    Copy-Item (Join-Path $out 'NieRWeather.dll') $dst -Force
    Write-Host "installed to $dst"
}




