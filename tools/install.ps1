# Install only with the game closed; preserve personal settings and keep a rollback copy.
#   powershell -File tools\install.ps1 [-GameDir <game folder>] [-Nams]
#   -Nams: install for YoRHa Protocol / NAMS (<game>\nams\thirdparty\game\NieRWeather) instead of nier-mod-loader
#          (<game>\data\mods\plugins\NieRWeather).
param([string]$GameDir = 'C:\Program Files (x86)\Steam\steamapps\common\NieRAutomata', [string]$StateDirectory = '',
      [switch]$Nams)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (-not $StateDirectory) { $StateDirectory = Join-Path $root 'build' }
if (Get-Process NieRAutomata -ErrorAction SilentlyContinue) { throw 'Close NieR normally before installing; this script never stops the game.' }
if (Get-Process nams -ErrorAction SilentlyContinue) { throw 'Close NieR (running under NAMS) normally before installing; this script never stops the game.' }
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'build.ps1')
if ($LASTEXITCODE) { throw 'Build failed; installed plugin was not changed.' }
$source = Join-Path $root 'build\NieRWeather.dll'
$plugin = if ($Nams) { Join-Path $GameDir 'nams\thirdparty\game\NieRWeather' } else { Join-Path $GameDir 'data\mods\plugins\NieRWeather' }
if (-not (Test-Path -LiteralPath (Join-Path $GameDir 'NieRAutomata.exe'))) { throw 'Game executable not found at GameDir.' }
New-Item -ItemType Directory -Force $plugin | Out-Null
$destination = Join-Path $plugin 'NieRWeather.dll'
$ini = Join-Path $plugin 'NieRWeather.ini'
$iniBefore = if (Test-Path -LiteralPath $ini) { (Get-FileHash -LiteralPath $ini).Hash } else { $null }
$backup = Join-Path $StateDirectory ('install-backups\' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,8))
New-Item -ItemType Directory -Force $backup | Out-Null
$oldDll = Join-Path $backup 'NieRWeather.dll'
$hadDll = Test-Path -LiteralPath $destination
if ($hadDll) { Copy-Item -LiteralPath $destination -Destination $oldDll }
if (Test-Path -LiteralPath $ini) { Copy-Item -LiteralPath $ini -Destination (Join-Path $backup 'NieRWeather.ini') }
try {
    Copy-Item -LiteralPath $source -Destination $destination -Force
    $hash = (Get-FileHash -LiteralPath $source).Hash
    if ((Get-FileHash -LiteralPath $destination).Hash -ne $hash) { throw 'Installed DLL hash mismatch.' }
    if ($iniBefore -and (Get-FileHash -LiteralPath $ini).Hash -ne $iniBefore) {
        throw 'Settings changed externally during installation; preserving those edits and rolling back the DLL.'
    }
} catch {
    if (Test-Path -LiteralPath $oldDll) { Copy-Item -LiteralPath $oldDll -Destination $destination -Force }
    elseif (-not $hadDll -and (Test-Path -LiteralPath $destination)) { Remove-Item -LiteralPath $destination }
    throw
}
$commit = (& git -C $root rev-parse HEAD).Trim()
$receipt = [ordered]@{ installedAt=(Get-Date).ToUniversalTime().ToString('o'); sourceCommit=$commit;
    sourceDirty=[bool](& git -C $root status --porcelain); dllSha256=$hash; settingsSha256=$iniBefore;
    pluginDirectory=$plugin; rollbackDirectory=$backup }
$receipt | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $StateDirectory 'install-receipt.json') -Encoding UTF8
$receipt | ConvertTo-Json
