#Requires -Version 5.1
# Measures start time, memory, processor use and wake-ups of Bloodify or Spotify, child processes
# included. It closes and reopens the program, so only the owner runs it or allows it.
#   scripts\measure.ps1 -App Bloodify
#   scripts\measure.ps1 -App Spotify

param(
    [ValidateSet("Bloodify", "Spotify")][string]$App = "Bloodify",
    [string]$Exe = "",
    [string[]]$AppArgs = @(),
    [int]$Starts = 5,
    [int]$SettleSeconds = 12,
    [int]$SampleSeconds = 10,
    [string]$Label = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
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

$times = @()
$run = $null
for ($i = 0; $i -lt $Starts; $i++) {
    Stop-App
    $run = Start-App
    $times += $run.Ms
    if ($i -lt $Starts - 1) { Start-Sleep -Milliseconds 1500 }
}
Start-Sleep -Seconds $SettleSeconds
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
