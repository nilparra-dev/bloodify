#Requires -Version 5.1
# Builds build\Bloodify.exe when missing, then compiles the Inno Setup installer into
# build\installer\Bloodify-<version>-setup.exe. Version, name and IDs come from
# packages\music\product.blood. Signing runs only when the signing environment is set.

param(
    [string]$Iscc = $env:ISCC,
    [switch]$Rebuild
)

$ErrorActionPreference = "Stop"

function Get-ProductConst {
    param([string]$Source, [string]$Name)
    $pattern = '(?m)^\s*pub\s+const\s+' + [regex]::Escape($Name) + '\s*:\s*str\s*=\s*"([^"]+)"'
    $m = [regex]::Match($Source, $pattern)
    if (-not $m.Success) { throw "packages\music\product.blood does not define $Name" }
    return $m.Groups[1].Value
}

function Find-Iscc {
    param([string]$Explicit)
    if ($Explicit) {
        if (Test-Path -LiteralPath $Explicit -PathType Leaf) { return (Resolve-Path -LiteralPath $Explicit).Path }
        $cmd = Get-Command $Explicit -ErrorAction SilentlyContinue
        if ($cmd) { return $cmd.Source }
        throw "ISCC not found at '$Explicit'."
    }
    $cmd = Get-Command "ISCC.exe" -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    if ($env:LOCALAPPDATA) {
        $p = Join-Path $env:LOCALAPPDATA "Programs\Inno Setup 6\ISCC.exe"
        if (Test-Path -LiteralPath $p -PathType Leaf) { return $p }
    }
    foreach ($base in @(${env:ProgramFiles(x86)}, $env:ProgramFiles)) {
        if ($base) {
            $p = Join-Path $base "Inno Setup 6\ISCC.exe"
            if (Test-Path -LiteralPath $p -PathType Leaf) { return $p }
        }
    }
    throw "Inno Setup 6 (ISCC.exe) not found. Install Inno Setup 6 or set ISCC to its path."
}

function Find-SignTool {
    $cmd = Get-Command "signtool.exe" -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    if (${env:ProgramFiles(x86)}) {
        $kits = Join-Path ${env:ProgramFiles(x86)} "Windows Kits\10\bin"
        if (Test-Path -LiteralPath $kits -PathType Container) {
            $found = Get-ChildItem -LiteralPath $kits -Directory |
                Sort-Object Name -Descending |
                ForEach-Object {
                    $p = Join-Path $_.FullName "x64\signtool.exe"
                    if (Test-Path -LiteralPath $p -PathType Leaf) { $p }
                } |
                Select-Object -First 1
            if ($found) { return $found }
        }
    }
    throw "signtool.exe not found. Install the Windows SDK or add signtool.exe to PATH."
}

# Inno Sign Tool commands use $q for a quote, $f for the file and $$ for a literal dollar.
function ConvertTo-InnoSignText {
    param([string]$Value)
    return $Value.Replace('$', '$$')
}

function Expand-SignCommand {
    param([string]$Template, [string]$File)
    $marker = [string][char]1
    $cmd = $Template.Replace('$$', $marker)
    $cmd = $cmd.Replace('$q', '"').Replace('$f', '"' + $File + '"')
    return $cmd.Replace($marker, '$')
}

function Invoke-FileSign {
    param([string]$Template, [string]$File)
    $command = Expand-SignCommand -Template $Template -File $File
    & $env:ComSpec /d /s /c $command
    if ($LASTEXITCODE -ne 0) { throw "signing $File failed with exit code $LASTEXITCODE" }
}

try {
    $root = Split-Path -Parent $PSScriptRoot
    $product = Get-Content -LiteralPath (Join-Path $root "packages\music\product.blood") -Raw
    $appName = Get-ProductConst $product "NAME"
    $appVersion = Get-ProductConst $product "VERSION"
    $appId = Get-ProductConst $product "APP_ID"
    $dataDirName = Get-ProductConst $product "DATA_DIR_NAME"
    $credentialTarget = Get-ProductConst $product "SPOTIFY_CREDENTIAL_TARGET"

    $releasesUrl = Get-ProductConst $product "RELEASES_URL"
    if ($releasesUrl -notmatch '^https://api\.github\.com/repos/([^/]+/[^/]+)/releases$') {
        throw "RELEASES_URL is not a GitHub release feed: $releasesUrl"
    }
    $repositoryUrl = "https://github.com/$($Matches[1])"

    $issPath = Join-Path $PSScriptRoot "bloodify.iss"
    $exe = Join-Path $root "build\Bloodify.exe"
    $outDir = Join-Path $root "build\installer"
    $installer = Join-Path $outDir "$appName-$appVersion-setup.exe"

    foreach ($required in @($issPath, (Join-Path $root "assets\app.ico"), (Join-Path $root "assets\fonts"), (Join-Path $root "assets\logo\logo.png"))) {
        if (-not (Test-Path -LiteralPath $required)) { throw "missing $required" }
    }

    if ($Rebuild -or -not (Test-Path -LiteralPath $exe -PathType Leaf)) {
        Write-Host "==> Building Bloodify.exe"
        & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root "scripts\build.ps1")
        if ($LASTEXITCODE -ne 0) { throw "blood build failed with exit code $LASTEXITCODE" }
    }
    if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw "missing $exe" }

    $signCert = $env:BLOODIFY_SIGN_CERT_PFX
    $signPassword = $env:BLOODIFY_SIGN_CERT_PASSWORD
    $signCommand = $env:BLOODIFY_SIGNTOOL_CMD
    if ($signCert -and $signCommand) {
        throw "Set either BLOODIFY_SIGN_CERT_PFX or BLOODIFY_SIGNTOOL_CMD, not both."
    }
    if ($signPassword -and -not $signCert) {
        throw "BLOODIFY_SIGN_CERT_PASSWORD is set but BLOODIFY_SIGN_CERT_PFX is not."
    }

    $signConfigured = [bool]($signCert -or $signCommand)
    $timestampUrl = if ($env:BLOODIFY_SIGN_TIMESTAMP_URL) { $env:BLOODIFY_SIGN_TIMESTAMP_URL } else { "http://timestamp.digicert.com" }
    $innoSignCommand = $null

    if ($signCert) {
        if (-not $signPassword) {
            throw "BLOODIFY_SIGN_CERT_PFX is set; set BLOODIFY_SIGN_CERT_PASSWORD too."
        }
        $signtool = Find-SignTool
        $innoSignCommand = '$q' + (ConvertTo-InnoSignText $signtool) + '$q sign /fd sha256 /f $q' +
            (ConvertTo-InnoSignText $signCert) + '$q /p $q' + (ConvertTo-InnoSignText $signPassword) +
            '$q /tr ' + (ConvertTo-InnoSignText $timestampUrl) + ' /td sha256 $f'
        if ($env:BLOODIFY_SIGN_APP -eq "0") {
            Write-Host "Signing Bloodify.exe skipped (BLOODIFY_SIGN_APP=0)."
        } else {
            Write-Host "==> Signing build\Bloodify.exe"
            & $signtool sign /fd sha256 /f $signCert /p $signPassword /tr $timestampUrl /td sha256 $exe
            if ($LASTEXITCODE -ne 0) { throw "signtool failed to sign Bloodify.exe (exit code $LASTEXITCODE)" }
        }
    } elseif ($signCommand) {
        if ($signCommand -notmatch '\$f') {
            throw 'BLOODIFY_SIGNTOOL_CMD must contain $f for the file path.'
        }
        $innoSignCommand = $signCommand
        if ($env:BLOODIFY_SIGN_APP -eq "0") {
            Write-Host "Signing Bloodify.exe skipped (BLOODIFY_SIGN_APP=0)."
        } else {
            Write-Host "==> Signing build\Bloodify.exe"
            Invoke-FileSign -Template $signCommand -File $exe
        }
    }

    $isccPath = Find-Iscc -Explicit $Iscc
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $isccArgs = @(
        "/DAppName=$appName",
        "/DAppVersion=$appVersion",
        "/DAppId=$appId",
        "/DDataDirName=$dataDirName",
        "/DCredentialTarget=$credentialTarget",
        "/DRepositoryUrl=$repositoryUrl"
    )
    if ($signConfigured) {
        $isccArgs += "/DSignToolName=bloodifysign"
        $isccArgs += "/Sbloodifysign=$innoSignCommand"
    }
    $isccArgs += $issPath

    Write-Host "==> Compiling $issPath"
    & $isccPath @isccArgs
    if ($LASTEXITCODE -ne 0) { throw "ISCC failed with exit code $LASTEXITCODE" }

    if (-not (Test-Path -LiteralPath $installer -PathType Leaf)) {
        throw "ISCC succeeded but $installer was not written"
    }
    if (-not $signConfigured) {
        Write-Host "Signing skipped: no BLOODIFY_SIGN_CERT_PFX or BLOODIFY_SIGNTOOL_CMD is set." -ForegroundColor Yellow
        Write-Host "Without a code-signing certificate, Windows SmartScreen may warn users when they run the installer." -ForegroundColor Yellow
    }
    Write-Host ""
    Write-Host ("Built {0} ({1:N0} bytes)" -f $installer, (Get-Item -LiteralPath $installer).Length)
    exit 0
} catch {
    Write-Host ("error: " + $_.Exception.Message) -ForegroundColor Red
    exit 1
}
