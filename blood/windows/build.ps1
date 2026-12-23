# Builds build\nanocast.exe and build\nanocast-ext.exe. Needs Clang with lld-link, the MSVC
# C++ build tools and a Windows SDK.
#
# Blood 0.0.19 has no Windows release, but its Linux release can write a Windows program as LLVM IR.
# CI does that on Linux and passes the folder as -Ir. Without -Ir, `blood` on PATH writes it here.
param([string]$Ir)
$ErrorActionPreference = 'Stop'
if ($Ir) { $Ir = (Resolve-Path $Ir).Path }
$blood = Split-Path $PSScriptRoot
$repo = Split-Path $blood
$build = Join-Path $repo 'build'
New-Item -ItemType Directory -Force $build | Out-Null

function Find-Tool([string]$Name, [string[]]$Places) {
    $found = (Get-Command $Name -ErrorAction SilentlyContinue).Source | Select-Object -First 1
    if (-not $found) { $found = Get-Item $Places -ErrorAction SilentlyContinue | Select-Object -Last 1 -ExpandProperty FullName }
    if (-not $found) { throw "$Name not found." }
    $found
}
$clang = Find-Tool 'clang.exe' @(
    "$env:ProgramFiles\Microsoft Visual Studio\*\*\VC\Tools\Llvm\x64\bin\clang.exe", "$env:ProgramFiles\LLVM\bin\clang.exe")
$rc = Find-Tool 'rc.exe' "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\rc.exe"

if (-not $Ir) {
    $Ir = Join-Path $build 'ir'
    if (Test-Path $Ir) { Remove-Item -Recurse -Force $Ir }
    Push-Location $blood
    try {
        $env:BLOOD_CPU = 'generic'
        foreach ($part in @('windows', 'app'), @('extension', 'ext')) {
            blood build "nanocast.$($part[0]).main" --emit-ir --target x86_64-pc-windows-msvc -o (Join-Path $Ir $part[1])
            if ($LASTEXITCODE) { throw "blood build failed for $($part[0])" }
        }
    } finally { Pop-Location }
}

# rc.exe needs windows.h, which sits next to the tool's own version of the SDK.
$include = (Split-Path (Split-Path $rc)) -replace '\\bin\\', '\Include\'
foreach ($name in 'nanocast', 'nanocast-ext') {
    & $rc /nologo /i "$include\um" /i "$include\shared" /i $blood /fo "$build\$name.res" "$PSScriptRoot\$name.rc"
    if ($LASTEXITCODE) { throw "rc failed for $name" }
}

$target = '--target=x86_64-pc-windows-msvc'

function Write-Args([string]$Path, [string[]]$Lines) {
    $quoted = $Lines | ForEach-Object { '"' + $_.Replace('\', '/') + '"' }
    [IO.File]::WriteAllLines($Path, [string[]]$quoted)
}

# Compiles files side by side: each Clang gets a share of them and puts the objects in $Objects.
function Invoke-Clang([string]$Objects, [string[]]$Files, [string[]]$Flags) {
    $jobs = [Math]::Min([Environment]::ProcessorCount, $Files.Count)
    $running = for ($i = 0; $i -lt $jobs; $i++) {
        $share = for ($k = $i; $k -lt $Files.Count; $k += $jobs) { $Files[$k] }
        $list = Join-Path $Objects "$([guid]::NewGuid().ToString('N')).rsp"
        Write-Args $list (@('-c', $target) + $Flags + $share)
        $process = Start-Process $clang -ArgumentList "`"@$list`"" -WorkingDirectory $Objects -NoNewWindow -PassThru
        $null = $process.Handle  # Keeps the exit code readable.
        $process
    }
    $failed = 0
    foreach ($process in $running) { $process.WaitForExit(); if ($process.ExitCode) { $failed++ } }
    if ($failed) { throw "Clang failed; see above." }
}

function Build-Program([string]$Name, [string]$Shards, [string[]]$CSources, [string[]]$CFlags, [string[]]$Link) {
    $objects = Join-Path $build "obj-$Name"
    if (Test-Path $objects) { Remove-Item -Recurse -Force $objects }
    New-Item -ItemType Directory $objects | Out-Null
    $files = @(Get-ChildItem $Shards -Filter *.ll | Select-Object -ExpandProperty FullName)
    if (-not $files) { throw "No LLVM IR in $Shards" }
    Invoke-Clang $objects $files @('-O2', '-Wno-override-module')
    if ($CSources) { Invoke-Clang $objects $CSources $CFlags }
    $made = @(Get-ChildItem $objects | Where-Object { $_.Extension -in '.o', '.obj' } | Select-Object -ExpandProperty FullName)
    if ($made.Count -ne $files.Count + @($CSources).Count) { throw "Some files of $Name did not compile." }
    $rsp = Join-Path $build "$Name.rsp"
    Write-Args $rsp $made
    # The libraries and options `blood build` itself links with.
    & $clang $target -fms-runtime-lib=dll -fuse-ld=lld '-Wl,/Brepro,/NODEFAULTLIB:libcmt,/STACK:8388608,/OPT:REF,/OPT:SAFEICF' `
        "@$rsp" "$build\$Name.res" @Link -lkernel32 -lsynchronization -lbcrypt -lws2_32 -llegacy_stdio_definitions `
        -lmsvcrt -lucrt -lvcruntime -o "$build\$Name.exe"
    if ($LASTEXITCODE) { throw "Linking $Name failed" }
    Write-Host "Built $build\$Name.exe"
}

$package = Get-Content -Raw "$PSScriptRoot\package.blood"
if ($package -notmatch 'windows: Link \{ libs: \[([^\]]*)\]') { throw 'No libraries in windows\package.blood' }
$libs = [regex]::Matches($Matches[1], '"([^"]+)"') | ForEach-Object { "-l$($_.Groups[1].Value)" }
Build-Program 'nanocast' (Join-Path $Ir 'app') @() @() (@($libs) + '-Wl,/SUBSYSTEM:WINDOWS,/ENTRY:mainCRTStartup')

$ext = Join-Path $blood 'extension'
$sources = @('quickjs', 'libregexp', 'libunicode', 'dtoa' | ForEach-Object { "$ext\quickjs\$_.c" }) +
    @('quickjs_shim', 'extension_http', 'extension_input' | ForEach-Object { "$ext\$_.c" })
Build-Program 'nanocast-ext' (Join-Path $Ir 'ext') $sources @(
    '-std=c11', '-O1', '-w', "-I$ext\win_headers", "-I$ext\quickjs", '-DWIN32_LEAN_AND_MEAN', '-D_WIN32_WINNT=0x0601',
    '-D_GNU_SOURCE', '-DQUICKJS_NG_BUILD') @('-lwinhttp', '-lshell32', '-luser32', '-Wl,/SUBSYSTEM:CONSOLE')
