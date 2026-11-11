$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tests\install_rollback_check.ps1')
if ($LASTEXITCODE) { throw 'installer rollback checks failed' }
