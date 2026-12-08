# Exercise installer failure side effects in disposable game folders. Never targets the real game.
$ErrorActionPreference = 'Stop'
Import-Module Microsoft.PowerShell.Utility
Import-Module Microsoft.PowerShell.Management
$root = Split-Path $PSScriptRoot -Parent
$backupRoot = [IO.Path]::GetFullPath((Join-Path $root 'build\install-backups'))
$marker = 'installer-fixture-' + [guid]::NewGuid().ToString('N')
$sandbox = Join-Path ([IO.Path]::GetTempPath()) $marker
$targetDll = ''
$global:NWFixtureTargetDll = ''
# Override only the two boundaries needed by this test. The build subprocess is unmodified.
function Get-Process { [CmdletBinding()] param([Parameter(Position=0)][string]$Name) return $null }
function Get-FileHash {
    param([string]$LiteralPath)
    if ($LiteralPath -eq $global:NWFixtureTargetDll) { return [pscustomobject]@{Hash='SIMULATED_HASH_FAILURE'} }
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return [pscustomobject]@{Hash=[BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes($LiteralPath))).Replace('-','')} }
    finally { $sha.Dispose() }
}
try {
    foreach ($case in @(@($false,$false),@($true,$false),@($false,$true),@($true,$true))) {
        $existing = $case[0]; $nams = $case[1]
        $game = Join-Path $sandbox ("$existing-$nams")
        $plugin = Join-Path $game $(if ($nams) { 'nams\thirdparty\game\NieRWeather' } else { 'data\mods\plugins\NieRWeather' })
        New-Item -ItemType Directory -Force $plugin | Out-Null
        [IO.File]::WriteAllBytes((Join-Path $game 'NieRAutomata.exe'),[byte[]]@())
        $script:targetDll = Join-Path $plugin 'NieRWeather.dll'
        $global:NWFixtureTargetDll = $script:targetDll
        $ini = Join-Path $plugin 'NieRWeather.ini'
        [IO.File]::WriteAllText($ini,$marker)
        if ($existing) { [IO.File]::WriteAllText($targetDll,'previous fixture plugin') }
        $failed = $false
        try { & "$root\tools\install.ps1" -GameDir $game -StateDirectory (Join-Path $sandbox 'state') -Nams:$nams | Out-Null }
        catch { $failed = $true }
        if (-not $failed) { throw 'Injected verification failure was not rejected.' }
        if ($existing) {
            if ([IO.File]::ReadAllText($targetDll) -ne 'previous fixture plugin') { throw 'Prior DLL was not restored.' }
        } elseif (Test-Path -LiteralPath $targetDll) { throw 'Failed first install left a DLL behind.' }
        if ([IO.File]::ReadAllText($ini) -ne $marker) { throw 'Personal settings were changed by rollback.' }
    }
    Write-Output 'PASS: failed first install removed, prior DLL restored, settings untouched (nier-mod-loader and NAMS targets)'
} finally {
    # Only remove fixture-owned directories with verified absolute parents and an exact marker.
    foreach ($folder in (Get-ChildItem -LiteralPath $backupRoot -Directory -ErrorAction SilentlyContinue)) {
        $path = [IO.Path]::GetFullPath($folder.FullName)
        $ini = Join-Path $path 'NieRWeather.ini'
        if ($path.StartsWith($backupRoot + '\',[StringComparison]::OrdinalIgnoreCase) -and
            (Test-Path -LiteralPath $ini) -and [IO.File]::ReadAllText($ini) -eq $marker) {
            Remove-Item -LiteralPath $path -Recurse -Force
        }
    }
    Remove-Variable -Name NWFixtureTargetDll -Scope Global -ErrorAction SilentlyContinue
    $resolved = [IO.Path]::GetFullPath($sandbox)
    if ($resolved.StartsWith([IO.Path]::GetFullPath([IO.Path]::GetTempPath()),[StringComparison]::OrdinalIgnoreCase) -and
        [IO.Path]::GetFileName($resolved) -eq $marker -and (Test-Path -LiteralPath $resolved)) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
