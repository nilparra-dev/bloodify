#Requires -Version 5.1
# Builds the desktop app into build\Bloodify.exe and prints its path.

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot "toolchain.ps1")
$tc = Initialize-BloodifyToolchain -Root $root

$outDir = Join-Path $root "build"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
$out = Join-Path $outDir "Bloodify.exe"

Push-Location $root
try {
    Write-Host ""
    Write-Host "==> blood build desktop.main -o $out" -ForegroundColor Cyan
    $ErrorActionPreference = "Continue"
    & $tc.Blood build "desktop.main" -o $out
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
} finally {
    Pop-Location
}

if ($code -ne 0) {
    Write-Host "build failed: blood build exited with $code" -ForegroundColor Red
    exit $code
}
if (-not (Test-Path -LiteralPath $out -PathType Leaf)) {
    Write-Host "build failed: $out was not written" -ForegroundColor Red
    exit 1
}
Write-Host ""
Write-Host "Built $out"
exit 0
