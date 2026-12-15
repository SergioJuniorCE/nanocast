# Live smoke test for `tinycast.exe --dictation-helper`: binary-safe framed pipe over redirected stdio.
# PowerShell 5.1 compatible. Usage: powershell -NoProfile -ExecutionPolicy Bypass -File tests\smoke-dictation.ps1 [-Exe path]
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
$script:FinishExitTimeoutMs = 15000
$script:PromptTimeoutMs = 5000
$script:CancelExitTimeoutMs = 10000
$script:Failures = 0
$script:FrameNames = @{
    1 = 'Start'; 2 = 'Finish'; 3 = 'Cancel'; 4 = 'Started'; 5 = 'Hypothesis'
    6 = 'Result'; 7 = 'Completed'; 8 = 'FailedHResult'; 9 = 'FailedError'; 10 = 'FailedStatus'
}
$script:EmptyBytes = New-Object byte[] 0

function Write-Detail([string]$message) { Write-Host "    $message" }
function Write-Pass([string]$message) { Write-Host "PASS $message" }
function Write-Fail([string]$message) {
    Write-Host "FAIL $message"
    $script:Failures++
}

function Start-Helper {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    $psi.Arguments = '--dictation-helper'
    $psi.UseShellExecute = $false
    $psi.RedirectStandardInput = $true
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $false
    $psi.CreateNoWindow = $true
    $p = New-Object System.Diagnostics.Process
    $p.StartInfo = $psi
    if (-not $p.Start()) { throw "failed to start $Exe" }
    return [pscustomobject]@{
        Process = $p
        In = $p.StandardInput.BaseStream
        Out = $p.StandardOutput.BaseStream
        StdinClosed = $false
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
    if ($len -gt (4 -shl 20)) { throw "invalid frame length $len in $what" }
    $payload = Read-ExactUntil $h ([int]$len) $sw $timeoutMs "$what payload"
    $name = "Unknown($type)"
    if ($script:FrameNames.ContainsKey($type)) { $name = $script:FrameNames[$type] }
    return [pscustomobject]@{
        TypeByte = $type
        TypeName = $name
        Payload = $payload
        ElapsedMs = $sw.ElapsedMilliseconds
    }
}

function Describe-Frame($frame) {
    $name = $frame.TypeName
    $payload = $frame.Payload
    if ($null -eq $payload -or $payload.Length -eq 0) { return "$name()" }
    if (($frame.TypeByte -eq 7 -or $frame.TypeByte -eq 8 -or $frame.TypeByte -eq 9 -or $frame.TypeByte -eq 10) -and $payload.Length -eq 4) {
        $value = [uint32]$payload[0] -bor ([uint32]$payload[1] -shl 8) -bor ([uint32]$payload[2] -shl 16) -bor ([uint32]$payload[3] -shl 24)
        if ($frame.TypeByte -eq 8 -or $frame.TypeByte -eq 9) {
            return ('{0}(0x{1:X8})' -f $name, $value)
        }
        return "${name}($value)"
    }
    if ($frame.TypeByte -eq 5 -or $frame.TypeByte -eq 6) {
        $text = [System.Text.Encoding]::UTF8.GetString($payload)
        $text = $text.Replace("`r", '\r').Replace("`n", '\n')
        if ($text.Length -gt 80) { $text = $text.Substring(0, 80) + '...' }
        return "$name(`"$text`")"
    }
    return "$name($($payload.Length) bytes)"
}

function Test-ProcessGone($h) {
    $still = Get-Process -Id $h.Process.Id -ErrorAction SilentlyContinue
    return ($null -eq $still)
}

function Invoke-BadFirst([string]$label, [scriptblock]$sendAction) {
    $h = $null
    try {
        $h = Start-Helper
        & $sendAction $h
        $w = Wait-Exit $h $script:PromptTimeoutMs
        if (-not $w.Exited) {
            Write-Detail "FAIL $label`: helper did not exit within $($script:PromptTimeoutMs) ms"
            return $false
        }
        if ($w.ExitCode -ne 1) {
            Write-Detail "FAIL $label`: exit code $($w.ExitCode), expected 1 ($($w.ElapsedMs) ms)"
            return $false
        }
        Write-Detail "ok $label`: exit 1 in $($w.ElapsedMs) ms"
        return $true
    } catch {
        Write-Detail "FAIL $label`: $($_.Exception.Message)"
        return $false
    } finally {
        Stop-Helper $h
    }
}

function Test-ScenarioA {
    $h = $null
    try {
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        $h = Start-Helper
        Close-Stdin $h
        $w = Wait-Exit $h $script:PromptTimeoutMs
        $sw.Stop()
        if (-not $w.Exited) {
            Write-Fail "(a) close stdin immediately: helper did not exit within $($script:PromptTimeoutMs) ms"
            return
        }
        if ($w.ExitCode -ne 0) {
            Write-Fail "(a) close stdin immediately: exit code $($w.ExitCode), expected 0 ($($sw.ElapsedMilliseconds) ms)"
            return
        }
        Write-Pass "(a) close stdin immediately: exited 0 in $($sw.ElapsedMilliseconds) ms"
    } catch {
        Write-Fail "(a) close stdin immediately: $($_.Exception.Message)"
    } finally {
        Stop-Helper $h
    }
}

function Test-ScenarioB {
    $allOk = $true

    $finishFirst = {
        param($h)
        Write-Frame $h 2 $script:EmptyBytes
    }
    if (-not (Invoke-BadFirst 'first frame Finish' $finishFirst)) { $allOk = $false }

    $unknownHeader = {
        param($h)
        Write-Raw $h ([byte[]](0xFF, 0, 0, 0, 0))
    }
    if (-not (Invoke-BadFirst 'unknown frame type header' $unknownHeader)) { $allOk = $false }

    $oversizedHeader = {
        param($h)
        Write-Raw $h ([byte[]](1, 0, 0, 0x50, 0))  # Start with length 5 MiB > 4 MiB max
    }
    if (-not (Invoke-BadFirst 'oversized payload header' $oversizedHeader)) { $allOk = $false }

    $truncatedGarbage = {
        param($h)
        Write-Raw $h ([byte[]](0x41, 0x42, 0x43))
        Close-Stdin $h
    }
    if (-not (Invoke-BadFirst 'truncated header then EOF' $truncatedGarbage)) { $allOk = $false }

    if ($allOk) {
        Write-Pass "(b) non-Start first frame and malformed headers: all exited 1 promptly"
    } else {
        Write-Fail "(b) non-Start first frame and malformed headers: see failed subcases above"
    }
}

function Test-ScenarioC {
    $h = $null
    try {
        $h = Start-Helper
        $lang = [System.Text.Encoding]::UTF8.GetBytes('en-US')
        Write-Frame $h 1 $lang
        $firstSw = [System.Diagnostics.Stopwatch]::StartNew()
        $first = Read-Frame $h $script:StartTimeoutMs 'first frame after Start'
        $firstSw.Stop()
        if ($null -eq $first) {
            $w = Wait-Exit $h 1000
            Write-Fail "(c) Start(en-US): stdout closed before any frame (exited=$($w.Exited), exit=$($w.ExitCode))"
            return
        }
        Write-Detail "frame: $(Describe-Frame $first) after $($firstSw.ElapsedMilliseconds) ms"

        if ($first.TypeByte -eq 4) {
            Write-Frame $h 2 $script:EmptyBytes
            $finishSw = [System.Diagnostics.Stopwatch]::StartNew()
            $terminal = $null
            while ($true) {
                $f = Read-Frame $h $script:StartTimeoutMs 'result frame after Finish'
                if ($null -eq $f) { throw 'stdout closed after Finish before Result/Completed/Failed frame' }
                Write-Detail "frame: $(Describe-Frame $f) after $($finishSw.ElapsedMilliseconds) ms"
                if ($f.TypeByte -eq 6 -or $f.TypeByte -eq 7 -or $f.TypeByte -eq 8 -or $f.TypeByte -eq 9 -or $f.TypeByte -eq 10) {
                    $terminal = $f
                    break
                }
            }
            $w = Wait-Exit $h $script:FinishExitTimeoutMs
            if (-not $w.Exited) {
                Write-Fail "(c) Start(en-US): Started then Finish reached $($terminal.TypeName) but helper did not exit within $($script:FinishExitTimeoutMs) ms"
                return
            }
            if ($w.ExitCode -ne 0) {
                Write-Fail "(c) Start(en-US): Started then Finish reached $($terminal.TypeName) but exit code $($w.ExitCode), expected 0"
                return
            }
            Write-Pass "(c) Start(en-US)->Started->Finish->$($terminal.TypeName): first frame $($firstSw.ElapsedMilliseconds) ms, terminal $($finishSw.ElapsedMilliseconds) ms, exit 0 in $($w.ElapsedMs) ms"
        } elseif ($first.TypeByte -eq 8 -or $first.TypeByte -eq 9 -or $first.TypeByte -eq 10) {
            $w = Wait-Exit $h $script:PromptTimeoutMs
            if (-not $w.Exited) {
                Write-Fail "(c) Start(en-US)->$($first.TypeName): helper did not exit within $($script:PromptTimeoutMs) ms"
                return
            }
            if ($w.ExitCode -ne 0) {
                Write-Fail "(c) Start(en-US)->$($first.TypeName): exit code $($w.ExitCode), expected 0"
                return
            }
            Write-Pass "(c) Start(en-US)->$($first.TypeName) (speech unavailable): frame $($firstSw.ElapsedMilliseconds) ms, exit 0 in $($w.ElapsedMs) ms"
        } else {
            Write-Fail "(c) Start(en-US): unexpected first frame $(Describe-Frame $first), expected Started or Failed*"
        }
    } catch {
        Write-Fail "(c) Start(en-US): $($_.Exception.Message)"
    } finally {
        Stop-Helper $h
    }
}

function Test-ScenarioD {
    $h = $null
    try {
        $h = Start-Helper
        $lang = [System.Text.Encoding]::UTF8.GetBytes('en-US')
        Write-Frame $h 1 $lang
        $firstSw = [System.Diagnostics.Stopwatch]::StartNew()
        $first = Read-Frame $h $script:StartTimeoutMs 'first frame after Start'
        $firstSw.Stop()
        if ($null -eq $first) {
            $w = Wait-Exit $h 1000
            Write-Fail "(d) Start(en-US): stdout closed before any frame (exited=$($w.Exited), exit=$($w.ExitCode))"
            return
        }
        Write-Detail "frame: $(Describe-Frame $first) after $($firstSw.ElapsedMilliseconds) ms"

        if ($first.TypeByte -eq 4) {
            Write-Frame $h 3 $script:EmptyBytes
            $w = Wait-Exit $h $script:CancelExitTimeoutMs
            if (-not $w.Exited) {
                Write-Fail "(d) Start(en-US)->Started->Cancel: helper did not exit within $($script:CancelExitTimeoutMs) ms"
                return
            }
            if ($w.ExitCode -ne 0) {
                Write-Fail "(d) Start(en-US)->Started->Cancel: exit code $($w.ExitCode), expected 0"
                return
            }
            Write-Pass "(d) Start(en-US)->Started->Cancel: exit 0 in $($w.ElapsedMs) ms"
        } elseif ($first.TypeByte -eq 8 -or $first.TypeByte -eq 9 -or $first.TypeByte -eq 10) {
            $w = Wait-Exit $h $script:PromptTimeoutMs
            if (-not $w.Exited) {
                Write-Fail "(d) Start(en-US)->$($first.TypeName): helper did not exit within $($script:PromptTimeoutMs) ms"
                return
            }
            if ($w.ExitCode -ne 0) {
                Write-Fail "(d) Start(en-US)->$($first.TypeName): exit code $($w.ExitCode), expected 0"
                return
            }
            Write-Pass "(d) Start(en-US)->$($first.TypeName) (speech unavailable; no session to cancel): exit 0 in $($w.ElapsedMs) ms"
        } else {
            Write-Fail "(d) Start(en-US): unexpected first frame $(Describe-Frame $first), expected Started or Failed*"
        }
    } catch {
        Write-Fail "(d) Start(en-US): $($_.Exception.Message)"
    } finally {
        Stop-Helper $h
    }
}

function Test-ScenarioE {
    $h = $null
    try {
        $h = Start-Helper
        $lang = [System.Text.Encoding]::UTF8.GetBytes('en-US')
        Write-Frame $h 1 $lang
        $firstSw = [System.Diagnostics.Stopwatch]::StartNew()
        $first = Read-Frame $h $script:StartTimeoutMs 'first frame after Start'
        $firstSw.Stop()
        if ($null -eq $first) {
            $w = Wait-Exit $h 1000
            Write-Fail "(e) close stdin while active: stdout closed before any frame (exited=$($w.Exited), exit=$($w.ExitCode))"
            return
        }
        Write-Detail "frame: $(Describe-Frame $first) after $($firstSw.ElapsedMilliseconds) ms"

        if ($first.TypeByte -eq 4) {
            Close-Stdin $h
            $w = Wait-Exit $h $script:CancelExitTimeoutMs
            if (-not $w.Exited) {
                Write-Fail "(e) close stdin during active session: helper did not exit within $($script:CancelExitTimeoutMs) ms"
                return
            }
            if ($w.ExitCode -ne 0) {
                Write-Fail "(e) close stdin during active session: exit code $($w.ExitCode), expected 0"
                return
            }
            if (-not (Test-ProcessGone $h)) {
                Write-Fail "(e) close stdin during active session: helper process still present after exit"
                return
            }
            Write-Pass "(e) close stdin during active session: exited 0 in $($w.ElapsedMs) ms, no orphan"
        } elseif ($first.TypeByte -eq 8 -or $first.TypeByte -eq 9 -or $first.TypeByte -eq 10) {
            Close-Stdin $h
            $w = Wait-Exit $h $script:PromptTimeoutMs
            if (-not $w.Exited) {
                Write-Fail "(e) close stdin after $($first.TypeName): helper did not exit within $($script:PromptTimeoutMs) ms"
                return
            }
            if ($w.ExitCode -ne 0) {
                Write-Fail "(e) close stdin after $($first.TypeName): exit code $($w.ExitCode), expected 0"
                return
            }
            if (-not (Test-ProcessGone $h)) {
                Write-Fail "(e) close stdin after $($first.TypeName): helper process still present after exit"
                return
            }
            Write-Pass "(e) close stdin (speech unavailable, no active session): exited 0 in $($w.ElapsedMs) ms, no orphan"
        } else {
            Write-Fail "(e) Start(en-US): unexpected first frame $(Describe-Frame $first), expected Started or Failed*"
        }
    } catch {
        Write-Fail "(e) close stdin while active: $($_.Exception.Message)"
    } finally {
        Stop-Helper $h
    }
}

Write-Host "Smoke testing dictation helper: $Exe"
Test-ScenarioA
Test-ScenarioB
Test-ScenarioC
Test-ScenarioD
Test-ScenarioE

if ($script:Failures -gt 0) {
    Write-Host "dictation smoke: $($script:Failures) scenario(s) FAILED"
    exit 1
}
Write-Host "dictation smoke: all scenarios PASSED"
exit 0
