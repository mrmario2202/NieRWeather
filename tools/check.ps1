# One bounded offline validation pass. Device recovery is opt-in and runs muted.
param([switch]$IncludeDevice)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$results = @()
$fingerprint = (& python (Join-Path $PSScriptRoot 'source_fingerprint.py')).Trim()
if ($LASTEXITCODE) { throw 'Could not fingerprint validation source.' }
# Invalidate prior green evidence before invoking anything that can fail or be interrupted.
# Packaging must never accept an older receipt after an aborted run of the same source.
[ordered]@{passed=$false; sourceFingerprint=$fingerprint; checkedAt=(Get-Date).ToUniversalTime().ToString('o');
    status='running'; deviceChecks=[bool]$IncludeDevice} | ConvertTo-Json |
    Set-Content -LiteralPath (Join-Path $out 'checks-source.json') -Encoding UTF8
$failed = $false
$checks = @('check_config','check_weather','check_weather_persistence','check_checkpoint_worker','check_state_inspector','check_game_state','check_render_resources','check_surface_shader','check_snow_layers','check_sand_visibility','check_audio','check_audio_mix','check_audio_dump','check_alert','check_hud_options','check_install')
# private development checks (test channel and live-testing tools; not part of the public source)
$dev = Test-Path (Join-Path $root 'src\plugin\devtools.cpp')
if ($dev) { $checks += 'check_devtools','check_visual_framing','check_regression_tour','check_thirdparty' }
if ($IncludeDevice) { $checks += 'check_audio_recovery' }
foreach ($check in $checks) {
    $start = Get-Date
    try {
        # Native stderr includes ordinary unittest progress, not just failures.
        # Collect it and use the subprocess exit code instead of aborting the runner.
        $ErrorActionPreference = 'Continue'
        $output = & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "$check.ps1") 2>&1 | Out-String
        $code = $LASTEXITCODE
    } finally { $ErrorActionPreference = 'Stop' }
    $output | Set-Content -LiteralPath (Join-Path $out "$check.log") -Encoding UTF8
    $results += [pscustomobject]@{ check=$check; passed=($code -eq 0); seconds=[math]::Round(((Get-Date)-$start).TotalSeconds,2) }
    if ($code) { $failed = $true; Write-Output $output }
}
if ($dev) {
$start = Get-Date
try {
    # Windows PowerShell treats native stderr as an exception under Stop. Collect the
    # traceback and exit status so a failing fixture still produces a failed report.
    $ErrorActionPreference = 'Continue'
    $senderOutput = & python (Join-Path $root 'tests\command_sender_check.py') 2>&1 | Out-String
    $code = $LASTEXITCODE
} finally { $ErrorActionPreference = 'Stop' }
$senderOutput | Set-Content -LiteralPath (Join-Path $out 'check_sender.log') -Encoding UTF8
$results += [pscustomobject]@{ check='check_sender'; passed=($code -eq 0); seconds=[math]::Round(((Get-Date)-$start).TotalSeconds,2) }
if ($code) { $failed=$true; Write-Output $senderOutput }
}
$zig = Join-Path $env:LOCALAPPDATA 'zig\zig-x86_64-windows-0.17.1\zig.exe'
& $zig c++ -target x86_64-windows-gnu -O2 -std=c++17 (Join-Path $root 'tests\shader_compile.cpp') -o (Join-Path $out 'shader_compile.exe')
if ($LASTEXITCODE) { throw 'shader check compile failed' }
$shaderOutput = & (Join-Path $out 'shader_compile.exe') 2>&1 | Out-String
$code = $LASTEXITCODE
$shaderOutput | Set-Content -LiteralPath (Join-Path $out 'check_shaders.log') -Encoding UTF8
$results += [pscustomobject]@{ check='check_shaders'; passed=($code -eq 0); seconds=$null }
if ($code) { $failed=$true; Write-Output $shaderOutput }
$results | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $out 'checks.json') -Encoding UTF8
$after = (& python (Join-Path $PSScriptRoot 'source_fingerprint.py')).Trim()
if ($LASTEXITCODE -or $after -ne $fingerprint) { $failed = $true; Write-Output 'Source changed while validation ran.' }
[ordered]@{ passed=(-not $failed); sourceFingerprint=$fingerprint;
    checkedAt=(Get-Date).ToUniversalTime().ToString('o'); sourceCommit=((& git -C $root rev-parse HEAD).Trim());
    deviceChecks=[bool]$IncludeDevice; checks=@($results | ForEach-Object { $_.check }) } |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $out 'checks-source.json') -Encoding UTF8
$results | Format-Table -AutoSize | Out-String | Write-Output
if ($failed) { throw 'Validation failed; inspect build/check_*.log' }
