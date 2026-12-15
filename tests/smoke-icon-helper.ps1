# Live smoke test for `tinycast.exe --icon-helper`: binary-safe framed pipe over redirected stdio.
# PowerShell 5.1 compatible. Usage: powershell -NoProfile -ExecutionPolicy Bypass -File tests\smoke-icon-helper.ps1 [-Exe path]
param(
    [string]$Exe = ""
)
$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $repoRoot 'build\tinycast.exe' }
elseif (-not [System.IO.Path]::IsPathRooted($Exe)) { $Exe = Join-Path (Get-Location).Path $Exe }
$Exe = [System.IO.Path]::GetFullPath($Exe)
if (-not (Test-Path -LiteralPath $Exe)) {
    Write-Host "FAIL setup: helper executable not found: $Exe"
    exit 1
}

$script:StartTimeoutMs = 30000
$script:ExitTimeoutMs = 5000
$script:Failures = 0
$script:MaxPayload = (512 * 512 * 4) + 8
$script:EmptyBytes = New-Object byte[] 0
$script:FrameNames = @{ 1 = 'Request'; 2 = 'Icon'; 3 = 'Failed' }

function Write-Detail([string]$message) { Write-Host "    $message" }
function Write-Pass([string]$message) { Write-Host "PASS $message" }
function Write-Fail([string]$message) {
    Write-Host "FAIL $message"
    $script:Failures++
}

function Start-Helper {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.Arguments = '--icon-helper'
    $psi.UseShellExecute = $false
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $false
    $psi.CreateNoWindow = $true
    $p = New-Object System.Diagnostics.Process
    $p.StartInfo = $psi
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    if (-not $p.Start()) { throw "failed to start $Exe" }
    $sw.Stop()
    return [pscustomobject]@{
        Process = $p
        In = $p.StandardInput.BaseStream
        Out = $p.StandardOutput.BaseStream
        StdinClosed = $false
        SpawnMs = $sw.ElapsedMilliseconds
    }
}

function Close-Stdin($h) {
    if ($h -and -not $h.StdinClosed -and $h.In) {
        $h.StdinClosed = $true
        try { $h.In.Close() } catch { }
        try { $h.In.Dispose() } catch { }
    }
}

function Stop-Helper($h) {
    if (-not $h) { return }
    try {
        if ($h.Process -and -not $h.Process.HasExited) {
            try { $h.Process.Kill() } catch { }
            try { [void]$h.Process.WaitForExit(3000) } catch { }
        }
    } catch { }
    Close-Stdin $h
    try { if ($h.Out) { $h.Out.Dispose() } } catch { }
    try { if ($h.Process) { $h.Process.Dispose() } } catch { }
}

function Wait-Exit($h, [int]$timeoutMs) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $exited = $h.Process.WaitForExit($timeoutMs)
    $sw.Stop()
    $code = $null
    if ($exited) {
        try { $h.Process.Refresh() } catch { }
        $code = $h.Process.ExitCode
    }
    return [pscustomobject]@{ Exited = $exited; ExitCode = $code; ElapsedMs = $sw.ElapsedMilliseconds }
}

function Write-Frame($h, [int]$type, [byte[]]$payload) {
    if ($null -eq $payload) { $payload = $script:EmptyBytes }
    $length = [uint32]$payload.Length
    $header = New-Object byte[] 5
    $header[0] = [byte]$type
    $header[1] = [byte]($length -band 0xFF)
    $header[2] = [byte](($length -shr 8) -band 0xFF)
    $header[3] = [byte](($length -shr 16) -band 0xFF)
    $header[4] = [byte](($length -shr 24) -band 0xFF)
    $h.In.Write($header, 0, $header.Length)
    if ($payload.Length -gt 0) { $h.In.Write($payload, 0, $payload.Length) }
    $h.In.Flush()
}

function Write-Raw($h, [byte[]]$bytes) {
    $h.In.Write($bytes, 0, $bytes.Length)
    $h.In.Flush()
}

function Write-Request($h, [uint32]$size, [string]$name) {
    $nameBytes = [System.Text.Encoding]::UTF8.GetBytes($name)
    $payload = New-Object byte[] (4 + $nameBytes.Length)
    $payload[0] = [byte]($size -band 0xFF)
    $payload[1] = [byte](($size -shr 8) -band 0xFF)
    $payload[2] = [byte](($size -shr 16) -band 0xFF)
    $payload[3] = [byte](($size -shr 24) -band 0xFF)
    [Array]::Copy($nameBytes, 0, $payload, 4, $nameBytes.Length)
    Write-Frame $h 1 $payload
}

function Read-ExactUntil($h, [int]$count, [System.Diagnostics.Stopwatch]$sw, [int]$timeoutMs, [string]$what) {
    if ($count -eq 0) { return ,(New-Object byte[] 0) }
    $buf = New-Object byte[] $count
    $off = 0
    while ($off -lt $count) {
        $remaining = $timeoutMs - [int]$sw.ElapsedMilliseconds
        if ($remaining -le 0) { throw "timeout after $timeoutMs ms waiting for $what" }
        $task = $h.Out.ReadAsync($buf, $off, $count - $off)
        $done = $false
        try { $done = $task.Wait($remaining) } catch { throw "read error while waiting for ${what}: $($_.Exception.Message)" }
        if (-not $done) { throw "timeout after $timeoutMs ms waiting for $what" }
        $n = $task.Result
        if ($n -le 0) {
            if ($off -eq 0) { return $null }
            throw "unexpected EOF while reading $what ($off of $count bytes)"
        }
        $off += $n
    }
    return ,$buf
}

function Read-Frame($h, [int]$timeoutMs, [string]$what) {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    $header = Read-ExactUntil $h 5 $sw $timeoutMs "$what header"
    if ($null -eq $header) { return $null }
    $type = [int]$header[0]
    $len = [uint32]$header[1] -bor ([uint32]$header[2] -shl 8) -bor ([uint32]$header[3] -shl 16) -bor ([uint32]$header[4] -shl 24)
    if ($len -gt $script:MaxPayload) { throw "invalid frame length $len in $what" }
    $payload = Read-ExactUntil $h ([int]$len) $sw $timeoutMs "$what payload"
    $name = "Unknown($type)"
    if ($script:FrameNames.ContainsKey($type)) { $name = $script:FrameNames[$type] }
    return [pscustomobject]@{
        TypeByte = $type
        TypeName = $name
        Payload = $payload
        Len = $len
        ElapsedMs = $sw.ElapsedMilliseconds
    }
}

function Get-Le32([byte[]]$bytes, [int]$offset) {
    return [uint32]$bytes[$offset] -bor ([uint32]$bytes[$offset + 1] -shl 8) -bor ([uint32]$bytes[$offset + 2] -shl 16) -bor ([uint32]$bytes[$offset + 3] -shl 24)
}

function Describe-Frame($frame) {
    if ($null -eq $frame) { return 'EOF' }
    if ($frame.TypeByte -eq 2 -and $frame.Len -ge 8) {
        $w = Get-Le32 $frame.Payload 0
        $hgt = Get-Le32 $frame.Payload 4
        return "$($frame.TypeName)(${w}x${hgt}, $($frame.Len) bytes)"
    }
    if ($frame.TypeByte -eq 3 -and $frame.Len -eq 4) {
        $code = Get-Le32 $frame.Payload 0
        return ('{0}(0x{1:X8})' -f $frame.TypeName, $code)
    }
    return "$($frame.TypeName)($($frame.Len) bytes)"
}

function Get-HelperMemory($h) {
    try {
        $h.Process.Refresh()
        return [pscustomobject]@{
            PrivateMB = [math]::Round($h.Process.PrivateMemorySize64 / 1MB, 2)
            WorkingSetMB = [math]::Round($h.Process.WorkingSet64 / 1MB, 2)
        }
    } catch {
        return [pscustomobject]@{ PrivateMB = -1; WorkingSetMB = -1 }
    }
}

function Test-ProcessGone($h) {
    $still = Get-Process -Id $h.Process.Id -ErrorAction SilentlyContinue
    return ($null -eq $still)
}

function Test-ValidIcon($h, [string]$path, [uint32]$size, [string]$label) {
    $reqSw = [System.Diagnostics.Stopwatch]::StartNew()
    Write-Request $h $size $path
    $frame = Read-Frame $h $script:StartTimeoutMs "$label response"
    $reqSw.Stop()
    if ($null -eq $frame) { throw "stdout closed before response ($label)" }
    Write-Detail ("frame: {0} after {1} ms, helper spawn {2} ms" -f (Describe-Frame $frame), $reqSw.ElapsedMilliseconds, $h.SpawnMs)
    if ($frame.TypeByte -ne 2) { throw "expected Icon frame, got $(Describe-Frame $frame)" }
    if ($frame.Len -lt 8) { throw "Icon payload too short ($($frame.Len) bytes)" }
    $w = [int](Get-Le32 $frame.Payload 0)
    $hgt = [int](Get-Le32 $frame.Payload 4)
    if ($w -ne [int]$size -or $hgt -ne [int]$size) {
        throw "unexpected icon dimensions ${w}x${hgt}, expected ${size}x${size}"
    }
    $expected = 8 + ($w * $hgt * 4)
    if ($frame.Len -ne $expected) { throw "pixel byte count $($frame.Len), expected $expected" }
    $nonzero = 0
    $alpha = 0
    for ($i = 0; $i -lt $frame.Len; $i++) {
        if ($frame.Payload[$i] -ne 0) { $nonzero++ }
    }
    for ($i = 11; $i -lt $frame.Len; $i += 4) {
        if ($frame.Payload[$i] -ne 0) { $alpha++ }
    }
    if ($nonzero -eq 0) { throw "icon pixels are all zero" }
    if ($alpha -eq 0) { throw "icon pixels have no alpha" }
    Write-Detail "pixels: $($frame.Len - 8) bytes, $nonzero nonzero bytes, $alpha pixels with alpha"
    return [pscustomobject]@{
        Width = $w; Height = $hgt; RequestMs = $reqSw.ElapsedMilliseconds
        Nonzero = $nonzero; Alpha = $alpha
    }
}

function Test-ScenarioA {
    $h = $null
    try {
        $h = Start-Helper
        $icon = Test-ValidIcon $h 'C:\Windows\notepad.exe' 48 'notepad 48px'
        $mem = Get-HelperMemory $h
        Write-Detail ("helper memory: private {0} MB, working set {1} MB" -f $mem.PrivateMB, $mem.WorkingSetMB)
        Write-Pass ("(a) valid request C:\Windows\notepad.exe 48px: Icon {0}x{1} in {2} ms (spawn {3} ms), helper private {4} MB" -f $icon.Width, $icon.Height, $icon.RequestMs, $h.SpawnMs, $mem.PrivateMB)
    } catch {
        Write-Fail "(a) valid request notepad 48px: $($_.Exception.Message)"
    } finally {
        Close-Stdin $h
        $w = $null
        if ($h) { $w = Wait-Exit $h $script:ExitTimeoutMs }
        if ($h -and $w -and $w.Exited -and $w.ExitCode -ne 0) { Write-Detail "note: post-test EOF exit code $($w.ExitCode)" }
        Stop-Helper $h
    }
}

function Test-ScenarioB {
    $h = $null
    try {
        $h = Start-Helper
        $bogus = 'C:\Windows\System32\tinycast-no-such-file-12345.exe'
        Write-Request $h 48 $bogus
        $frame = Read-Frame $h $script:StartTimeoutMs 'bogus response'
        if ($null -eq $frame) { throw 'stdout closed before bogus response' }
        Write-Detail ("frame: {0} after {1} ms" -f (Describe-Frame $frame), $frame.ElapsedMs)
        if ($frame.TypeByte -ne 3) { throw "expected Failed frame for bogus name, got $(Describe-Frame $frame)" }
        if ($frame.Len -ne 4) { throw "Failed payload length $($frame.Len), expected 4" }
        if ($h.Process.HasExited) { throw 'helper exited after bogus request' }
        $icon = Test-ValidIcon $h 'C:\Windows\notepad.exe' 64 'notepad 64px after failure'
        Close-Stdin $h
        $w = Wait-Exit $h $script:ExitTimeoutMs
        if (-not $w.Exited) { throw "helper did not exit within $($script:ExitTimeoutMs) ms after EOF" }
        if ($w.ExitCode -ne 0) { throw "helper exit code $($w.ExitCode), expected 0 ($($w.ElapsedMs) ms)" }
        if (-not (Test-ProcessGone $h)) { throw 'helper process still present after exit' }
        Write-Pass ("(b) bogus parsing name -> Failed frame cleanly, then 64px Icon {0}x{1}; EOF exit 0 in {2} ms, no orphan" -f $icon.Width, $icon.Height, $w.ElapsedMs)
    } catch {
        Write-Fail "(b) bogus parsing name and follow-up: $($_.Exception.Message)"
    } finally {
        Stop-Helper $h
    }
}

function Invoke-BadFirst([string]$label, [scriptblock]$sendAction) {
    $h = $null
    try {
        $h = Start-Helper
        & $sendAction $h
        $w = Wait-Exit $h $script:ExitTimeoutMs
        if (-not $w.Exited) {
            Write-Detail "FAIL $label`: helper did not exit within $($script:ExitTimeoutMs) ms"
            return $false
        }
        if ($w.ExitCode -eq 0) {
            Write-Detail "FAIL $label`: exit code 0, expected non-zero ($($w.ElapsedMs) ms)"
            return $false
        }
        if (-not (Test-ProcessGone $h)) {
            Write-Detail "FAIL $label`: helper process still present after exit"
            return $false
        }
        Write-Detail "ok $label`: exit $($w.ExitCode) in $($w.ElapsedMs) ms"
        return $true
    } catch {
        Write-Detail "FAIL $label`: $($_.Exception.Message)"
        return $false
    } finally {
        Stop-Helper $h
    }
}

function Test-ScenarioC {
    $allOk = $true

    $unknownHeader = {
        param($h)
        Write-Raw $h ([byte[]](0xFF, 0, 0, 0, 0))
    }
    if (-not (Invoke-BadFirst 'unknown frame type header' $unknownHeader)) { $allOk = $false }

    $badRequest = {
        param($h)
        $payload = New-Object byte[] 5
        # size = 0 (invalid), name = "x"
        $payload[4] = [byte][char]'x'
        Write-Frame $h 1 $payload
    }
    if (-not (Invoke-BadFirst 'malformed request payload' $badRequest)) { $allOk = $false }

    $oversizedHeader = {
        param($h)
        # Request header with length kMaxPayload + 1 = 1048585 = 0x00100009
        Write-Raw $h ([byte[]](1, 0x09, 0x00, 0x10, 0x00))
    }
    if (-not (Invoke-BadFirst 'oversized payload header' $oversizedHeader)) { $allOk = $false }

    $truncated = {
        param($h)
        Write-Raw $h ([byte[]](0x41, 0x42, 0x43))
        Close-Stdin $h
    }
    if (-not (Invoke-BadFirst 'truncated header then EOF' $truncated)) { $allOk = $false }

    if ($allOk) {
        Write-Pass "(c) malformed/truncated first frames: all exited non-zero promptly"
    } else {
        Write-Fail "(c) malformed/truncated first frames: see failed subcases above"
    }
}

function Test-ScenarioD {
    $h = $null
    try {
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        $h = Start-Helper
        Close-Stdin $h
        $w = Wait-Exit $h $script:ExitTimeoutMs
        $sw.Stop()
        if (-not $w.Exited) {
            Write-Fail "(d) close stdin immediately: helper did not exit within $($script:ExitTimeoutMs) ms"
            return
        }
        if ($w.ExitCode -ne 0) {
            Write-Fail "(d) close stdin immediately: exit code $($w.ExitCode), expected 0 ($($sw.ElapsedMilliseconds) ms)"
            return
        }
        if (-not (Test-ProcessGone $h)) {
            Write-Fail "(d) close stdin immediately: helper process still present after exit"
            return
        }
        Write-Pass ("(d) close stdin immediately: exited 0 in {0} ms (spawn {1} ms), no orphan" -f $sw.ElapsedMilliseconds, $h.SpawnMs)
    } catch {
        Write-Fail "(d) close stdin immediately: $($_.Exception.Message)"
    } finally {
        Stop-Helper $h
    }
}

function Test-ScenarioE {
    $h = $null
    try {
        $h = Start-Helper
        $reqSw = [System.Diagnostics.Stopwatch]::StartNew()
        Write-Request $h 48 'C:\Windows\notepad.exe'
        $frame = Read-Frame $h $script:StartTimeoutMs 'response before EOF'
        $reqSw.Stop()
        if ($null -eq $frame) { throw 'stdout closed before response' }
        Write-Detail ("frame: {0} after {1} ms" -f (Describe-Frame $frame), $reqSw.ElapsedMilliseconds)
        if ($frame.TypeByte -ne 2) { throw "expected Icon frame, got $(Describe-Frame $frame)" }
        Close-Stdin $h
        $w = Wait-Exit $h $script:ExitTimeoutMs
        if (-not $w.Exited) {
            Write-Fail "(e) close stdin after valid request: helper did not exit within $($script:ExitTimeoutMs) ms"
            return
        }
        if ($w.ExitCode -ne 0) {
            Write-Fail "(e) close stdin after valid request: exit code $($w.ExitCode), expected 0"
            return
        }
        if (-not (Test-ProcessGone $h)) {
            Write-Fail "(e) close stdin after valid request: helper process still present after exit"
            return
        }
        Write-Pass ("(e) close stdin after valid request: exited 0 in {0} ms, no orphan" -f $w.ElapsedMs)
    } catch {
        Write-Fail "(e) close stdin after valid request: $($_.Exception.Message)"
    } finally {
        Stop-Helper $h
    }
}

Write-Host "Smoke testing icon helper: $Exe"
Test-ScenarioA
Test-ScenarioB
Test-ScenarioC
Test-ScenarioD
Test-ScenarioE

if ($script:Failures -gt 0) {
    Write-Host "icon smoke: $($script:Failures) scenario(s) FAILED"
    exit 1
}
Write-Host "icon smoke: all scenarios PASSED"
exit 0
