$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$zig=Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$exe=Join-Path $root 'build\weather_persistence_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\weather_persistence_check.cpp') (Join-Path $root 'src\plugin\zones.cpp') (Join-Path $root 'src\plugin\common.cpp') -o $exe
if($LASTEXITCODE){throw 'Persistence check compile failed'}
& $exe
if($LASTEXITCODE){throw 'Persistence checks failed'}
