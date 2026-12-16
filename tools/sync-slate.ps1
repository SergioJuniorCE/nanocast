# Syncs Slate headers and the Slate demo from a Slate checkout into NanoCast (one-way: Slate -> NanoCast).
# Usage: tools\sync-slate.ps1 [-SlateRepo <checkout>] [-Check]
#   -SlateRepo defaults to ..\slate next to this repository.
#   -Check compares files without writing and exits 1 when NanoCast's copy is out of date (usable in CI).
param(
    [string]$SlateRepo = "",
    [switch]$Check
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $SlateRepo) { $SlateRepo = Join-Path (Split-Path -Parent $repoRoot) "slate" }
$SlateRepo = [System.IO.Path]::GetFullPath($SlateRepo)
if (-not (Test-Path -LiteralPath (Join-Path $SlateRepo "slate\ui.h"))) {
    throw "Slate checkout not found at $SlateRepo (expected slate\ui.h)"
}

$slateHeaders = @("theme.h", "ui.h", "gridtile.h", "gridview.h", "listview.h", "shot.h", "elements.h", "gtk\palette.h", "README.md")
$demoFiles = @("main.cpp", "build.bat")
$files = @()
foreach ($name in $slateHeaders) { $files += @{ From = "slate\$name"; To = "slate\$name" } }
foreach ($name in $demoFiles) { $files += @{ From = "examples\slate-demo\$name"; To = "examples\slate-demo\$name" } }

$drift = @()
$copied = @()
foreach ($entry in $files) {
    $src = Join-Path $SlateRepo $entry.From
    $dst = Join-Path $repoRoot $entry.To
    if (-not (Test-Path -LiteralPath $src)) { throw "Missing in Slate checkout: $src" }
    $srcHash = (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash
    $dstHash = if (Test-Path -LiteralPath $dst) { (Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash } else { "" }
    if ($srcHash -ne $dstHash) {
        if ($Check) {
            $drift += $entry.To
        } else {
            $dir = Split-Path -Parent $dst
            if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
            Copy-Item -LiteralPath $src -Destination $dst -Force
            $copied += $entry.To
        }
    }
}

if ($Check) {
    if ($drift.Count -gt 0) {
        Write-Output "Slate is out of sync with $SlateRepo. Run tools\sync-slate.ps1:"
        $drift | ForEach-Object { Write-Output "  $_" }
        exit 1
    }
    Write-Output "Slate is in sync with $SlateRepo."
    exit 0
}

if ($copied.Count -eq 0) {
    Write-Output "Slate is already in sync with $SlateRepo."
} else {
    Write-Output "Synced from $SlateRepo`:"
    $copied | ForEach-Object { Write-Output "  $_" }
}
