# Builds the per-user NanoCast MSI with WiX Toolset v5.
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
foreach ($file in @('nanocast.exe', 'nanocast-ext.exe', 'dictionary.bin')) {
    if (-not (Test-Path (Join-Path $build $file))) {
        throw "Missing build\$file; run blood\windows\build.ps1 and res\make-dictionary.ps1 first."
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
# Always add (it is a no-op when present) and pass the DLL path: a bare -ext name was not found on GitHub runners.
& $wixPath extension add -g "WixToolset.Util.wixext/$wixVersion"
if ($LASTEXITCODE -ne 0) { throw "Could not install WixToolset.Util.wixext" }
$utilExt = Join-Path $env:USERPROFILE ".wix\extensions\WixToolset.Util.wixext\$wixVersion\wixext5\WixToolset.Util.wixext.dll"
if (-not (Test-Path $utilExt)) { throw "WixToolset.Util.wixext not found at $utilExt" }

$outFull = [IO.Path]::GetFullPath($OutputPath)
$outDir = Split-Path -Parent $outFull
if ($outDir -and -not (Test-Path $outDir)) { New-Item -ItemType Directory -Force $outDir | Out-Null }

& $wixPath build (Join-Path $PSScriptRoot 'NanoCast.wxs') -arch x64 `
    -d "Version=$Version" -d "BuildDir=$build" -d "RepoDir=$repo" `
    -ext $utilExt -o $outFull -pdbtype none
if ($LASTEXITCODE -ne 0) { throw "wix build failed with exit code $LASTEXITCODE" }
Write-Host "Built $outFull"
