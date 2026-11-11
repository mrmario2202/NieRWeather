$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'alert_ring_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\alert_ring_check.cpp') -o $exe
if ($LASTEXITCODE) { throw 'alert ring check compile failed' }
& $exe (Join-Path $out 'alert_preview.wav')
if ($LASTEXITCODE) { throw 'alert ring checks failed' }
