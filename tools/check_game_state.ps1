$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'game_state_check.exe'
[string[]]$devDef = if (Test-Path (Join-Path $root 'src\plugin\devtools.cpp')) { '-DNIERWEATHER_DEVTOOLS' } else { @() }
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 $devDef (Join-Path $root 'tests\game_state_check.cpp') (Join-Path $root 'src\plugin\common.cpp') -o $exe
if ($LASTEXITCODE) { throw 'game state check compile failed' }
& $exe
if ($LASTEXITCODE) { throw 'game state checks failed' }
