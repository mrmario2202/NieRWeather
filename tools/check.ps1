# One bounded offline validation pass. Device recovery is opt-in and runs muted.
param([switch]$IncludeDevice)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$results = @()
$failed = $false
$checks = @('check_config','check_weather','check_devtools','check_game_state','check_render_resources','check_surface_shader','check_audio','check_audio_mix')
if ($IncludeDevice) { $checks += 'check_audio_recovery' }
foreach ($check in $checks) {
    $start = Get-Date
    $output = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "$check.ps1") 2>&1 | Out-String
    $code = $LASTEXITCODE
    $output | Set-Content -LiteralPath (Join-Path $out "$check.log") -Encoding UTF8
    $results += [pscustomobject]@{ check=$check; passed=($code -eq 0); seconds=[math]::Round(((Get-Date)-$start).TotalSeconds,2) }
    if ($code) { $failed = $true; Write-Output $output }
}
$start = Get-Date
$senderOutput = & python (Join-Path $root 'tests\command_sender_check.py') 2>&1 | Out-String
$code = $LASTEXITCODE
$senderOutput | Set-Content -LiteralPath (Join-Path $out 'check_sender.log') -Encoding UTF8
$results += [pscustomobject]@{ check='check_sender'; passed=($code -eq 0); seconds=[math]::Round(((Get-Date)-$start).TotalSeconds,2) }
if ($code) { $failed=$true; Write-Output $senderOutput }
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\shader_compile.cpp') -o (Join-Path $out 'shader_compile.exe')
if ($LASTEXITCODE) { throw 'shader check compile failed' }
$shaderOutput = & (Join-Path $out 'shader_compile.exe') 2>&1 | Out-String
$code = $LASTEXITCODE
$shaderOutput | Set-Content -LiteralPath (Join-Path $out 'check_shaders.log') -Encoding UTF8
$results += [pscustomobject]@{ check='check_shaders'; passed=($code -eq 0); seconds=$null }
if ($code) { $failed=$true; Write-Output $shaderOutput }
$results | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $out 'checks.json') -Encoding UTF8
$results | Format-Table -AutoSize | Out-String | Write-Output
if ($failed) { throw 'Validation failed; inspect build/check_*.log' }
