# Package the current built DLL without copying personal INIs, logs, saves or test artifacts.
param()
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$dll = Join-Path $root 'build\NieRWeather.dll'
if (-not (Test-Path -LiteralPath $dll)) { throw 'Build the DLL first.' }
$version = [regex]::Match([IO.File]::ReadAllText((Join-Path $root 'src\plugin\main.cpp')), 'NIERWEATHER_VERSION "([^"]+)"').Groups[1].Value
if (-not $version -or $version -notmatch '^\d+\.\d+\.\d+$') { throw 'Invalid source version.' }
$sourceState = & git -C $root status --porcelain --untracked-files=normal
if ($LASTEXITCODE -or $sourceState) { throw 'Commit source changes before packaging so the manifest identifies the source.' }
$commit = (& git -C $root rev-parse HEAD).Trim()
$proofPath = Join-Path $root 'build\checks-source.json'
if (-not (Test-Path -LiteralPath $proofPath)) { throw 'Run tools/check.ps1 before packaging.' }
$proof = Get-Content -LiteralPath $proofPath -Raw | ConvertFrom-Json
$fingerprint = (& python (Join-Path $PSScriptRoot 'source_fingerprint.py')).Trim()
if ($LASTEXITCODE -or -not $proof.passed -or $proof.sourceFingerprint -ne $fingerprint) {
    throw 'Validation is missing, failed or stale for this source. Run tools/check.ps1.'
}
# Rebuild from the identified clean commit; do not attach a new manifest to an old DLL.
& powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'build.ps1')
if ($LASTEXITCODE) { throw 'Release build failed.' }
$after = & git -C $root status --porcelain --untracked-files=normal
if ($LASTEXITCODE -or $after -or ((& git -C $root rev-parse HEAD).Trim() -ne $commit)) { throw 'Source changed during packaging.' }
$stage = Join-Path $root "build\package-$version-$($commit.Substring(0,8))-$([guid]::NewGuid().ToString('N').Substring(0,8))"
$plugin = Join-Path $stage 'NieRWeather'
New-Item -ItemType Directory -Force $plugin | Out-Null
Copy-Item -LiteralPath $dll -Destination (Join-Path $plugin 'NieRWeather.dll') -Force
Copy-Item -LiteralPath (Join-Path $root 'README.md') -Destination (Join-Path $stage 'README.md') -Force
$docsOut = Join-Path $stage 'docs'; $examplesOut = Join-Path $stage 'examples'
New-Item -ItemType Directory -Force $docsOut, $examplesOut | Out-Null
foreach ($d in 'SETTINGS.md','TROUBLESHOOTING.md') { Copy-Item -LiteralPath (Join-Path $root "docs\$d") -Destination $docsOut -Force }
foreach ($e in 'Frequent.ini','Performance.ini','Quiet.ini','RegionalWeather.ini') { Copy-Item -LiteralPath (Join-Path $root "examples\$e") -Destination $examplesOut -Force }
Copy-Item -LiteralPath (Join-Path $root 'src\third_party\minhook\LICENSE.txt') -Destination (Join-Path $stage 'MinHook-LICENSE.txt') -Force
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $stage 'LICENSE') -Force
Copy-Item -LiteralPath (Join-Path $root 'THIRD-PARTY-NOTICES.md') -Destination (Join-Path $stage 'THIRD-PARTY-NOTICES.md') -Force
$manifest = [ordered]@{ version=$version; commit=$commit; builtDllSha256=(Get-FileHash -LiteralPath $dll).Hash;
    packagedAt=(Get-Date).ToUniversalTime().ToString('o'); validation=$proof }
$manifest | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $stage 'manifest.json') -Encoding UTF8
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null
$zip = Join-Path $dist "NieRWeather-$version.zip"
Compress-Archive -LiteralPath (Join-Path $stage 'NieRWeather'),(Join-Path $stage 'README.md'),$docsOut,$examplesOut,(Join-Path $stage 'MinHook-LICENSE.txt'),(Join-Path $stage 'LICENSE'),(Join-Path $stage 'THIRD-PARTY-NOTICES.md'),(Join-Path $stage 'manifest.json') -DestinationPath $zip -Force
& python (Join-Path $PSScriptRoot 'verify_package.py') $zip --dll $dll
if ($LASTEXITCODE) { throw 'Release archive verification failed.' }
Get-Item -LiteralPath $zip | Select-Object FullName,Length
Get-FileHash -LiteralPath $zip | Select-Object Hash
