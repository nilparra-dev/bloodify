#Requires -Version 5.1
# Measures start time, memory, processor use and wake-ups of Bloodify or Spotify, child processes
# included. It closes and reopens the program, so only the owner runs it or allows it.
#   scripts\measure.ps1 -App Bloodify
#   scripts\measure.ps1 -App Spotify
#   scripts\measure.ps1 -Scroll
# -Play measures with music instead, and times play and pause until the speakers follow. It resumes
# whatever the program played last, so other sound on the PC spoils it. It stops if
# %LOCALAPPDATA%\Bloodify\rate-gate holds a future Spotify quota deadline.
# -Scroll measures what a moving list costs, in Home and in a playlist and at two window sizes. It
# opens Bloodify with --demo, which never asks Spotify for anything, so it also runs during a wait.

param(
    [ValidateSet("Bloodify", "Spotify")][string]$App = "Bloodify",
    [string]$Exe = "",
    [string[]]$AppArgs = @(),
    [int]$Starts = 5,
    [int]$SettleSeconds = 12,
    [int]$SampleSeconds = 10,
    [switch]$Play,
    [switch]$Scroll,
    [string]$Label = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if ($Scroll) {
    if ($App -ne "Bloodify" -or $Play) { throw "-Scroll only measures the Bloodify demo" }
    $AppArgs = @("--demo")
}
function Stop-IfQuotaWait {
    if ($Scroll) { return }
    $path = Join-Path $env:LOCALAPPDATA "Bloodify\rate-gate"
    if (-not (Test-Path -LiteralPath $path)) { return }
    $until = 0L
    $raw = Get-Content -LiteralPath $path -Raw -ErrorAction SilentlyContinue
    if ($null -eq $raw) { return }
    if (-not [long]::TryParse($raw.Trim(), [ref]$until)) { return }
    if ($until -le [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()) { return }
    $at = [DateTimeOffset]::FromUnixTimeMilliseconds($until).ToLocalTime().ToString("HH:mm")
    Write-Host "Spotify quota wait is active until $at; stopping so the measurement does not spend more requests."
    foreach ($name in @("Bloodify", "Bloodify-new", "Bloodify-pulido", "spotifast", "Psst", "soloist")) {
        Get-Process -Name $name -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    }
    exit 2
}
Stop-IfQuotaWait
if (-not $Exe) {
    $Exe = if ($App -eq "Spotify") { Join-Path $env:APPDATA "Spotify\Spotify.exe" } else { Join-Path $root "build\Bloodify.exe" }
}
$Exe = (Resolve-Path -LiteralPath $Exe).Path
if (-not $Label) { $Label = $App }

Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class PerfWin {
    delegate bool EnumProc(IntPtr h, IntPtr p);
    [StructLayout(LayoutKind.Sequential)] struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr p);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr h, uint m, IntPtr w, IntPtr l, uint f, uint t, out IntPtr r);
    // Sends the play or pause command of a media keyboard to one window.
    public static void MediaCommand(IntPtr h, int command) {
        IntPtr r; SendMessageTimeoutW(h, 0x0319, h, (IntPtr)(command << 16), 2, 2000, out r);
    }
    [ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] class DeviceEnumerator { }
    [ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IDevices { int Skip(); int GetDefaultAudioEndpoint(int flow, int role, out IDevice device); }
    [ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IDevice { int Activate(ref Guid id, int context, IntPtr p, [MarshalAs(UnmanagedType.IUnknown)] out object found); }
    [ComImport, Guid("C02216F6-8C67-4B5B-9D00-D008E73E0064"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IMeter { int GetPeakValue(out float peak); }
    static IMeter meter;
    // Loudest sample the default speakers are playing now, from 0 to 1.
    public static float Peak() {
        if (meter == null) {
            IDevice device; object found; Guid id = typeof(IMeter).GUID;
            ((IDevices)new DeviceEnumerator()).GetDefaultAudioEndpoint(0, 1, out device);
            device.Activate(ref id, 23, IntPtr.Zero, out found);
            meter = (IMeter)found;
        }
        float peak; meter.GetPeakValue(out peak); return peak;
    }
    [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int g, uint flags);
    public static void Resize(IntPtr h, int w, int g) { SetWindowPos(h, IntPtr.Zero, 0, 0, w, g, 0x14); }
    [DllImport("kernel32.dll")] static extern bool QueryProcessCycleTime(IntPtr process, out ulong cycles);
    public static double Cycles(IntPtr process) { ulong c; QueryProcessCycleTime(process, out c); return c; }
    static IntPtr At(int x, int y) { return (IntPtr)((y << 16) | (x & 0xFFFF)); }
    public static void Click(IntPtr h, int x, int y) {
        PostMessageW(h, 0x200, IntPtr.Zero, At(x, y)); System.Threading.Thread.Sleep(60);
        PostMessageW(h, 0x201, (IntPtr)1, At(x, y)); System.Threading.Thread.Sleep(60);
        PostMessageW(h, 0x202, IntPtr.Zero, At(x, y)); System.Threading.Thread.Sleep(60);
        PostMessageW(h, 0x200, IntPtr.Zero, At(700, 4));
    }
    // Turns the wheel over the page, `turns` times twenty notches down and twenty up.
    public static void Wheel(IntPtr h, int turns) {
        RECT r; GetWindowRect(h, out r);
        for (int i = 0; i < turns * 40; i++) {
            PostMessageW(h, 0x20A, (IntPtr)((i % 40 < 20 ? -120 : 120) << 16), At(r.L + 800, r.T + 450));
            System.Threading.Thread.Sleep(25);
        }
    }
    // The first visible window of a process that is large enough to be its main one.
    public static IntPtr MainWindow(uint pid) {
        IntPtr found = IntPtr.Zero;
        EnumWindows((h, p) => {
            uint owner; GetWindowThreadProcessId(h, out owner);
            if (owner != pid || !IsWindowVisible(h)) return true;
            RECT r; GetWindowRect(h, out r);
            if (r.R - r.L < 300 || r.B - r.T < 300) return true;
            found = h; return false;
        }, IntPtr.Zero);
        return found;
    }
}
'@

function Stop-App {
    $names = if ($App -eq "Spotify") { @("Spotify") } else { @([IO.Path]::GetFileNameWithoutExtension($Exe), "Bloodify", "soloist") }
    Get-Process -Name $names -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    $limit = [Diagnostics.Stopwatch]::StartNew()
    while ((Get-Process -Name $names -ErrorAction SilentlyContinue) -and $limit.ElapsedMilliseconds -lt 5000) { Start-Sleep -Milliseconds 50 }
    Start-Sleep -Milliseconds 700
}

function Start-App {
    $info = New-Object Diagnostics.ProcessStartInfo $Exe
    $info.UseShellExecute = $false
    $info.Arguments = $AppArgs -join " "
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $process = [Diagnostics.Process]::Start($info)
    $window = [IntPtr]::Zero
    while ($window -eq [IntPtr]::Zero -and $clock.ElapsedMilliseconds -lt 30000) {
        if ($process.HasExited) { throw "$App closed before it showed a window (code $($process.ExitCode))" }
        $window = [PerfWin]::MainWindow([uint32]$process.Id)
        if ($window -eq [IntPtr]::Zero) { [Threading.Thread]::Sleep(2) }
    }
    if ($window -eq [IntPtr]::Zero) { throw "$App showed no window in 30 seconds" }
    [pscustomobject]@{ Process = $process; Window = $window; Ms = $clock.Elapsed.TotalMilliseconds }
}

function Get-Tree([int]$rootId) {
    $all = Get-CimInstance Win32_Process -Property ProcessId, ParentProcessId
    $ids = New-Object Collections.Generic.List[int]
    $ids.Add($rootId)
    for ($i = 0; $i -lt $ids.Count; $i++) {
        foreach ($p in $all) { if ($p.ParentProcessId -eq $ids[$i] -and -not $ids.Contains([int]$p.ProcessId)) { $ids.Add([int]$p.ProcessId) } }
    }
    , $ids.ToArray()
}

function Get-Snapshot([int[]]$ids) {
    $cpu = 0.0
    foreach ($p in Get-Process -Id $ids -ErrorAction SilentlyContinue) { $cpu += $p.TotalProcessorTime.TotalMilliseconds }
    $switches = 0.0
    foreach ($t in Get-CimInstance Win32_PerfRawData_PerfProc_Thread -Property IDProcess, ContextSwitchesPersec) {
        if ($ids -contains [int]$t.IDProcess) { $switches += [double]$t.ContextSwitchesPersec }
    }
    [pscustomobject]@{ Cpu = $cpu; Switches = $switches; At = [Diagnostics.Stopwatch]::GetTimestamp() }
}

function Measure-State([string]$state, [int]$rootId) {
    $ids = Get-Tree $rootId
    $a = Get-Snapshot $ids
    Start-Sleep -Seconds $SampleSeconds
    $b = Get-Snapshot $ids
    $seconds = ($b.At - $a.At) / [Diagnostics.Stopwatch]::Frequency
    $memory = Get-CimInstance Win32_PerfRawData_PerfProc_Process -Property IDProcess, WorkingSetPrivate, PrivateBytes | Where-Object { $ids -contains [int]$_.IDProcess }
    $gpu = 0.0
    try {
        foreach ($g in Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUProcessMemory -ErrorAction Stop) {
            if ($g.Name -match '^pid_(\d+)_' -and $ids -contains [int]$Matches[1]) { $gpu += [double]$g.DedicatedUsage + [double]$g.SharedUsage }
        }
    } catch { $gpu = [double]::NaN }
    [pscustomobject]@{
        App = $Label
        State = $state
        Processes = $ids.Count
        RamMB = [math]::Round(($memory | Measure-Object WorkingSetPrivate -Sum).Sum / 1MB, 1)
        CommitMB = [math]::Round(($memory | Measure-Object PrivateBytes -Sum).Sum / 1MB, 1)
        GpuMB = [math]::Round($gpu / 1MB, 1)
        # Share of one core, not of the whole processor.
        CpuPercentOfCore = [math]::Round(($b.Cpu - $a.Cpu) / ($seconds * 10), 2)
        SwitchesPerSecond = [math]::Round(($b.Switches - $a.Switches) / $seconds)
    }
}

function Send-Playback([string]$command) {
    if ($App -eq "Spotify") {
        [PerfWin]::MediaCommand($run.Window, $(if ($command -eq "play") { 46 } else { 47 }))
    } else {
        Start-Process $Exe -ArgumentList "--command=play_pause" -WindowStyle Hidden
    }
}

# Milliseconds until the speakers sound, or stay silent for 300 ms. -1 when they never do.
function Wait-Sound([bool]$sounding, [Diagnostics.Stopwatch]$clock) {
    $quietSince = -1
    while ($clock.ElapsedMilliseconds -lt 15000) {
        $loud = [PerfWin]::Peak() -gt 0.0005
        $now = $clock.ElapsedMilliseconds
        if ($sounding -and $loud) { return $now }
        if ($loud) { $quietSince = -1 } elseif ($quietSince -lt 0) { $quietSince = $now }
        if (-not $sounding -and $quietSince -ge 0 -and $now - $quietSince -ge 300) { return $quietSince }
        [Threading.Thread]::Sleep(4)
    }
    -1
}

function Measure-Playback {
    if ([PerfWin]::Peak() -gt 0.0005) { throw "something else is making sound; stop it first" }
    $first = [Diagnostics.Stopwatch]::StartNew()
    Send-Playback "play"
    $firstMs = Wait-Sound $true $first
    if ($firstMs -lt 0) { throw "$App did not make a sound within 15 seconds" }
    Start-Sleep -Seconds 5
    $rows = @(Measure-State "open, playing" $run.Process.Id)
    [void][PerfWin]::ShowWindow($run.Window, 6)
    Start-Sleep -Seconds 2
    $rows += Measure-State "minimised, playing" $run.Process.Id
    $pauses = @(); $plays = @()
    for ($i = 0; $i -lt 3; $i++) {
        $clock = [Diagnostics.Stopwatch]::StartNew(); Send-Playback "pause"; $pauses += Wait-Sound $false $clock
        Start-Sleep -Milliseconds 700
        $clock = [Diagnostics.Stopwatch]::StartNew(); Send-Playback "play"; $plays += Wait-Sound $true $clock
        Start-Sleep -Milliseconds 700
    }
    Send-Playback "pause"
    Start-Sleep -Milliseconds 800
    "{0}: first sound {1} ms after play; then pause {2} ms, play {3} ms" -f $Label, $firstMs, ($pauses -join "/"), ($plays -join "/")
    $rows | Format-Table -AutoSize | Out-String -Width 200
}

# Processor use while the wheel turns, as a share of one core. It counts cycles: Windows charges its
# processor time by the clock tick, which is as long as a frame and gives a different answer each run.
function Measure-Scroll([string]$page) {
    $coreHz = (Get-CimInstance Win32_Processor | Select-Object -First 1).MaxClockSpeed * 1e6
    foreach ($size in @(@(1400, 900), @(1920, 1102))) {
        [PerfWin]::Resize($run.Window, $size[0], $size[1])
        Start-Sleep -Milliseconds 700
        [PerfWin]::Wheel($run.Window, 1)
        Start-Sleep -Milliseconds 700
        $shares = foreach ($i in 1..3) {
            $before = [PerfWin]::Cycles($run.Process.Handle)
            $clock = [Diagnostics.Stopwatch]::StartNew()
            [PerfWin]::Wheel($run.Window, 2)
            Start-Sleep -Milliseconds 300
            ([PerfWin]::Cycles($run.Process.Handle) - $before) / ($clock.Elapsed.TotalSeconds * $coreHz) * 100
            Start-Sleep -Milliseconds 500
        }
        $shares = @($shares | Sort-Object)
        [pscustomobject]@{ Page = $page; Window = "$($size[0])x$($size[1])"; CpuPercentOfCore = [math]::Round($shares[1], 1); Lowest = [math]::Round($shares[0], 1); Highest = [math]::Round($shares[2], 1) }
    }
}

if ($Scroll) {
    Stop-App
    $run = Start-App
    try {
        Start-Sleep -Seconds 2
        $rows = @(Measure-Scroll "Home")
        [PerfWin]::Resize($run.Window, 1400, 900)
        Start-Sleep -Milliseconds 500
        [PerfWin]::Click($run.Window, 130, 420)
        Start-Sleep -Seconds 1
        $rows += Measure-Scroll "Playlist"
    } finally { Stop-App }
    $rows | Format-Table -AutoSize | Out-String -Width 200
    return
}

$times = @()
$run = $null
for ($i = 0; $i -lt $Starts; $i++) {
    Stop-IfQuotaWait
    Stop-App
    $run = Start-App
    $times += $run.Ms
    Stop-IfQuotaWait
    if ($i -lt $Starts - 1) { Start-Sleep -Milliseconds 1500 }
}
Start-Sleep -Seconds $SettleSeconds
Stop-IfQuotaWait
if ($Play) {
    try { Measure-Playback } finally { Stop-App }
    return
}
$cpuStart = (Get-Snapshot (Get-Tree $run.Process.Id)).Cpu
$rows = @(Measure-State "open, idle" $run.Process.Id)
[void][PerfWin]::ShowWindow($run.Window, 6)
Start-Sleep -Seconds 3
$rows += Measure-State "minimised" $run.Process.Id
Stop-App

$sorted = $times | Sort-Object
"{0}: window after {1:N0} ms (median of {2}; {3:N0} to {4:N0}), {5:N0} ms of processor time in the first {6} s" -f `
    $Label, $sorted[[int][math]::Floor($sorted.Count / 2)], $sorted.Count, $sorted[0], $sorted[-1], $cpuStart, $SettleSeconds
$rows | Format-Table -AutoSize | Out-String -Width 200
