# Installs NanoCast 0.4.0, the last version with another kind of installer, then this MSI over it, and
# checks what is left. Then does it again with 0.4.0 on top of an older MSI. For a throwaway machine such as a CI runner only: it replaces the installed NanoCast.
param([Parameter(Mandatory = $true)][string]$Msi)
$ErrorActionPreference = 'Stop'
if (-not $env:CI) { throw 'This replaces the installed NanoCast, so it only runs in CI.' }
$root = Split-Path $PSScriptRoot
$app = Join-Path $env:LOCALAPPDATA 'Programs\NanoCast'
$oldEntry = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\dev.nanocast.app'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$log = Join-Path $env:RUNNER_TEMP 'msi.log'

function Confirm([string]$What, [bool]$Ok) {
    if (-not $Ok) {
        if (Test-Path $log) { Get-Content $log -Tail 80 | Write-Host }
        throw "Failed: $What"
    }
    Write-Host "ok: $What"
}
function Invoke-Msi([string]$Action, [string]$Package) {
    $done = Start-Process msiexec.exe -ArgumentList $Action, "`"$Package`"", '/qn', '/norestart', '/l*v', "`"$log`"" -PassThru
    $null = $done.Handle  # Keeps the exit code readable.
    Confirm "msiexec $Action ends" ($done.WaitForExit(120000))
    Confirm "msiexec $Action" ($done.ExitCode -eq 0)
}

gh release download v0.4.0 -R SergioJuniorCE/nanocast -p nanocast-setup-0.4.0-amd64.exe -D $env:RUNNER_TEMP --clobber
if ($LASTEXITCODE) { throw 'Could not download NanoCast 0.4.0' }
Start-Process (Join-Path $env:RUNNER_TEMP 'nanocast-setup-0.4.0-amd64.exe') -ArgumentList '/S' -Wait
Confirm '0.4.0 is installed' ((Test-Path "$app\nanocast.exe") -and (Test-Path $oldEntry))
New-ItemProperty $run -Name 'dev.nanocast.app' -Value "`"$app\NanoCast.exe`" --login" -Force | Out-Null

$package = (Resolve-Path $Msi).Path
Invoke-Msi '/i' $package
foreach ($file in 'nanocast.exe', 'nanocast-ext.exe', 'dictionary.bin') {
    $same = (Get-FileHash "$app\$file").Hash -eq (Get-FileHash "$root\build\$file").Hash
    Confirm "$file is this build's" $same
}
Confirm "0.4.0's uninstaller is gone" (-not (Test-Path "$app\Uninstall.exe") -and -not (Test-Path $oldEntry))

# The installer starts NanoCast, which takes over the startup entry.
$deadline = (Get-Date).AddSeconds(30)
while (-not (Get-ItemProperty $run).NanoCast -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
Confirm 'NanoCast runs' ([bool](Get-Process nanocast -ErrorAction SilentlyContinue))
$names = (Get-Item $run).Property
Confirm 'the startup entry moved' (($names -contains 'NanoCast') -and ($names -notcontains 'dev.nanocast.app'))

# An update is another package, even of the same version, and must keep the startup entry.
$version = [regex]::Match((Get-Content -Raw "$root\res\version.h"), 'VERSION_STR "([^"-]+)').Groups[1].Value
$update = Join-Path $env:RUNNER_TEMP 'update.msi'
& "$PSScriptRoot\build-msi.ps1" -Version $version -OutputPath $update
Invoke-Msi '/i' $update
Confirm 'the startup entry survives an update' ((Get-Item $run).Property -contains 'NanoCast')

Invoke-Msi '/x' $update
Confirm 'NanoCast is uninstalled' (-not (Test-Path "$app\nanocast.exe"))
Confirm 'its startup entry is gone' ((Get-Item $run).Property -notcontains 'NanoCast')

# 0.4.0 does not know --quit, which both this MSI and the older one under 0.4.0 run while they update.
gh release download v0.3.1 -R SergioJuniorCE/nanocast -p '*.msi' -O "$env:RUNNER_TEMP\old.msi" --clobber
if ($LASTEXITCODE) { throw 'Could not download NanoCast 0.3.1' }
foreach ($running in $true, $false) {
    Invoke-Msi '/i' "$env:RUNNER_TEMP\old.msi"
    Start-Process (Join-Path $env:RUNNER_TEMP 'nanocast-setup-0.4.0-amd64.exe') -ArgumentList '/S' -Wait
    Get-Process nanocast -ErrorAction SilentlyContinue | Stop-Process -Force
    Confirm '0.4.0 replaced the older exe' ((Get-Item "$app\nanocast.exe").VersionInfo.FileVersion -like '0.4.0*')
    if ($running) { Start-Process "$app\nanocast.exe"; Start-Sleep 3 }
    Invoke-Msi '/i' $package
    foreach ($file in 'nanocast.exe', 'nanocast-ext.exe', 'dictionary.bin') {
        $same = (Get-FileHash "$app\$file").Hash -eq (Get-FileHash "$root\build\$file").Hash
        Confirm "$file is this build's, with 0.4.0 running: $running" $same
    }
    Invoke-Msi '/x' $package
    Confirm 'NanoCast is uninstalled again' (-not (Test-Path "$app\nanocast.exe"))
}
