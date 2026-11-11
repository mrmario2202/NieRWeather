# Windowless WARP/GDI HUD checks; no DLL build, installation or game control.
param()
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'hud_options_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\hud_options_check.cpp') -ld3d11 -lgdi32 -luser32 -o $exe
if ($LASTEXITCODE) { throw 'HUD options check compile failed' }
& $exe
if ($LASTEXITCODE) { throw 'HUD options checks failed' }
