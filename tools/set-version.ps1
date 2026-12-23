# Sets NanoCast's version everywhere it is written: tools/set-version.ps1 0.5.0
# A suffix such as 0.5.0-dev.1a2b3c4 is kept in the app; Windows' numeric version fields drop it.
param([Parameter(Mandatory = $true)][string]$Version)
$ErrorActionPreference = 'Stop'
if ($Version -notmatch '^(\d+)\.(\d+)\.(\d+)(-[0-9A-Za-z.-]+)?$') { throw "Not a version: $Version" }
$numbers = "$($Matches[1]),$($Matches[2]),$($Matches[3]),0"
$repo = Split-Path $PSScriptRoot

function Set-Text([string]$Path, [string]$Pattern, [string]$Replacement) {
    $full = Join-Path $repo $Path
    $text = [IO.File]::ReadAllText($full)
    if ($text -notmatch $Pattern) { throw "No version found in $Path" }
    [IO.File]::WriteAllText($full, ($text -replace $Pattern, $Replacement))
}

Set-Text 'res/version.h' 'NANOCAST_VERSION \d+,\d+,\d+,\d+' "NANOCAST_VERSION $numbers"
Set-Text 'res/version.h' 'NANOCAST_VERSION_STR "[^"]*"' "NANOCAST_VERSION_STR `"$Version`""
Set-Text 'blood/windows/update.blood' 'APP_VERSION: str = "[^"]*"' "APP_VERSION: str = `"$Version`""
