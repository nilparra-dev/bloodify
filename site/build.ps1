#Requires -Version 5.1
# Builds the website into site\dist. Needs what the app needs (see scripts\toolchain.ps1) and wasm-ld,
# which comes with LLVM. The first run downloads blood-web at the commit below.
#   powershell -NoProfile -ExecutionPolicy Bypass -File site\build.ps1
#   powershell -NoProfile -ExecutionPolicy Bypass -File site\build.ps1 -Serve    # and opens it at :4173

param([switch]$Serve, [int]$Port = 4173)

$ErrorActionPreference = "Stop"
# The commit blood-lang.org itself is built with.
$bloodWeb = "3f1b2592314d5529a44578bd515bc5dcc8f164f1"

. (Join-Path $PSScriptRoot "..\scripts\toolchain.ps1")
$blood = (Initialize-BloodifyToolchain).Blood

function Invoke-Step([string]$program, [string[]]$arguments) {
    & $program @arguments
    if ($LASTEXITCODE -ne 0) { throw "$([IO.Path]::GetFileName($program)) $($arguments -join ' ') failed with code $LASTEXITCODE" }
}

Push-Location $PSScriptRoot
try {
    if (-not (Test-Path ".blood-web\pkg\web")) {
        Invoke-Step git @("init", "-q", ".blood-web")
        Invoke-Step git @("-C", ".blood-web", "fetch", "-q", "--depth", "1", "https://github.com/anomalyco/blood-web.git", $bloodWeb)
        Invoke-Step git @("-C", ".blood-web", "checkout", "-q", "FETCH_HEAD")
    }
    New-Item -ItemType Directory -Force target | Out-Null
    $store = @("--db", "target/store")
    Invoke-Step $blood ($store + @("check", "--all-errors"))
    Invoke-Step $blood ($store + @("lint", "app", "builder"))
    Invoke-Step $blood ($store + @("build", "page.root", "-o", "target/page.wasm", "--emit", "cdylib", "--target", "wasm32-unknown-unknown", "--opt", "z"))
    Invoke-Step $blood ($store + @("build", "site.main", "-o", "target/site-build.exe"))
    if (Test-Path dist) { Remove-Item -Recurse -Force dist }
    Invoke-Step ".\target\site-build.exe" @("dist")
    [IO.File]::AppendAllText((Join-Path $PSScriptRoot "dist\_headers"), [IO.File]::ReadAllText((Join-Path $PSScriptRoot "headers.txt")))
    if ($Serve) {
        Write-Host "http://localhost:$Port"
        Invoke-Step python @("serve.py", "$Port")
    }
} finally { Pop-Location }
