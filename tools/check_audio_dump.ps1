# Offline check of the mod-only audio dump (final-mix WAV tap); the last pass uses a real muted output.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'audio_dump_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\audio_dump_check.cpp') (Join-Path $root 'src\third_party\weather_audio.cpp') -lole32 -luser32 -o $exe
if ($LASTEXITCODE) { throw 'audio dump check compile failed' }
& $exe
if ($LASTEXITCODE) { throw 'audio dump check failed' }
