# Builds blood\build\nanocast.exe with NanoCast's icon, version and manifest.
# Needs blood on PATH and a Windows SDK for rc.exe.
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot)
New-Item -ItemType Directory -Force build | Out-Null
$rc = (Get-Command rc.exe -ErrorAction SilentlyContinue).Source
if (-not $rc) {
    $rc = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\rc.exe" |
        Sort-Object { [version]$_.Directory.Parent.Name } | Select-Object -Last 1 -ExpandProperty FullName
}
if (-not $rc) { throw 'rc.exe not found: install a Windows 10 or 11 SDK.' }
$kit = Split-Path (Split-Path $rc)
$include = $kit -replace '\\bin\\', '\Include\'
& $rc /nologo /i "$include\um" /i "$include\shared" /i . /fo build\nanocast.res windows\nanocast.rc
if ($LASTEXITCODE) { exit $LASTEXITCODE }
# A package file may not name linker options, so they go through lld-link's own variable. It
# reads them first, and /FORCE:MULTIPLERES keeps the first of two manifests: ours, not Blood's.
$env:LINK = "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /FORCE:MULTIPLERES `"$PWD\build\nanocast.res`""
blood build nanocast.windows.main -o build\nanocast.exe
exit $LASTEXITCODE
