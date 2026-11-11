# Standalone real config-loader checks; no DLL build, installation or game required.
param()
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'config_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\config_check.cpp') (Join-Path $root 'src\plugin\config.cpp') -o $exe
if ($LASTEXITCODE) { throw 'config check compile failed' }
& $exe
if ($LASTEXITCODE) { throw 'config checks failed' }
