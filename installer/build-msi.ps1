# Builds the per-user Tinycast MSI with WiX Toolset v5.
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [Parameter(Mandatory = $true)][string]$OutputPath
)
$ErrorActionPreference = 'Stop'

if ($Version -notmatch '^\d+\.\d+\.\d+$') {
    throw "Version must be three numeric fields (major.minor.build), got '$Version'"
}
$parts = $Version.Split('.') | ForEach-Object { [int]$_ }
if ($parts[0] -gt 255 -or $parts[1] -gt 255 -or $parts[2] -gt 65535) {
    throw "MSI version fields out of range (major/minor <= 255, build <= 65535): $Version"
}

$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$build = Join-Path $repo 'build'
foreach ($file in @('tinycast.exe', 'tinycast-ext.exe', 'dictionary.bin')) {
    if (-not (Test-Path (Join-Path $build $file))) {
        throw "Missing build\$file; run build.bat first."
    }
}

$wix = Get-Command wix -ErrorAction SilentlyContinue
if ($wix) {
    $wixPath = $wix.Source
} else {
    $fallback = Join-Path $env:USERPROFILE '.dotnet\tools\wix.exe'
    if (-not (Test-Path $fallback)) {
        throw "WiX v5 not found. Run: dotnet tool install --global wix --version 5.*"
    }
    $wixPath = $fallback
}

$wixVersion = (& $wixPath --version).Split('+')[0]
$extensions = & $wixPath extension list -g 2>$null
if ($extensions -notmatch "WixToolset\.Util\.wixext $([regex]::Escape($wixVersion))\b") {
    & $wixPath extension add -g "WixToolset.Util.wixext/$wixVersion" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Could not install WixToolset.Util.wixext" }
}

$outFull = [IO.Path]::GetFullPath($OutputPath)
$outDir = Split-Path -Parent $outFull
if ($outDir -and -not (Test-Path $outDir)) { New-Item -ItemType Directory -Force $outDir | Out-Null }

& $wixPath build (Join-Path $PSScriptRoot 'Tinycast.wxs') -arch x64 `
    -d "Version=$Version" -d "BuildDir=$build" -d "RepoDir=$repo" `
    -ext WixToolset.Util.wixext -o $outFull -pdbtype none
if ($LASTEXITCODE -ne 0) { throw "wix build failed with exit code $LASTEXITCODE" }
Write-Host "Built $outFull"
