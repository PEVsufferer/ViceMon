# Bundles the Release build into dist/ViceMon-v<version>-win64.zip
param(
    [string]$Version
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
if (-not $Version) {
    $header = Get-Content (Join-Path $root "build/gen/version.h") -Raw
    if ($header -notmatch 'VICEMON_VERSION_STRING "([^"]+)"') { throw "No version in build/gen/version.h (configure the build first)" }
    $Version = "v" + $Matches[1]
}
# The license files travel with the binary, as their terms require.
$files = @(
    (Join-Path $root "build/Release/ViceMon.asi"),
    (Join-Path $root "LICENSE"),
    (Join-Path $root "THIRD_PARTY_NOTICES.md")
)
foreach ($f in $files) {
    if (-not (Test-Path $f)) { throw "Missing required file: $f (run the Release build first)" }
}

$dist = Join-Path $root "dist"
New-Item -ItemType Directory -Force $dist | Out-Null
$zip = Join-Path $dist "ViceMon-$Version-win64.zip"
Compress-Archive -Path $files -DestinationPath $zip -Force

$sumsPath = Join-Path $dist "SHA256SUMS.txt"
"{0}  {1}" -f (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower(), (Split-Path $zip -Leaf) |
    Set-Content -Encoding ascii $sumsPath
Write-Host "Created $zip"
Get-Content $sumsPath | ForEach-Object { Write-Host $_ }
