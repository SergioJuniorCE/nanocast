# Memory soak test for Tinycast for Windows.
# Seeds a throwaway APPDATA/LOCALAPPDATA sandbox, runs open/close cycles through the palette's real
# message handlers (WM_HOTKEY, WM_SETTEXT, WM_KEYDOWN) and records private bytes, working set and
# GDI/USER handle counts after every hide. PowerShell 5.1 compatible.
# NOTE: this opens and closes the palette on the desktop every cycle, and stops the running Tinycast
# for the duration; run it only while nobody is using the PC.
[CmdletBinding()]
param(
    [string]$Exe = "",
    [string]$MainExe = "",
    [string]$SandboxDir = "",
    [int]$Cycles = 25,
    [int]$SettleSeconds = 4,
    [int]$StepDelayMs = 180,
    [int]$WindowEvery = 5,
    [double]$LeakThresholdMB = 1.5,
    [double]$MonotonicFloorMB = 0.5,
    [int]$HandleLeakThreshold = 40,
    [switch]$KeepSandbox,
    [switch]$NoRestartMain,
    [switch]$SkipCtrlK,
    [switch]$TracePhases,
    [switch]$FailOnColdWarmup
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$script:RepoRoot = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
if (-not $Exe) { $Exe = Join-Path $script:RepoRoot "build\tinycast.exe" }
if (-not $MainExe) { $MainExe = Join-Path $script:RepoRoot "build\tinycast.exe" }
if (-not $SandboxDir) { $SandboxDir = Join-Path $env:TEMP "tinycast-memory-soak" }
$Exe = [System.IO.Path]::GetFullPath($Exe)
$SandboxDir = [System.IO.Path]::GetFullPath($SandboxDir)
if ($MainExe) { $MainExe = [System.IO.Path]::GetFullPath($MainExe) }
if ($Cycles -lt 1) { throw "Cycles must be at least 1." }

if (-not (Test-Path -LiteralPath $Exe)) { throw "Tinycast exe not found: $Exe" }

$script:RoamingDir = Join-Path $SandboxDir "AppData\Roaming"
$script:LocalDir = Join-Path $SandboxDir "AppData\Local"
$script:DataDir = Join-Path $script:RoamingDir "Tinycast"
$script:ExtDir = Join-Path $script:DataDir "extensions\soak-grid"
$script:HelperExe = Join-Path (Split-Path -Parent $Exe) "tinycast-ext.exe"

$nativeCode = @"
using System;
using System.Text;
using System.Runtime.InteropServices;

public static class TinycastSoakNative {
    [StructLayout(LayoutKind.Sequential)]
    public struct PROCESS_MEMORY_COUNTERS_EX {
        public uint cb;
        public uint PageFaultCount;
        public UIntPtr PeakWorkingSetSize;
        public UIntPtr WorkingSetSize;
        public UIntPtr QuotaPeakPagedPoolUsage;
        public UIntPtr QuotaPagedPoolUsage;
        public UIntPtr QuotaPeakNonPagedPoolUsage;
        public UIntPtr QuotaNonPagedPoolUsage;
        public UIntPtr PagefileUsage;
        public UIntPtr PeakPagefileUsage;
        public UIntPtr PrivateUsage;
    }
    [DllImport("psapi.dll", SetLastError = true)]
    public static extern bool GetProcessMemoryInfo(IntPtr hProcess, out PROCESS_MEMORY_COUNTERS_EX counters, uint cb);
    [DllImport("user32.dll")]
    public static extern uint GetGuiResources(IntPtr hProcess, uint uiFlags);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr FindWindowW(string lpClassName, string lpWindowName);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr FindWindowExW(IntPtr hWndParent, IntPtr hWndChildAfter, string lpszClass, string lpszWindow);
    public static IntPtr FindByClass(string className) { return FindWindowW(className, null); }
    public static IntPtr FindChildByClass(IntPtr parent, string className) { return FindWindowExW(parent, IntPtr.Zero, className, null); }
    [DllImport("user32.dll")]
    public static extern IntPtr GetDlgItem(IntPtr hDlg, int nIDDlgItem);
    [DllImport("user32.dll")]
    public static extern bool IsWindow(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool IsWindowVisible(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr hWnd, out uint lpdwProcessId);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr SendMessageTimeoutW(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam, uint fuFlags, uint uTimeout, out IntPtr lpdwResult);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true, EntryPoint = "SendMessageTimeoutW")]
    public static extern IntPtr SendMessageTimeoutStringW(IntPtr hWnd, uint Msg, IntPtr wParam, string lParam, uint fuFlags, uint uTimeout, out IntPtr lpdwResult);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool PostMessageW(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowTextW(IntPtr hWnd, StringBuilder lpString, int nMaxCount);
    [DllImport("user32.dll")]
    public static extern int GetWindowTextLengthW(IntPtr hWnd);
    [DllImport("user32.dll")]
    public static extern bool AttachThreadInput(uint idAttach, uint idAttachTo, bool fAttach);
    [DllImport("user32.dll")]
    public static extern bool GetKeyboardState(byte[] lpKeyState);
    [DllImport("user32.dll")]
    public static extern bool SetKeyboardState(byte[] lpKeyState);
    [DllImport("kernel32.dll")]
    public static extern uint GetCurrentThreadId();
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] public struct MSG {
        public IntPtr hwnd;
        public uint message;
        public UIntPtr wParam;
        public IntPtr lParam;
        public uint time;
        public POINT pt;
        public uint lPrivate;
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern bool PeekMessageW(out MSG lpMsg, IntPtr hWnd, uint wMsgFilterMin, uint wMsgFilterMax, uint wRemoveMsg);
    public static void EnsureMessageQueue() {
        MSG msg;
        PeekMessageW(out msg, IntPtr.Zero, 0, 0, 0);
    }
    public static string WindowText(IntPtr hWnd) {
        int len = GetWindowTextLengthW(hWnd);
        if (len <= 0) return "";
        StringBuilder sb = new StringBuilder(len + 1);
        int n = GetWindowTextW(hWnd, sb, sb.Capacity);
        return sb.ToString(0, n > 0 ? n : 0);
    }
}
"@
Add-Type -TypeDefinition $nativeCode -Language CSharp

$script:WM_HOTKEY = [uint32]0x0312
$script:WM_COMMAND = [uint32]0x0111
$script:WM_SETTEXT = [uint32]0x000C
$script:WM_KEYDOWN = [uint32]0x0100
$script:WM_SYSKEYDOWN = [uint32]0x0104
$script:WM_CLOSE = [uint32]0x0010
$script:SMTO_ABORTIFHUNG = [uint32]0x0002
$script:VK_RETURN = 0x0D
$script:VK_ESCAPE = 0x1B
$script:VK_CONTROL = 0x11
$script:VK_LCONTROL = 0xA2
$script:VK_K = 0x4B

$script:Failures = New-Object System.Collections.Generic.List[string]
$script:CoverageNotes = New-Object System.Collections.Generic.List[string]
$script:Proc = $null
$script:Palette = [IntPtr]::Zero
$script:HelperCountPeak = 0
$script:Peak = @{
    Private = [int64]0; WorkingSet = [int64]0; NativePeakWS = [int64]0;
    Gdi = 0; User = 0; Handles = 0; PrivateLabel = ""; WorkingSetLabel = ""
}
$script:InitialIdle = $null
$script:PaletteIconsSample = $null
$script:CycleSamples = New-Object System.Collections.Generic.List[object]
$script:Counts = @{
    ClipboardVerified = $false;
    SettingsOpenClose = 0; NotesOpenClose = 0; CtrlKOpenClose = 0;
    ExtensionLaunches = 0; ExtensionEnter = 0;
}
$script:CtrlKState = "untested"
$script:ClipboardFirstBytes = [int64]-1
$script:MainWasRunning = $false
$script:MainPids = @()
$script:ExistingTinycast = @()
$script:RegSnapshotDone = $false
$script:RegProtocolExisted = $false
$script:RegProtocolDefault = $null
$script:RegProtocolUrl = $null
$script:RegProtocolIcon = $null
$script:RegProtocolCommand = $null
$script:RegRunExists = $false
$script:RegRunValue = $null
$script:RegApprovedExists = $false
$script:RegApprovedValue = $null
$script:ClipboardHadText = $false
$script:ClipboardOriginal = $null
$script:SandboxExitedGracefully = $false

function Add-Failure([string]$text) {
    if (-not $script:Failures.Contains($text)) {
        $script:Failures.Add($text) | Out-Null
        Write-Host ("FAIL: " + $text) -ForegroundColor Red
    }
}

function Write-Section([string]$text) {
    Write-Host ""
    Write-Host ("=== " + $text + " ===")
}

function Get-ProcessPathSafe($proc) {
    try { return $proc.Path } catch { return $null }
}

function Get-TinycastProcesses() {
    return @(Get-Process -Name "tinycast" -ErrorAction SilentlyContinue)
}

function Get-HelperProcesses() {
    $found = New-Object System.Collections.Generic.List[object]
    foreach ($p in @(Get-Process -Name "tinycast-ext" -ErrorAction SilentlyContinue)) {
        $path = Get-ProcessPathSafe $p
        if ($path -and ($path -ieq $script:HelperExe)) { $found.Add($p) | Out-Null }
    }
    return $found
}

function Get-HelperCount() {
    $items = @(Get-HelperProcesses)
    return $items.Count
}

function Ensure-Alive() {
    if ($null -eq $script:Proc) { throw "Sandbox process was not started." }
    if ($script:Proc.HasExited) {
        $code = $null
        try { $code = $script:Proc.ExitCode } catch {}
        throw ("Sandbox Tinycast exited unexpectedly (exit code " + $code + ").")
    }
}

function Get-Sample([string]$label) {
    Ensure-Alive
    $pmc = New-Object TinycastSoakNative+PROCESS_MEMORY_COUNTERS_EX
    $pmc.cb = [uint32][System.Runtime.InteropServices.Marshal]::SizeOf([type][TinycastSoakNative+PROCESS_MEMORY_COUNTERS_EX])
    $ok = [TinycastSoakNative]::GetProcessMemoryInfo($script:Proc.Handle, [ref]$pmc, $pmc.cb)
    if (-not $ok) {
        $err = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
        throw ("GetProcessMemoryInfo failed (Win32 error " + $err + ").")
    }
    $gdi = [int][TinycastSoakNative]::GetGuiResources($script:Proc.Handle, 0)
    $user = [int][TinycastSoakNative]::GetGuiResources($script:Proc.Handle, 1)
    $helpers = Get-HelperCount
    $private = [int64]$pmc.PrivateUsage.ToUInt64()
    $ws = [int64]$pmc.WorkingSetSize.ToUInt64()
    $nativePeakWs = [int64]$pmc.PeakWorkingSetSize.ToUInt64()
    $handles = 0
    try { $handles = [int]$script:Proc.HandleCount } catch {}
    $s = [pscustomobject]@{
        Label = $label; Private = $private; WorkingSet = $ws; Gdi = $gdi; User = $user;
        Handles = $handles; Helpers = $helpers; NativePeakWorkingSet = $nativePeakWs
    }
    if ($private -gt $script:Peak.Private) { $script:Peak.Private = $private; $script:Peak.PrivateLabel = $label }
    if ($ws -gt $script:Peak.WorkingSet) { $script:Peak.WorkingSet = $ws; $script:Peak.WorkingSetLabel = $label }
    if ($nativePeakWs -gt $script:Peak.NativePeakWS) { $script:Peak.NativePeakWS = $nativePeakWs }
    if ($gdi -gt $script:Peak.Gdi) { $script:Peak.Gdi = $gdi }
    if ($user -gt $script:Peak.User) { $script:Peak.User = $user }
    if ($handles -gt $script:Peak.Handles) { $script:Peak.Handles = $handles }
    if ($helpers -gt $script:HelperCountPeak) { $script:HelperCountPeak = $helpers }
    if ($label -like "open-settings-query*") {
        if ($null -eq $script:PaletteIconsSample -or $private -gt $script:PaletteIconsSample.Private) {
            $script:PaletteIconsSample = $s
        }
    }
    return $s
}

function Wait-Condition {
    param([scriptblock]$Condition, [int]$TimeoutMs, [int]$IntervalMs = 50, [string]$What = "condition")
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt $TimeoutMs) {
        if (& $Condition) { return $true }
        Start-Sleep -Milliseconds $IntervalMs
    }
    return [bool](& $Condition)
}

function Find-WindowForSandbox([string]$className) {
    $w = [TinycastSoakNative]::FindByClass($className)
    if ($w -eq [IntPtr]::Zero) { return [IntPtr]::Zero }
    [uint32]$ownerPid = 0
    [void][TinycastSoakNative]::GetWindowThreadProcessId($w, [ref]$ownerPid)
    if ($null -ne $script:Proc -and $ownerPid -eq $script:Proc.Id) { return $w }
    return [IntPtr]::Zero
}

function Wait-WindowShown([string]$className, [int]$TimeoutMs) {
    $found = [IntPtr]::Zero
    $ok = Wait-Condition -TimeoutMs $TimeoutMs -What ($className + " window") -Condition {
        $w = Find-WindowForSandbox $className
        if ($w -ne [IntPtr]::Zero -and [TinycastSoakNative]::IsWindowVisible($w)) {
            $script:FoundWindow = $w
            return $true
        }
        return $false
    }
    if (-not $ok) { throw ("Timed out waiting for window " + $className + ".") }
    return $script:FoundWindow
}

function Wait-WindowGone([string]$className, [int]$TimeoutMs) {
    $ok = Wait-Condition -TimeoutMs $TimeoutMs -What ($className + " close") -Condition {
        return ((Find-WindowForSandbox $className) -eq [IntPtr]::Zero)
    }
    if (-not $ok) { throw ("Timed out waiting for window " + $className + " to close.") }
}

function Send-Message([IntPtr]$hwnd, [uint32]$msg, [int64]$wParam, [int64]$lParam, [int]$timeoutMs = 7000) {
    if ($hwnd -eq [IntPtr]::Zero) { throw "Send-Message on null window." }
    $result = [IntPtr]::Zero
    [void][TinycastSoakNative]::SendMessageTimeoutW($hwnd, $msg, [IntPtr]$wParam, [IntPtr]$lParam, $script:SMTO_ABORTIFHUNG, [uint32]$timeoutMs, [ref]$result)
    Ensure-Alive
}

function Send-Text([IntPtr]$hwnd, [string]$text, [int]$timeoutMs = 7000) {
    if ($hwnd -eq [IntPtr]::Zero) { throw "Send-Text on null window." }
    $result = [IntPtr]::Zero
    [void][TinycastSoakNative]::SendMessageTimeoutStringW($hwnd, $script:WM_SETTEXT, [IntPtr]::Zero, $text, $script:SMTO_ABORTIFHUNG, [uint32]$timeoutMs, [ref]$result)
    Ensure-Alive
}

function Get-EditControl() {
    $edit = [TinycastSoakNative]::GetDlgItem($script:Palette, 1)
    if ($edit -eq [IntPtr]::Zero) {
        $edit = [TinycastSoakNative]::FindChildByClass($script:Palette, "Edit")
    }
    if ($edit -eq [IntPtr]::Zero) { throw "Could not find the palette's search Edit control." }
    return $edit
}

function Send-PaletteHotkey([int]$id = 1) {
    Send-Message $script:Palette $script:WM_HOTKEY $id 0
    Start-Sleep -Milliseconds $StepDelayMs
}

function Set-Query([string]$text) {
    Ensure-Alive
    $edit = Get-EditControl
    Send-Text $edit $text
    Start-Sleep -Milliseconds $StepDelayMs
    Ensure-Alive
}

function Send-EditKey([int]$vk) {
    Ensure-Alive
    $edit = Get-EditControl
    Send-Message $edit $script:WM_KEYDOWN $vk 1
    Start-Sleep -Milliseconds $StepDelayMs
    Ensure-Alive
}

function Ensure-PaletteShown() {
    # If the palette is hidden (by us or by an unexpected deactivation), the launcher hotkey reopens it on
    # the apps root. Returns only when it is visible.
    for ($attempt = 0; $attempt -lt 3; $attempt++) {
        Ensure-Alive
        if ([TinycastSoakNative]::IsWindowVisible($script:Palette)) { return }
        Send-PaletteHotkey 1
        $ok = Wait-Condition -TimeoutMs 1500 -IntervalMs 40 -What "palette visible" -Condition {
            return [TinycastSoakNative]::IsWindowVisible($script:Palette)
        }
        if ($ok) { return }
    }
    throw "Palette did not become visible after WM_HOTKEY."
}

function Hide-Palette() {
    Ensure-Alive
    for ($i = 0; $i -lt 3; $i++) {
        if (-not [TinycastSoakNative]::IsWindowVisible($script:Palette)) { return }
        Send-PaletteHotkey 1
        Start-Sleep -Milliseconds 80
    }
    if ([TinycastSoakNative]::IsWindowVisible($script:Palette)) {
        throw "Palette stayed visible after WM_HOTKEY hide attempts."
    }
}

function Reset-ToRoot() {
    # Make the palette visible on the apps root regardless of where it currently is: from a subscreen the
    # hotkey switches to root (visible); from root it hides and a second hotkey reopens root; from hidden
    # the hotkey reopens root. Also recovers if a deactivation hide races with the switch.
    Ensure-Alive
    if (-not [TinycastSoakNative]::IsWindowVisible($script:Palette)) {
        Ensure-PaletteShown
        return
    }
    Send-PaletteHotkey 1
    Start-Sleep -Milliseconds 80
    if (-not [TinycastSoakNative]::IsWindowVisible($script:Palette)) {
        Send-PaletteHotkey 1
    }
    Ensure-PaletteShown
    Start-Sleep -Milliseconds 60
    if (-not [TinycastSoakNative]::IsWindowVisible($script:Palette)) {
        Ensure-PaletteShown
    }
}

function Set-RootQuery([string]$text) {
    for ($attempt = 0; $attempt -lt 3; $attempt++) {
        Ensure-PaletteShown
        Set-Query $text
        if ([TinycastSoakNative]::IsWindowVisible($script:Palette)) { return }
    }
    throw ("Palette stayed hidden while typing root query '" + $text + "'.")
}

function Get-RegistryValueSnapshot([string]$subkey, [string]$name) {
    $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($subkey, $false)
    if ($null -eq $key) { return @{ Exists = $false; Value = $null } }
    try {
        $names = $key.GetValueNames()
        if ($names -contains $name) {
            return @{ Exists = $true; Value = $key.GetValue($name, $null, [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames) }
        }
        return @{ Exists = $false; Value = $null }
    } finally {
        $key.Close()
    }
}

function Set-RegistryValueSnapshot([string]$subkey, [string]$name, [hashtable]$snap, [Microsoft.Win32.RegistryValueKind]$kind) {
    if ($snap.Exists) {
        $key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey($subkey)
        try { $key.SetValue($name, $snap.Value, $kind) } finally { $key.Close() }
    } else {
        $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey($subkey, $true)
        if ($null -ne $key) {
            try { $key.DeleteValue($name, $false) } finally { $key.Close() }
        }
    }
}

function Backup-RegistryState() {
    $script:RegSnapshotDone = $true
    $script:RegProtocolExisted = Test-Path -LiteralPath "HKCU:\Software\Classes\tinycast"
    $script:RegProtocolDefault = Get-RegistryValueSnapshot "Software\Classes\tinycast" ""
    $script:RegProtocolUrl = Get-RegistryValueSnapshot "Software\Classes\tinycast" "URL Protocol"
    $script:RegProtocolIcon = Get-RegistryValueSnapshot "Software\Classes\tinycast" "DefaultIcon"
    $script:RegProtocolCommand = Get-RegistryValueSnapshot "Software\Classes\tinycast\shell\open\command" ""
    $run = Get-RegistryValueSnapshot "Software\Microsoft\Windows\CurrentVersion\Run" "Tinycast"
    $script:RegRunExists = [bool]$run.Exists
    $script:RegRunValue = $run.Value
    $approved = Get-RegistryValueSnapshot "Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run" "Tinycast"
    $script:RegApprovedExists = [bool]$approved.Exists
    $script:RegApprovedValue = $approved.Value
}

function Restore-RegistryState() {
    if (-not $script:RegSnapshotDone) { return }
    try {
        if (-not $script:RegProtocolExisted) {
            $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey("Software\Classes", $true)
            if ($null -ne $key) {
                try {
                    $probe = $key.OpenSubKey("tinycast")
                    if ($null -ne $probe) {
                        $probe.Close()
                        $key.DeleteSubKeyTree("tinycast")
                    }
                } finally { $key.Close() }
            }
        } else {
            Set-RegistryValueSnapshot "Software\Classes\tinycast" "" $script:RegProtocolDefault ([Microsoft.Win32.RegistryValueKind]::String)
            Set-RegistryValueSnapshot "Software\Classes\tinycast" "URL Protocol" $script:RegProtocolUrl ([Microsoft.Win32.RegistryValueKind]::String)
            Set-RegistryValueSnapshot "Software\Classes\tinycast" "DefaultIcon" $script:RegProtocolIcon ([Microsoft.Win32.RegistryValueKind]::String)
            Set-RegistryValueSnapshot "Software\Classes\tinycast\shell\open\command" "" $script:RegProtocolCommand ([Microsoft.Win32.RegistryValueKind]::String)
        }
    } catch { Write-Host ("Warning: could not restore protocol registry key: " + $_.Exception.Message) -ForegroundColor Yellow }
    try {
        Set-RegistryValueSnapshot "Software\Microsoft\Windows\CurrentVersion\Run" "Tinycast" @{ Exists = $script:RegRunExists; Value = $script:RegRunValue } ([Microsoft.Win32.RegistryValueKind]::String)
        Set-RegistryValueSnapshot "Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run" "Tinycast" @{ Exists = $script:RegApprovedExists; Value = $script:RegApprovedValue } ([Microsoft.Win32.RegistryValueKind]::Binary)
    } catch { Write-Host ("Warning: could not restore Run registry value: " + $_.Exception.Message) -ForegroundColor Yellow }
}

function Stop-MainTinycastIfRunning() {
    $all = @(Get-TinycastProcesses)
    $script:ExistingTinycast = @()
    foreach ($p in $all) {
        $path = Get-ProcessPathSafe $p
        $row = [pscustomobject]@{ Id = $p.Id; Path = $path }
        $script:ExistingTinycast += $row
    }
    if ($script:ExistingTinycast.Count -eq 0) {
        Write-Host "Existing tinycast processes: none."
        return
    }
    Write-Host "Existing tinycast processes:"
    foreach ($row in $script:ExistingTinycast) { Write-Host ("  pid " + $row.Id + "  " + $row.Path) }
    foreach ($p in $all) {
        $path = Get-ProcessPathSafe $p
        if ($MainExe -and $path -and ($path -ieq $MainExe)) {
            $script:MainWasRunning = $true
            $script:MainPids += $p.Id
        }
    }
    if ($script:MainWasRunning) {
        Write-Host ("Main checkout Tinycast is running (pid " + ($script:MainPids -join ", ") + "); stopping it for the soak.")
        foreach ($id in $script:MainPids) {
            try { Stop-Process -Id $id -Force -ErrorAction Stop } catch { Write-Host ("Warning: Stop-Process " + $id + ": " + $_.Exception.Message) -ForegroundColor Yellow }
        }
        foreach ($id in $script:MainPids) {
            try { Wait-Process -Id $id -Timeout 5 -ErrorAction SilentlyContinue } catch {}
        }
    } else {
        Write-Host "Main checkout Tinycast was not running."
    }
}

function Seed-Sandbox() {
    if (Test-Path -LiteralPath $SandboxDir) {
        Remove-Item -LiteralPath $SandboxDir -Recurse -Force
    }
    foreach ($dir in @($script:RoamingDir, $script:LocalDir, $script:DataDir, (Join-Path $script:ExtDir "dist"), (Join-Path $script:ExtDir "assets"), (Join-Path $script:DataDir "notes"), (Join-Path $script:DataDir "clips"))) {
        New-Item -ItemType Directory -Path $dir -Force | Out-Null
    }
    $settings = @"
[General]
clipboardHistory=on
checkUpdates=0
snippetKeywords=0
[Appearance]
blur=1
[Calculator]
currency=0
[Extensions]
enabled=1
[QuickActions]
enabled=0
[Camera]
enabled=0
[AI]
enabled=0
[MCP]
enabled=0
[Dictation]
enabled=0
"@
    Set-Content -LiteralPath (Join-Path $script:DataDir "settings.ini") -Value $settings -Encoding ASCII
    $snippets = @"
[Soak Snippet]
keyword=!soak
---
Soak snippet body
===
[Second Snippet]
---
Second soak snippet text
===
"@
    Set-Content -LiteralPath (Join-Path $script:DataDir "snippets.ini") -Value $snippets -Encoding ASCII
    $manifest = @"
{
  "name": "soak-grid-ext",
  "title": "Soak Grid Extension",
  "description": "Throwaway grid fixture for the memory soak test.",
  "commands": [
    { "name": "grid", "title": "Soak Grid", "mode": "view", "description": "Grid soak tiles" }
  ]
}
"@
    Set-Content -LiteralPath (Join-Path $script:ExtDir "package.json") -Value $manifest -Encoding ASCII
    $pngBase64 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAFgwJ/lK3vAAAAAElFTkSuQmCC"
    [System.IO.File]::WriteAllBytes((Join-Path $script:ExtDir "assets\icon.png"), [System.Convert]::FromBase64String($pngBase64))
    $js = @"
const React = require("react");
const { Grid, ActionPanel, Action } = require("@raycast/api");

module.exports.default = function SoakGridCommand() {
  const items = [];
  for (let i = 1; i <= 6; i++) {
    items.push(React.createElement(Grid.Item, {
      key: String(i),
      title: "Soak Tile " + i,
      subtitle: "Tile " + i,
      content: "icon.png",
      actions: React.createElement(ActionPanel, null,
        React.createElement(Action.CopyToClipboard, { title: "Copy", content: "soak-grid-copy" }))
    }));
  }
  return React.createElement(Grid,
    { columns: 3, aspectRatio: "16/9", fit: "fill", inset: "md" },
    React.createElement(Grid.Section, { title: "Tiles" }, items));
};
"@
    Set-Content -LiteralPath (Join-Path $script:ExtDir "dist\grid.js") -Value $js -Encoding ASCII
}

function Start-SandboxProcess() {
    $maxAttempts = 30
    for ($attempt = 1; $attempt -le $maxAttempts; $attempt++) {
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $Exe
        $psi.WorkingDirectory = Split-Path -Parent $Exe
        $psi.UseShellExecute = $false
        $psi.EnvironmentVariables["APPDATA"] = $script:RoamingDir
        $psi.EnvironmentVariables["LOCALAPPDATA"] = $script:LocalDir
        $p = [System.Diagnostics.Process]::Start($psi)
        $deadline = (Get-Date).AddSeconds(3)
        $palette = [IntPtr]::Zero
        while ((Get-Date) -lt $deadline) {
            if ($p.HasExited) { break }
            $palette = [TinycastSoakNative]::FindByClass("TinycastPalette")
            if ($palette -ne [IntPtr]::Zero) {
                [uint32]$wpid = 0
                [void][TinycastSoakNative]::GetWindowThreadProcessId($palette, [ref]$wpid)
                if ($wpid -ne $p.Id) { $palette = [IntPtr]::Zero }
            }
            if ($palette -ne [IntPtr]::Zero) {
                Start-Sleep -Milliseconds 250
                if (-not $p.HasExited) {
                    $script:Proc = $p
                    $script:Palette = $palette
                    Write-Host ("Launched sandbox Tinycast pid " + $p.Id + " (attempt " + $attempt + ").")
                    return
                }
                break
            }
            Start-Sleep -Milliseconds 100
        }
        if (-not $p.HasExited) {
            try { $p.Kill(); $p.WaitForExit(2000) | Out-Null } catch {}
        }
        Write-Host ("Launch attempt " + $attempt + " did not produce the sandbox palette (another tinycast instance may hold the mutex); retrying...")
        Start-Sleep -Seconds 2
    }
    throw ("Could not launch sandbox Tinycast after " + $maxAttempts + " attempts.")
}

function Continue-Query([string]$text) {
    Set-Query $text
}

function Invoke-EnterQuery([string]$query) {
    Set-RootQuery $query
    Send-EditKey $script:VK_RETURN
}

function Get-VkKeyLParam([int]$vk) {
    return [int64](1 -bor ($vk -shl 16))
}

function Try-CtrlK([string]$context, [string]$query) {
    if ($SkipCtrlK -or $script:CtrlKState -eq "unsupported") { return $false }
    Ensure-Alive
    [void][TinycastSoakNative]::EnsureMessageQueue()
    $appeared = $false
    for ($attempt = 1; $attempt -le 3; $attempt++) {
        Ensure-PaletteShown
        Set-RootQuery $query
        $edit = Get-EditControl
        [uint32]$wpid = 0
        [uint32]$uiThread = [TinycastSoakNative]::GetWindowThreadProcessId($script:Palette, [ref]$wpid)
        $current = [TinycastSoakNative]::GetCurrentThreadId()
        $attached = $false
        $saved = New-Object byte[] 256
        [void][TinycastSoakNative]::GetKeyboardState($saved)
        try {
            $attached = [TinycastSoakNative]::AttachThreadInput($current, $uiThread, $true)
            if ($attached) {
                $keys = New-Object byte[] 256
                [Array]::Copy($saved, $keys, 256)
                $keys[$script:VK_CONTROL] = 0x80
                $keys[$script:VK_LCONTROL] = 0x80
                [void][TinycastSoakNative]::SetKeyboardState($keys)
                Start-Sleep -Milliseconds 25
                [void][TinycastSoakNative]::PostMessageW($edit, $script:WM_KEYDOWN, [IntPtr]$script:VK_K, [IntPtr](Get-VkKeyLParam $script:VK_K))
                $appeared = Wait-Condition -TimeoutMs 1000 -IntervalMs 30 -What "Ctrl+K popover" -Condition {
                    return ((Find-WindowForSandbox "TinycastActions") -ne [IntPtr]::Zero)
                }
                [void][TinycastSoakNative]::SetKeyboardState($saved)
            }
        } finally {
            if ($attached) { [void][TinycastSoakNative]::AttachThreadInput($current, $uiThread, $false) }
        }
        if ($appeared) { break }
        Start-Sleep -Milliseconds 100
    }
    if (-not $appeared) {
        if ($script:CtrlKState -eq "untested") {
            $script:CtrlKState = "unsupported"
            $script:CoverageNotes.Add("Ctrl+K popover: could not be triggered in-process via AttachThreadInput/SetKeyboardState; not covered.") | Out-Null
            Write-Host "Ctrl+K popover could not be triggered in-process; continuing without it."
        }
        return $false
    }
    Start-Sleep -Milliseconds 150
    [void](Get-Sample ("ctrlk-open " + $context))
    [void][TinycastSoakNative]::PostMessageW($script:Palette, $script:WM_KEYDOWN, [IntPtr]$script:VK_ESCAPE, [IntPtr](Get-VkKeyLParam $script:VK_ESCAPE))
    $closed = Wait-Condition -TimeoutMs 2000 -IntervalMs 30 -What "Ctrl+K close" -Condition {
        return ((Find-WindowForSandbox "TinycastActions") -eq [IntPtr]::Zero)
    }
    if (-not $closed) {
        [void][TinycastSoakNative]::PostMessageW($script:Palette, $script:WM_KEYDOWN, [IntPtr]$script:VK_ESCAPE, [IntPtr](Get-VkKeyLParam $script:VK_ESCAPE))
        $closed = Wait-Condition -TimeoutMs 2000 -IntervalMs 30 -What "Ctrl+K close retry" -Condition {
            return ((Find-WindowForSandbox "TinycastActions") -eq [IntPtr]::Zero)
        }
    }
    if (-not $closed) { throw "Ctrl+K popover did not close after Escape." }
    Start-Sleep -Milliseconds $StepDelayMs
    $script:CtrlKState = "covered"
    $script:Counts.CtrlKOpenClose++
    return $true
}

function Put-ClipboardText([int]$cycle) {
    $text = "soak clipboard cycle " + $cycle + " marker"
    if (($cycle % 5) -eq 0) {
        $pad = (" abcdefghij" * 30)
        $text = $text + $pad
    }
    $lastError = $null
    for ($attempt = 1; $attempt -le 12; $attempt++) {
        try {
            Set-Clipboard -Value $text -ErrorAction Stop
            return
        } catch {
            $lastError = $_.Exception.Message
            Start-Sleep -Milliseconds 150
        }
    }
    throw ("Set-Clipboard failed after retries: " + $lastError)
}

function Wait-ClipboardRecorded([int]$cycle) {
    $clipPath = Join-Path $script:DataDir "clipboard.bin"
    $ok = Wait-Condition -TimeoutMs 4000 -IntervalMs 100 -What "clipboard.bin write" -Condition {
        if (-not (Test-Path -LiteralPath $clipPath)) { return $false }
        try { return ((Get-Item -LiteralPath $clipPath).Length -gt 0) } catch { return $false }
    }
    if (-not $ok) {
        Add-Failure ("Clipboard listener did not record copied text on cycle " + $cycle + " (clipboard.bin missing or empty).")
        return
    }
    $script:Counts.ClipboardVerified = $true
    $len = [int64](Get-Item -LiteralPath $clipPath).Length
    if ($script:ClipboardFirstBytes -lt 0) { $script:ClipboardFirstBytes = $len }
}

function Test-SettingsWindow([string]$context) {
    if ((Find-WindowForSandbox "TinycastSettings") -ne [IntPtr]::Zero) {
        throw "Settings window already open before test."
    }
    Hide-Palette
    Start-Sleep -Milliseconds $StepDelayMs
    Send-Message $script:Palette $script:WM_COMMAND 8 0
    $hwnd = Wait-WindowShown "TinycastSettings" 5000
    Start-Sleep -Milliseconds 300
    [void](Get-Sample ("settings-open " + $context))
    [void][TinycastSoakNative]::PostMessageW($hwnd, $script:WM_CLOSE, [IntPtr]::Zero, [IntPtr]::Zero)
    Wait-WindowGone "TinycastSettings" 4000
    Start-Sleep -Milliseconds 180
    $script:Counts.SettingsOpenClose++
}

function Test-NotesWindow([string]$context) {
    if ((Find-WindowForSandbox "TinycastNotes") -ne [IntPtr]::Zero) {
        throw "Notes window already open before test."
    }
    Ensure-PaletteShown
    Invoke-EnterQuery "Open Notes"
    $hwnd = Wait-WindowShown "TinycastNotes" 5000
    Start-Sleep -Milliseconds 350
    [void](Get-Sample ("notes-open " + $context))
    [void][TinycastSoakNative]::PostMessageW($hwnd, $script:WM_CLOSE, [IntPtr]::Zero, [IntPtr]::Zero)
    Wait-WindowGone "TinycastNotes" 4000
    Start-Sleep -Milliseconds 180
    return $true
}

function Trace-Phase([string]$label) {
    if (-not $TracePhases) { return }
    $s = Get-Sample ("trace " + $label)
    Write-Host ("  trace {0,-24} private {1,8:N3} MB, work set {2,8:N3} MB, GDI {3}, USER {4}, handles {5}, helpers {6}" -f $label, ($s.Private / 1MB), ($s.WorkingSet / 1MB), $s.Gdi, $s.User, $s.Handles, $s.Helpers)
}

function Run-Cycle([int]$cycle) {
    Ensure-Alive

    # Put text on the clipboard; the listener runs even while the palette is hidden.
    Put-ClipboardText $cycle
    Start-Sleep -Milliseconds 120
    if (-not $script:Counts.ClipboardVerified) { Wait-ClipboardRecorded $cycle }
    elseif (($cycle % 5) -eq 0) { Wait-ClipboardRecorded $cycle }

    # Open the palette from hidden with WM_HOTKEY id 1.
    if ([TinycastSoakNative]::IsWindowVisible($script:Palette)) { Hide-Palette }
    Send-PaletteHotkey 1
    $shown = Wait-Condition -TimeoutMs 3000 -What "palette show" -Condition {
        return [TinycastSoakNative]::IsWindowVisible($script:Palette)
    }
    if (-not $shown) { throw ("Palette did not show at start of cycle " + $cycle + ".") }
    Trace-Phase "palette-open"

    # Apps / commands search, with icons arriving asynchronously.
    Set-RootQuery "code"
    Start-Sleep -Milliseconds 120
    Set-RootQuery "settings"
    Start-Sleep -Milliseconds 250
    [void](Get-Sample ("open-settings-query cycle " + $cycle))
    Trace-Phase "apps-queries"
    if ($script:CtrlKState -ne "unsupported") {
        [void](Try-CtrlK ("cycle " + $cycle) "settings")
        # Re-set query in case an unsupported attempt typed a k.
        Set-RootQuery "settings"
    }

    # Calculator: units and arithmetic/currency-disabled expression.
    Set-RootQuery "10 km to miles"
    Start-Sleep -Milliseconds 120
    Set-RootQuery "2*3 usd"
    Start-Sleep -Milliseconds 120
    Trace-Phase "calc-queries"

    # Rooms screen and query (saved windows/rooms screen, no window moves).
    Invoke-EnterQuery "Switch Room"
    Set-Query "room"
    Start-Sleep -Milliseconds 80
    [void](Get-Sample ("open-rooms cycle " + $cycle))
    Reset-ToRoot

    # Emoji screen and query.
    Invoke-EnterQuery "Search Emoji"
    Set-Query ":smile"
    Start-Sleep -Milliseconds 100
    [void](Get-Sample ("open-emoji cycle " + $cycle))
    Trace-Phase "emoji-open"
    Reset-ToRoot
    Trace-Phase "emoji-root"

    # Clipboard screen: open, filter by "clipboard", then leave.
    Invoke-EnterQuery "Clipboard History"
    Set-Query "clipboard"
    Start-Sleep -Milliseconds 100
    [void](Get-Sample ("open-clipboard cycle " + $cycle))
    Trace-Phase "clipboard-open"
    Reset-ToRoot

    # Snippets screen and query.
    Invoke-EnterQuery "Search Snippets"
    Set-Query "soak"
    Start-Sleep -Milliseconds 100
    [void](Get-Sample ("open-snippets cycle " + $cycle))
    Trace-Phase "snippets-open"
    Reset-ToRoot

    # Extension Grid command: Enter opens the extension host, wait for render, Enter runs the
    # tile's action, then return to root and hide; helper must exit.
    Invoke-EnterQuery "Soak Grid"
    $started = Wait-Condition -TimeoutMs 4000 -IntervalMs 80 -What "extension helper" -Condition {
        return ((Get-HelperCount) -ge 1)
    }
    if (-not $started) {
        Add-Failure ("Extension helper tinycast-ext.exe did not start on cycle " + $cycle + ".")
    } else {
        $script:Counts.ExtensionLaunches++
        Start-Sleep -Milliseconds 900
        [void](Get-Sample ("extension-open cycle " + $cycle))
        Trace-Phase "extension-open"
        Send-EditKey $script:VK_RETURN
        Start-Sleep -Milliseconds 150
        $script:Counts.ExtensionEnter++
        # The fixture's Action.CopyToClipboard calls closeMainWindow(); its close event hides
        # the palette asynchronously, so give it a moment before deciding the palette state.
        [void](Wait-Condition -TimeoutMs 1200 -IntervalMs 50 -What "extension action close" -Condition {
            return (-not [TinycastSoakNative]::IsWindowVisible($script:Palette))
        })
    }
    if ([TinycastSoakNative]::IsWindowVisible($script:Palette)) {
        Reset-ToRoot
        Trace-Phase "extension-root"
    } else {
        Trace-Phase "extension-action-closed"
    }
    $helperGone = Wait-Condition -TimeoutMs 3000 -IntervalMs 80 -What "extension helper exit" -Condition {
        return ((Get-HelperCount) -eq 0)
    }
    if (-not $helperGone) {
        Add-Failure ("Extension helper tinycast-ext.exe left running after closing the extension on cycle " + $cycle + ".")
    }
    if ([TinycastSoakNative]::IsWindowVisible($script:Palette)) {
        Hide-Palette
    }
    Start-Sleep -Milliseconds 120
    Trace-Phase "palette-hidden"

    # Periodically open and close Settings and Notes.
    if ($WindowEvery -gt 0 -and ($cycle % $WindowEvery) -eq 0) {
        Test-SettingsWindow ("cycle " + $cycle)
        Trace-Phase "settings-closed"
    }
    if ($WindowEvery -gt 0 -and ($cycle % $WindowEvery) -eq [Math]::Max(1, $WindowEvery - 2)) {
        [void](Test-NotesWindow ("cycle " + $cycle))
        $script:Counts.NotesOpenClose++
        Trace-Phase "notes-closed"
    }

    Ensure-Alive
    if ([TinycastSoakNative]::IsWindowVisible($script:Palette)) { Hide-Palette }
    Start-Sleep -Milliseconds 180
    $sample = Get-Sample ("cycle " + $cycle + " idle")
    $script:CycleSamples.Add($sample) | Out-Null
    return $sample
}

function Format-Row($s) {
    return ("{0,-28} {1,10:N3} {2,12:N3} {3,6} {4,6} {5,8} {6,8}" -f $s.Label, ($s.Private / 1MB), ($s.WorkingSet / 1MB), $s.Gdi, $s.User, $s.Handles, $s.Helpers)
}

function Get-Median($values) {
    $arr = @($values | Sort-Object)
    if ($arr.Count -eq 0) { return 0 }
    if (($arr.Count % 2) -eq 1) { return [int64]$arr[[int]($arr.Count / 2)] }
    $a = [int64]$arr[([int]($arr.Count / 2)) - 1]
    $b = [int64]$arr[[int]($arr.Count / 2)]
    return [int64](($a + $b) / 2)
}

$exitCode = 0
$summaryLines = New-Object System.Collections.Generic.List[string]
$clipboardFinalBytes = [int64]0
$clipsBlobCount = 0
$helpersAtEnd = 0

try {
    Write-Section "Memory soak setup"
    Write-Host ("Exe:       " + $Exe)
    Write-Host ("Main exe:  " + $MainExe)
    Write-Host ("Sandbox:   " + $SandboxDir)
    Write-Host ("Cycles:    " + $Cycles)

    # Preserve the user's clipboard text and the registry keys Tinycast rewrites on startup.
    try {
        $orig = Get-Clipboard -Raw -ErrorAction Stop
        if ($null -ne $orig) {
            $script:ClipboardHadText = $true
            $script:ClipboardOriginal = [string]$orig
        }
    } catch {}

    Seed-Sandbox
    Backup-RegistryState
    Stop-MainTinycastIfRunning

    Start-SandboxProcess
    Write-Host ("Waiting " + $SettleSeconds + " s for startup indexing and first paint to settle...")
    Start-Sleep -Seconds $SettleSeconds
    Ensure-Alive
    $script:InitialIdle = Get-Sample "initial idle (hidden)"

    Write-Section "Soak cycles"
    $header = ("{0,-28} {1,10} {2,12} {3,6} {4,6} {5,8} {6,8}" -f "Sample", "PrivateMB", "WorkSetMB", "GDI", "USER", "Handles", "Helpers")
    Write-Host $header
    Write-Host ("-" * $header.Length)
    Write-Host (Format-Row $script:InitialIdle)
    for ($i = 1; $i -le $Cycles; $i++) {
        $sample = Run-Cycle $i
        Write-Host (Format-Row $sample)
    }

    Write-Section "Shutdown and final checks"
    Ensure-Alive
    if ([TinycastSoakNative]::IsWindowVisible($script:Palette)) { Hide-Palette }
    Start-Sleep -Milliseconds 250
    $finalIdle = Get-Sample "final idle before quit"

    # Graceful quit through the tray Quit path (WM_COMMAND id 2) so pending clipboard history reaches disk.
    [uint32]$wpid = 0
    [void][TinycastSoakNative]::GetWindowThreadProcessId($script:Palette, [ref]$wpid)
    [void][TinycastSoakNative]::PostMessageW($script:Palette, $script:WM_COMMAND, [IntPtr]2, [IntPtr]::Zero)
    $quitOk = Wait-Condition -TimeoutMs 5000 -IntervalMs 100 -What "sandbox quit" -Condition {
        return $script:Proc.HasExited
    }
    if ($quitOk) {
        $script:SandboxExitedGracefully = $true
    } else {
        Add-Failure "Sandbox Tinycast did not exit within 5 s after the tray Quit message."
    }
    Start-Sleep -Milliseconds 300
    $helpersAtEnd = Get-HelperCount
    if ($helpersAtEnd -gt 0) {
        Add-Failure ("Helper processes still present after sandbox exit: " + $helpersAtEnd + ".")
    }

    $clipPath = Join-Path $script:DataDir "clipboard.bin"
    if (Test-Path -LiteralPath $clipPath) {
        try {
            $clipboardFinalBytes = [int64](Get-Item -LiteralPath $clipPath).Length
        } catch { $clipboardFinalBytes = 0 }
        $clipsDir = Join-Path $script:DataDir "clips"
        if (Test-Path -LiteralPath $clipsDir) {
            $clipsBlobCount = @(Get-ChildItem -LiteralPath $clipsDir -Filter "*.bin" -ErrorAction SilentlyContinue).Count
        }
        if ($Cycles -gt 1 -and $clipboardFinalBytes -le $script:ClipboardFirstBytes) {
            Add-Failure ("Clipboard history file did not grow across cycles (first " + $script:ClipboardFirstBytes + " bytes, final " + $clipboardFinalBytes + " bytes).")
        }
        if ($clipboardFinalBytes -le 0) {
            Add-Failure "Clipboard history file clipboard.bin is empty after quit."
        }
        if ($clipsBlobCount -lt 1) {
            $script:CoverageNotes.Add("Clipboard long-text off-heap blobs: no clips/*.bin file observed.") | Out-Null
        }
    } else {
        Add-Failure "Clipboard history file clipboard.bin was never written; clipboard listener check failed."
    }

    # ---- Analysis ----
    Write-Section "Memory soak results"
    $cyclesArr = $script:CycleSamples.ToArray()
    $firstCycle = $cyclesArr[0]
    $lastCycle = $cyclesArr[$cyclesArr.Count - 1]
    $first3 = @($cyclesArr | Select-Object -First 3 | ForEach-Object { $_.Private })
    $last3 = @($cyclesArr | Select-Object -Last 3 | ForEach-Object { $_.Private })
    $medianFirst3 = Get-Median $first3
    $medianLast3 = Get-Median $last3
    $deltaInitial = $lastCycle.Private - $script:InitialIdle.Private
    $deltaFirstCycle = $lastCycle.Private - $firstCycle.Private
    $warmupDelta = $firstCycle.Private - $script:InitialIdle.Private
    $deltaWS = $lastCycle.WorkingSet - $script:InitialIdle.WorkingSet
    $increases = 0
    $decreases = 0
    for ($i = 1; $i -lt $cyclesArr.Count; $i++) {
        if ($cyclesArr[$i].Private -gt $cyclesArr[$i - 1].Private) { $increases++ }
        elseif ($cyclesArr[$i].Private -lt $cyclesArr[$i - 1].Private) { $decreases++ }
    }
    $maxIdleHelpers = 0
    foreach ($c in $cyclesArr) { if ($c.Helpers -gt $maxIdleHelpers) { $maxIdleHelpers = $c.Helpers } }
    $monotonic = (($cyclesArr.Count -ge 3) -and ($increases -ge ($cyclesArr.Count - 2)) -and (($lastCycle.Private - $firstCycle.Private) -gt ($MonotonicFloorMB * 1MB)))

    $tableHeader = ("{0,-28} {1,10} {2,12} {3,6} {4,6} {5,8} {6,8}" -f "Sample", "PrivateMB", "WorkSetMB", "GDI", "USER", "Handles", "Helpers")
    Write-Host $tableHeader
    Write-Host ("-" * $tableHeader.Length)
    Write-Host (Format-Row $script:InitialIdle)
    foreach ($c in $cyclesArr) { Write-Host (Format-Row $c) }
    Write-Host (Format-Row $finalIdle)
    Write-Host ""
    Write-Host ("Initial idle (hidden, settled): {0:N3} MB private, {1:N3} MB working set, GDI {2}, USER {3}, handles {4}" -f ($script:InitialIdle.Private / 1MB), ($script:InitialIdle.WorkingSet / 1MB), $script:InitialIdle.Gdi, $script:InitialIdle.User, $script:InitialIdle.Handles)
    if ($null -ne $script:PaletteIconsSample) {
        $p = $script:PaletteIconsSample
        Write-Host ("Palette open with icons:        {0:N3} MB private, {1:N3} MB working set, GDI {2}, USER {3}, handles {4}" -f ($p.Private / 1MB), ($p.WorkingSet / 1MB), $p.Gdi, $p.User, $p.Handles)
    }
    Write-Host ("First cycle idle:               {0:N3} MB private, {1:N3} MB working set, GDI {2}, USER {3}, handles {4}" -f ($firstCycle.Private / 1MB), ($firstCycle.WorkingSet / 1MB), $firstCycle.Gdi, $firstCycle.User, $firstCycle.Handles)
    Write-Host ("Last cycle idle:                {0:N3} MB private, {1:N3} MB working set, GDI {2}, USER {3}, handles {4}" -f ($lastCycle.Private / 1MB), ($lastCycle.WorkingSet / 1MB), $lastCycle.Gdi, $lastCycle.User, $lastCycle.Handles)
    Write-Host ("Warm-up jump initial -> cycle 1:{0:N3} MB private, GDI {1}, USER {2} (one-time shell/focus/first-use warm caches)" -f ($warmupDelta / 1MB), ($firstCycle.Gdi - $script:InitialIdle.Gdi), ($firstCycle.User - $script:InitialIdle.User))
    Write-Host ("Delta last - first cycle idle:  {0:N3} MB private ({1:N0} KB)" -f ($deltaFirstCycle / 1MB), ($deltaFirstCycle / 1KB))
    Write-Host ("Delta last - initial cold idle: {0:N3} MB private ({1:N0} KB), {2:N3} MB working set" -f ($deltaInitial / 1MB), ($deltaInitial / 1KB), ($deltaWS / 1MB))
    Write-Host ("Median first 3 -> last 3 idle:  {0:N3} MB -> {1:N3} MB private" -f ($medianFirst3 / 1MB), ($medianLast3 / 1MB))
    Write-Host ("Idle steps up/down:             {0} up, {1} down across {2} cycles (monotonic climb: {3})" -f $increases, $decreases, $cyclesArr.Count, $monotonic)
    Write-Host ("Peak sampled private:           {0:N3} MB at '{1}'" -f ($script:Peak.Private / 1MB), $script:Peak.PrivateLabel)
    Write-Host ("Peak sampled working set:       {0:N3} MB at '{1}' (native peak working set {2:N3} MB)" -f ($script:Peak.WorkingSet / 1MB), $script:Peak.WorkingSetLabel, ($script:Peak.NativePeakWS / 1MB))
    Write-Host ("Peak handles:                   GDI {0}, USER {1}, process handles {2}, helper processes {3}" -f $script:Peak.Gdi, $script:Peak.User, $script:Peak.Handles, $script:HelperCountPeak)
    Write-Host ("Final idle before tray Quit:    {0:N3} MB private, {1:N3} MB working set, GDI {2}, USER {3}, handles {4}" -f ($finalIdle.Private / 1MB), ($finalIdle.WorkingSet / 1MB), $finalIdle.Gdi, $finalIdle.User, $finalIdle.Handles)
    Write-Host ("After tray Quit:                process exited = {0}, helper processes = {1}" -f $script:SandboxExitedGracefully, $helpersAtEnd)
    Write-Host ("Clipboard:                      verified = {0}, clipboard.bin first/final = {1}/{2} bytes, clips/*.bin = {3}" -f $script:Counts.ClipboardVerified, $script:ClipboardFirstBytes, $clipboardFinalBytes, $clipsBlobCount)
    Write-Host ("Windows/screens:                Settings open/close {0}, Notes open/close {1}, Ctrl+K open/close {2} ({3}); extension starts {4}, grid Enter {5}" -f $script:Counts.SettingsOpenClose, $script:Counts.NotesOpenClose, $script:Counts.CtrlKOpenClose, $script:CtrlKState, $script:Counts.ExtensionLaunches, $script:Counts.ExtensionEnter)
    Write-Host ("Not covered:                    heavy features off by default (AI/MCP/dictation/camera/quick actions), window layouts, file search/calendar/menu/window search, clipboard images/files, backup/sync/update install")
    if ($script:Counts.SettingsOpenClose -lt 1) {
        $script:CoverageNotes.Add("Settings window was not opened (Cycles too small for WindowEvery schedule).") | Out-Null
    }
    if ($script:Counts.NotesOpenClose -lt 1) {
        $script:CoverageNotes.Add("Notes window was not opened (Cycles too small for WindowEvery schedule).") | Out-Null
    }
    Write-Host ("Coverage notes:")
    if ($script:CoverageNotes.Count -eq 0) { Write-Host "  (none)" }
    foreach ($n in $script:CoverageNotes) { Write-Host ("  - " + $n) }

    # Leak checks. The cold-start idle before any show is reported separately: opening the palette the
    # first time loads Windows shell/XAML icon helpers, focus and popover resources into the process once
    # (bounded, not per-cycle). Steady-state checks use the first full cycle idle as the baseline.
    if ($FailOnColdWarmup -and [Math]::Abs($warmupDelta) -gt ($LeakThresholdMB * 1MB)) {
        Add-Failure ("Cold-start to first-cycle idle growth exceeds threshold: " + ("{0:N3}" -f ($warmupDelta / 1MB)) + " MB > " + $LeakThresholdMB + " MB.")
    }
    if ([Math]::Abs($deltaFirstCycle) -gt ($LeakThresholdMB * 1MB)) {
        Add-Failure ("Idle private memory growth from first cycle exceeds threshold: " + ("{0:N3}" -f ($deltaFirstCycle / 1MB)) + " MB > " + $LeakThresholdMB + " MB.")
    }
    if ([Math]::Abs(($medianLast3 - $medianFirst3)) -gt ($LeakThresholdMB * 1MB)) {
        Add-Failure ("Idle private memory median of last 3 vs first 3 exceeds threshold: " + ("{0:N3}" -f (($medianLast3 - $medianFirst3) / 1MB)) + " MB.")
    }
    if ($monotonic) {
        Add-Failure ("Idle private memory climbed monotonically across cycles: " + $increases + " up steps, delta " + ("{0:N3}" -f ($deltaFirstCycle / 1MB)) + " MB.")
    }
    if (($lastCycle.Gdi - $firstCycle.Gdi) -gt $HandleLeakThreshold) {
        Add-Failure ("GDI handle count grew by " + ($lastCycle.Gdi - $firstCycle.Gdi) + " from first cycle (threshold " + $HandleLeakThreshold + ").")
    }
    if (($lastCycle.User - $firstCycle.User) -gt $HandleLeakThreshold) {
        Add-Failure ("USER handle count grew by " + ($lastCycle.User - $firstCycle.User) + " from first cycle (threshold " + $HandleLeakThreshold + ").")
    }
    if ($maxIdleHelpers -gt 0) {
        Add-Failure ("Helper processes were present at an idle sample: max " + $maxIdleHelpers + ".")
    }
    if ($script:Counts.ExtensionLaunches -lt 1) {
        Add-Failure "Extension Grid command did not launch tinycast-ext.exe in any cycle."
    }
    if (-not $script:Counts.ClipboardVerified) {
        Add-Failure "Clipboard listener was not verified."
    }

    if ($script:Failures.Count -gt 0) {
        Write-Section "SOAK FAILED"
        foreach ($f in $script:Failures) { Write-Host (" - " + $f) -ForegroundColor Red }
        $exitCode = 1
    } else {
        Write-Section "SOAK PASSED"
        $exitCode = 0
    }
} catch {
    Write-Host ""
    Write-Host ("SOAK ERROR: " + $_.Exception.Message) -ForegroundColor Red
    if ($_.ScriptStackTrace) { Write-Host $_.ScriptStackTrace -ForegroundColor DarkYellow }
    $exitCode = 1
} finally {
    Write-Host ""
    Write-Section "Cleanup"
    try {
        if ($null -ne $script:Proc -and -not $script:Proc.HasExited) {
            Write-Host ("Stopping sandbox Tinycast pid " + $script:Proc.Id + "...")
            try { Stop-Process -Id $script:Proc.Id -Force -ErrorAction Stop } catch {}
            try { [void]$script:Proc.WaitForExit(3000) } catch {}
        }
        $left = @(Get-HelperProcesses)
        foreach ($h in $left) {
            try { Stop-Process -Id $h.Id -Force -ErrorAction SilentlyContinue } catch {}
        }
    } catch {}
    try {
        if ($script:ClipboardHadText) { Set-Clipboard -Value $script:ClipboardOriginal }
    } catch { Write-Host ("Warning: could not restore clipboard: " + $_.Exception.Message) -ForegroundColor Yellow }
    try { Restore-RegistryState } catch {}
    if ($script:MainWasRunning -and -not $NoRestartMain) {
        try {
            if (Test-Path -LiteralPath $MainExe) {
                Write-Host ("Restarting main checkout Tinycast: " + $MainExe)
                Start-Process -FilePath $MainExe -WorkingDirectory (Split-Path -Parent $MainExe) | Out-Null
                Start-Sleep -Milliseconds 800
            } else {
                Write-Host ("Warning: main exe not found for restart: " + $MainExe) -ForegroundColor Yellow
            }
        } catch { Write-Host ("Warning: could not restart main Tinycast: " + $_.Exception.Message) -ForegroundColor Yellow }
    } elseif ($script:MainWasRunning) {
        Write-Host "Main checkout Tinycast was running before but -NoRestartMain was set; not restarting."
    }
    if (-not $KeepSandbox) {
        try {
            if (Test-Path -LiteralPath $SandboxDir) { Remove-Item -LiteralPath $SandboxDir -Recurse -Force }
        } catch { Write-Host ("Warning: could not remove sandbox: " + $_.Exception.Message) -ForegroundColor Yellow }
    } else {
        Write-Host ("Kept sandbox: " + $SandboxDir)
    }
}
exit $exitCode
