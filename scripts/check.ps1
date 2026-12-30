#Requires -Version 5.1
# Checks the whole workspace without changing it: types, linter, fixable lint and tests.

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot "toolchain.ps1")
$tc = Initialize-BloodifyToolchain -Root $root

Push-Location $root
try {
    $steps = @(
        @("check"),
        @("lint"),
        @("lint", "--fix", "--dry-run"),
        @("test", "--engine", "native")
    )
    $failed = 0
    foreach ($argv in $steps) {
        Write-Host ""
        Write-Host "==> blood $($argv -join ' ')" -ForegroundColor Cyan
        $ErrorActionPreference = "Continue"
        & $tc.Blood @argv
        $code = $LASTEXITCODE
        $ErrorActionPreference = "Stop"
        if ($code -ne 0) {
            $failed = $code
            Write-Host "check failed: blood $($argv -join ' ') exited with $code" -ForegroundColor Red
            break
        }
    }
} finally {
    Pop-Location
}

if ($failed -ne 0) { exit $failed }
Write-Host ""
Write-Host "check passed" -ForegroundColor Green
exit 0
