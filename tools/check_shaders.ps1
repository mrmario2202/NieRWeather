$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'shader_compile.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\shader_compile.cpp') -o $exe
if ($LASTEXITCODE) { throw 'shader check compile failed' }
& $exe
if ($LASTEXITCODE) { throw 'shader entry point checks failed' }
