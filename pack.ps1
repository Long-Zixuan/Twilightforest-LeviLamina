# ============================================================
#  pack.ps1 - assemble the complete LeviLamina mod folder + zip
#
#  Usage (build first, then pack):
#      xmake f -c -y -p windows -a x64 -m release --target_type=client
#      xmake
#      powershell -NoProfile -ExecutionPolicy Bypass -File .\pack.ps1
#
#  LeviLamina resolves a mod's pack folders as
#      <mods>/<manifest.name>/behavior_packs/<pack>/manifest.json
#      <mods>/<manifest.name>/resource_packs/<pack>/manifest.json
#  so this script copies the two pack folders from the repo into exactly
#  that layout, then zips the whole mod folder.
# ============================================================
$ErrorActionPreference = "Stop"

$Root    = $PSScriptRoot
$ModName = "twilightforest"
$BinDir  = Join-Path $Root "bin\$ModName"
$DistDir = Join-Path $Root "dist"

# 1) Validate
if (-not (Test-Path -LiteralPath (Join-Path $BinDir "$ModName.dll"))) {
    throw "Missing $BinDir\$ModName.dll - run xmake first."
}
if (-not (Test-Path -LiteralPath (Join-Path $BinDir "manifest.json"))) {
    throw "Missing $BinDir\manifest.json - run xmake first."
}

function Copy-Pack([string]$srcName, [string]$packRoot, [string]$packName) {
    $src = Join-Path $Root $srcName
    if (-not (Test-Path -LiteralPath $src)) {
        Write-Host "skip $srcName (not found)"
        return
    }
    $dest = Join-Path $BinDir (Join-Path $packRoot $packName)
    if (Test-Path -LiteralPath $dest) { Remove-Item -LiteralPath $dest -Recurse -Force }
    New-Item -ItemType Directory -Path $dest -Force | Out-Null
    Copy-Item -Path (Join-Path $src '*') -Destination $dest -Recurse -Force
    Write-Host "copied $srcName -> $packRoot/$packName"
}

# 2) Behavior pack + resource pack under the names LeviLamina scans
Copy-Pack "behavior"  "behavior_packs" $ModName
Copy-Pack "resources" "resource_packs" $ModName

# 3) lang/
$LangDir = Join-Path $Root "lang"
if (Test-Path -LiteralPath $LangDir) {
    $DestLang = Join-Path $BinDir "lang"
    if (Test-Path -LiteralPath $DestLang) { Remove-Item -LiteralPath $DestLang -Recurse -Force }
    Copy-Item -LiteralPath $LangDir -Destination $DestLang -Recurse -Force
}

# 4) Zip
if (-not (Test-Path -LiteralPath $DistDir)) {
    New-Item -ItemType Directory -Path $DistDir -Force | Out-Null
}
$zipPath = Join-Path $DistDir "$ModName-client-windows-x64.zip"
if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
Compress-Archive -Path $BinDir -DestinationPath $zipPath -CompressionLevel Optimal

$sizeKB = [math]::Round((Get-Item -LiteralPath $zipPath).Length / 1KB, 1)
Write-Host ""
Write-Host ("Pack done: {0}  ({1} KB)" -f $zipPath, $sizeKB)
