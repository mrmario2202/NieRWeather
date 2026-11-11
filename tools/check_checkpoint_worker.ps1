$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$zig=Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$exe=Join-Path $root 'build\checkpoint_worker_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\checkpoint_worker_check.cpp') (Join-Path $root 'src\plugin\zones.cpp') (Join-Path $root 'src\plugin\common.cpp') -o $exe
if($LASTEXITCODE){throw 'Checkpoint worker check compile failed'}
& $exe
if($LASTEXITCODE){throw 'Checkpoint worker checks failed'}
