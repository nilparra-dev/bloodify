#Requires -Version 5.1
# Builds the app, runs it with --debug and keeps everything it prints in build\dev.log, including
# the message of a crash. Extra arguments go to the app, for example: scripts\dev.cmd --demo

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$exe = Join-Path $root "build\Bloodify.exe"
$log = Join-Path $root "build\dev.log"

if (Get-Process Bloodify -ErrorAction SilentlyContinue) {
    Write-Host "Bloodify is already open. Quit it from the icon beside the clock and try again." -ForegroundColor Red
    exit 1
}
& (Join-Path $PSScriptRoot "build.ps1")
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$appArgs = @("--debug", "--timings") + $args
Write-Host ""
Write-Host "==> Bloodify.exe $($appArgs -join ' ')" -ForegroundColor Cyan
# PowerShell 5.1 wraps each error line in a record and would stop at the first one.
$ErrorActionPreference = "Continue"
& $exe @appArgs 2>&1 | ForEach-Object { "$_" } | Tee-Object -FilePath $log
$code = $LASTEXITCODE
Write-Host ""
Write-Host "Bloodify closed with code $code. Output: $log"
if ($args -notcontains "--demo") { Write-Host "App log: $env:LOCALAPPDATA\Bloodify\bloodify.log" }
exit $code
