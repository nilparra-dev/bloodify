#Requires -Version 5.1
# Compares Bloodify with the Spotify app and the best known alternative clients: time until the
# window has content, memory, graphics memory and idle processor use, child processes included.
# It closes and opens every program, so only the owner runs it or allows it. It stops if
# %LOCALAPPDATA%\Bloodify\rate-gate holds a future Spotify quota deadline.
#   scripts\compare.ps1
#   scripts\compare.ps1 -Only Bloodify,psst -Starts 9
#
# Unpack the other clients from their own release pages, github.com/crmne/spotifast and
# github.com/jpochyla/psst, anywhere under build\rivals\spotifast and build\rivals\psst. A program
# that is missing is skipped. To tell when a window has content the script reads that window's own
# pixels, and keeps none. A client without an account opens an almost empty page, which is faster.

param([string[]]$Only = @(), [int]$Starts = 5, [int]$Settle = 12, [int]$Sample = 6)
$root = Split-Path -Parent $PSScriptRoot
function Stop-IfQuotaWait {
    $path = Join-Path $env:LOCALAPPDATA 'Bloodify\rate-gate'
    if (-not (Test-Path -LiteralPath $path)) { return }
    $until = 0L
    $raw = (Get-Content -LiteralPath $path -Raw -ErrorAction SilentlyContinue)
    if ($null -eq $raw) { return }
    if (-not [long]::TryParse($raw.Trim(), [ref]$until)) { return }
    if ($until -le [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()) { return }
    $at = [DateTimeOffset]::FromUnixTimeMilliseconds($until).ToLocalTime().ToString('HH:mm')
    Write-Host "Spotify quota wait is active until $at; stopping so the comparison does not spend more requests."
    foreach ($name in @('Bloodify', 'Spotify', 'spotifast', 'Psst')) {
        Get-Process -Name $name -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    }
    exit 2
}
Stop-IfQuotaWait
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;using System.Collections.Generic;using System.Drawing;using System.Drawing.Imaging;using System.Runtime.InteropServices;using System.Text;
public static class B{
 delegate bool E(IntPtr h,IntPtr p);[StructLayout(LayoutKind.Sequential)]public struct R{public int L,T,Rt,Bt;}
 [DllImport("user32")]static extern bool EnumWindows(E f,IntPtr p);[DllImport("user32")]static extern bool IsWindowVisible(IntPtr h);[DllImport("user32")]static extern bool GetWindowRect(IntPtr h,out R r);[DllImport("user32")]static extern uint GetWindowThreadProcessId(IntPtr h,out uint p);[DllImport("user32",CharSet=CharSet.Unicode)]static extern int GetClassNameW(IntPtr h,StringBuilder s,int n);
 [DllImport("user32")]static extern bool PrintWindow(IntPtr h,IntPtr dc,uint f);[DllImport("user32")]public static extern bool SetProcessDPIAware();
 [DllImport("kernel32")]static extern IntPtr OpenProcess(uint a,bool b,int p);[DllImport("kernel32")]static extern bool SetProcessWorkingSetSize(IntPtr h,IntPtr a,IntPtr b);[DllImport("kernel32")]static extern bool CloseHandle(IntPtr h);[DllImport("kernel32")]static extern bool QueryProcessCycleTime(IntPtr h,out ulong c);
 public static bool Trim(int pid){var h=OpenProcess(0x0500,false,pid);if(h==IntPtr.Zero)return false;var ok=SetProcessWorkingSetSize(h,(IntPtr)(-1),(IntPtr)(-1));CloseHandle(h);return ok;}
 public static IntPtr Find(HashSet<uint> pids){IntPtr best=IntPtr.Zero;long area=0;EnumWindows((h,p)=>{uint q;GetWindowThreadProcessId(h,out q);if(!pids.Contains(q)||!IsWindowVisible(h))return true;var c=new StringBuilder(80);GetClassNameW(h,c,80);if(c.ToString()=="ConsoleWindowClass")return true;R r;GetWindowRect(h,out r);long a=(long)(r.Rt-r.L)*(r.Bt-r.T);if(r.Rt-r.L>250&&r.Bt-r.T>200&&a>area){area=a;best=h;}return true;},IntPtr.Zero);return best;}
 // Share of the window's own pixels that differ from its most common colour, in thousandths. Nothing is stored.
 public static int Content(IntPtr h){R r;GetWindowRect(h,out r);int w=r.Rt-r.L,g=r.Bt-r.T;if(w<=0||g<=0)return -1;using(var b=new Bitmap(w,g,PixelFormat.Format32bppRgb)){using(var x=Graphics.FromImage(b)){var dc=x.GetHdc();bool ok=PrintWindow(h,dc,2);x.ReleaseHdc(dc);if(!ok)return -1;}
  var d=b.LockBits(new Rectangle(0,0,w,g),ImageLockMode.ReadOnly,b.PixelFormat);var s=new int[w*g];Marshal.Copy(d.Scan0,s,0,s.Length);b.UnlockBits(d);var n=new Dictionary<int,int>();int t=0;for(int y=48;y<g-8;y+=5)for(int i=8;i<w-8;i+=5){int c=s[y*w+i]&0xF8F8F8;int k;n.TryGetValue(c,out k);n[c]=k+1;t++;}int m=0;foreach(var v in n.Values)if(v>m)m=v;return t==0?-1:(int)(1000L*(t-m)/t);}}
}
'@
[void][B]::SetProcessDPIAware()
function Find-Exe([string]$folder, [string]$name) {
    (Get-ChildItem (Join-Path $root "build\rivals\$folder") -Recurse -Filter $name -ErrorAction SilentlyContinue | Select-Object -First 1).FullName
}
$apps = [ordered]@{
    'Bloodify'  = Join-Path $root "build\Bloodify.exe"
    'Spotify'   = Join-Path $env:APPDATA "Spotify\Spotify.exe"
    'spotifast' = Find-Exe "spotifast" "spotifast.exe"
    'psst'      = Find-Exe "psst" "Psst.exe"
}
function Tree($id){$all=Get-CimInstance Win32_Process -Property ProcessId,ParentProcessId;$l=New-Object Collections.Generic.List[int];$l.Add($id);for($i=0;$i -lt $l.Count;$i++){foreach($p in $all){if($p.ParentProcessId -eq $l[$i] -and -not $l.Contains([int]$p.ProcessId)){$l.Add([int]$p.ProcessId)}}};$l.ToArray()}
function Mem($ids){$m=Get-CimInstance Win32_PerfRawData_PerfProc_Process -Property IDProcess,WorkingSetPrivate,PrivateBytes|?{$ids -contains [int]$_.IDProcess};@([math]::Round(($m|measure WorkingSetPrivate -Sum).Sum/1MB,1),[math]::Round(($m|measure PrivateBytes -Sum).Sum/1MB,1))}
function Cpu($ids){(Get-Process -Id $ids -EA SilentlyContinue|%{$_.TotalProcessorTime.TotalMilliseconds}|measure -Sum).Sum}
function Gpu($ids){$g=0.0;foreach($x in Get-CimInstance Win32_PerfRawData_GPUPerformanceCounters_GPUProcessMemory){if($x.Name -match '^pid_(\d+)_' -and $ids -contains [int]$Matches[1]){$g+=[double]$x.DedicatedUsage+[double]$x.SharedUsage}};[math]::Round($g/1MB)}
function KillTree($p){foreach($i in (Tree $p.Id)){Stop-Process -Id $i -Force -EA SilentlyContinue};Start-Sleep -Milliseconds 900}
foreach($n in $apps.Keys){ if($Only.Count -and $Only -notcontains $n){continue}
 $exe=$apps[$n]; if(-not $exe -or -not (Test-Path -LiteralPath $exe)){"{0,-11} not found, skipped" -f $n;continue}; $win=@();$con=@();$p=$null;$fail=$null
 if($n -eq 'Spotify'){Get-Process Spotify -EA SilentlyContinue|Stop-Process -Force;Start-Sleep 1}
 for($k=0;$k -lt $Starts;$k++){ if($p){KillTree $p}
  $i=New-Object Diagnostics.ProcessStartInfo $exe;$i.UseShellExecute=$false;$i.WorkingDirectory=Split-Path $exe;$i.RedirectStandardOutput=$false
  $c=[Diagnostics.Stopwatch]::StartNew();$p=[Diagnostics.Process]::Start($i);$h=[IntPtr]::Zero;$set=New-Object 'Collections.Generic.HashSet[uint32]';[void]$set.Add([uint32]$p.Id)
  while($c.ElapsedMilliseconds -lt 9000 -and $h -eq [IntPtr]::Zero){$h=[B]::Find($set);if($h -eq [IntPtr]::Zero){if($c.ElapsedMilliseconds -gt 1500){foreach($q in Tree $p.Id){[void]$set.Add([uint32]$q)}};if($p.HasExited){break};[Threading.Thread]::Sleep(2)}}
  if($h -eq [IntPtr]::Zero){$fail=if($p.HasExited){"closed with code $($p.ExitCode)"}else{'no window in 9 s'};break}
  $win+=$c.ElapsedMilliseconds;$v=0;while($c.ElapsedMilliseconds -lt 9000){$at=$c.ElapsedMilliseconds;$v=[B]::Content($h);if($v -ge 8){break}};$con+=$(if($v -ge 8){$at}else{9999});Start-Sleep -Milliseconds 700;Stop-IfQuotaWait }
 if($fail){"{0,-11} {1}" -f $n,$fail; if($p){KillTree $p}; Stop-IfQuotaWait; continue}
 Start-Sleep $Settle;$ids=Tree $p.Id;$before=Mem $ids;$a=Cpu $ids;$t=[Diagnostics.Stopwatch]::StartNew();Start-Sleep $Sample;$b=Cpu $ids;$pct=[math]::Round(($b-$a)/$t.Elapsed.TotalMilliseconds*100,2)
 foreach($q in $ids){[void][B]::Trim($q)};Start-Sleep 5;$after=Mem $ids
 $w=($win|sort)[[int][math]::Floor($win.Count/2)];$cc=($con|sort)[[int][math]::Floor($con.Count/2)]
 "{0,-11} window {1,5} ms  content {2,5} ms  RAM {3,6} MB  RAM in use {4,6} MB  committed {5,6} MB  GPU {6,4} MB  CPU {7,5}%  processes {8}" -f $n,$w,$cc,$before[0],$after[0],$before[1],(Gpu $ids),$pct,$ids.Count
 KillTree $p
 Stop-IfQuotaWait
}
