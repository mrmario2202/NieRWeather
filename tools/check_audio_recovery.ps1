# Real XAudio2 recovery in isolated muted processes; requires an output device.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'audio_recovery_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\audio_recovery_check.cpp') (Join-Path $root 'src\third_party\weather_audio.cpp') -lole32 -luser32 -o $exe
if ($LASTEXITCODE) { throw 'recovery check compile failed' }
& $exe
if ($LASTEXITCODE) { throw 'recovery check failed' }
& $exe shutdown
if ($LASTEXITCODE) { throw 'shutdown check failed' }
& $exe initial
if ($LASTEXITCODE) { throw 'initial engine failure check failed' }
