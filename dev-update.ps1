# Builds this checkout and replaces the installed NanoCast with it (local dev
# channel). The -dev.<sha> version makes the app ignore GitHub release updates,
# so stable releases never overwrite a dev build. Needs Blood on PATH.
param(
    [switch]$Pull,
    [switch]$InstallTask,
    [switch]$RemoveTask,
    [ValidateRange(1, 1440)][int]$Minutes = 60
)
$ErrorActionPreference = 'Stop'
$taskName = 'NanoCast dev update'

if ($InstallTask -and $RemoveTask) { throw 'Use either -InstallTask or -RemoveTask.' }
if ($RemoveTask) {
    if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
        Unregister-ScheduledTask -TaskName $taskName -Confirm:$false
        Write-Host "Removed scheduled task '$taskName'."
    } else {
        Write-Host "No scheduled task '$taskName'."
    }
    return
}
if ($InstallTask) {
    $action = New-ScheduledTaskAction -Execute (Get-Process -Id $PID).Path `
        -Argument ('-NoProfile -ExecutionPolicy Bypass -File "{0}" -Pull' -f $PSCommandPath)
    $trigger = New-ScheduledTaskTrigger -Once -At (Get-Date).AddMinutes(1) -RepetitionInterval (New-TimeSpan -Minutes $Minutes)
    $principal = New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Limited
    $settings = New-ScheduledTaskSettingsSet -MultipleInstances IgnoreNew -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable
    Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $trigger -Principal $principal -Settings $settings -Force | Out-Null
    Write-Host "Scheduled '$taskName' every $Minutes minute(s) while you are logged on."
    return
}

Push-Location -LiteralPath $PSScriptRoot
try {
    if ($Pull) {
        & git pull --ff-only
        if ($LASTEXITCODE -ne 0) { throw 'git pull --ff-only failed' }
    }

    $installDir = Join-Path $env:LOCALAPPDATA 'Programs\NanoCast'
    $installedExe = Join-Path $installDir 'nanocast.exe'
    if (-not (Test-Path -LiteralPath $installedExe)) {
        throw "NanoCast is not installed at $installDir"
    }

    $base = [regex]::Match((Get-Content -Raw res\version.h), 'VERSION_STR "([^"]+)"').Groups[1].Value
    $sha = (& git rev-parse --short HEAD).Trim()
    $dirty = if (& git status --porcelain) { '-dirty' } else { '' }
    $version = "$base-dev.$sha$dirty"

    # Scheduled runs can skip unchanged clean checkouts instead of restarting the app.
    $installedVersion = (Get-Item -LiteralPath $installedExe).VersionInfo.FileVersion
    if (-not $dirty -and $installedVersion -eq $version) {
        Write-Host "NanoCast $version is already installed."
        return
    }

    # The version is stamped into two files for the build only.
    $stamped = 'res\version.h', 'blood\windows\update.blood'
    $before = $stamped | ForEach-Object { , [IO.File]::ReadAllBytes((Join-Path $PWD $_)) }
    try {
        & .\tools\set-version.ps1 $version
        & .\blood\windows\build.ps1
    } finally {
        for ($i = 0; $i -lt $stamped.Count; $i++) { [IO.File]::WriteAllBytes((Join-Path $PWD $stamped[$i]), $before[$i]) }
    }
    if (-not (Test-Path build\dictionary.bin)) { & .\res\make-dictionary.ps1 }

    $buildDir = Join-Path $PWD 'build'
    $files = 'nanocast.exe', 'nanocast-ext.exe', 'dictionary.bin'
    foreach ($name in $files) {
        if (-not (Test-Path -LiteralPath (Join-Path $buildDir $name))) {
            throw "Build output is missing $name"
        }
    }

    Get-Process -Name nanocast, nanocast-ext -ErrorAction SilentlyContinue | Stop-Process -Force
    $deadline = (Get-Date).AddSeconds(5)
    while ((Get-Process -Name nanocast, nanocast-ext -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 100
    }

    foreach ($name in $files) {
        Copy-Item -LiteralPath (Join-Path $buildDir $name) -Destination (Join-Path $installDir $name) -Force
    }

    Start-Process -FilePath $installedExe
    Write-Host "Installed dev build $version and restarted NanoCast."
} finally {
    Pop-Location
}
