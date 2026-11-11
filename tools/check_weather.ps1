$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'weather_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\weather_check.cpp') (Join-Path $root 'src\plugin\weather.cpp') (Join-Path $root 'src\plugin\zones.cpp') (Join-Path $root 'src\plugin\common.cpp') -o $exe
if ($LASTEXITCODE) { throw 'weather check compile failed' }
& $exe
if ($LASTEXITCODE) { throw 'weather checks failed' }
