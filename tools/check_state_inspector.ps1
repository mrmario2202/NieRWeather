# Lightweight Python-only check; no compiler, game, GPU or audio startup.
$ErrorActionPreference='Stop'
& python (Join-Path $PSScriptRoot '..\tests\state_inspector_check.py')
if($LASTEXITCODE){throw 'State inspector checks failed'}
