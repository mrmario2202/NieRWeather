# Offline deterministic DSP checks and a storm -> shelter -> open -> clear listening preview.
param()
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$exe = Join-Path $out 'weather_audio_check.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\weather_audio_check.cpp') (Join-Path $root 'src\third_party\weather_audio.cpp') -o $exe
if ($LASTEXITCODE) { throw 'audio check compile failed' }
& $exe (Join-Path $out 'sheltered_storm.wav')
if ($LASTEXITCODE) { throw 'audio checks failed' }
