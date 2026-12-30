#Requires -Version 5.1
# Resolves the pinned Blood compiler, Clang and the Visual Studio C++ tools, and loads
# the environment native linking needs. Dot-source this file and call
# Initialize-BloodifyToolchain, or run it directly to print what it finds.

$script:BloodVersion = "0.0.26"
$script:BloodArchiveSha256 = "99ce754484151e748bb0a02d67c5e2889c25ba56f1b1a805a28bc4d96d3f3cbb"
$script:BloodArchiveName = "blood-0.0.26-windows-x86_64.zip"
$script:BloodArchiveUrl = "https://github.com/anomalyco/blood/releases/download/v0.0.26/blood-0.0.26-windows-x86_64.zip"

function Get-BloodifyRoot {
    return (Split-Path -Parent $PSScriptRoot)
}

function Stop-WithToolchainError {
    param([string]$Message, [string]$Hint)
    [Console]::Error.WriteLine("toolchain: $Message")
    if ($Hint) { [Console]::Error.WriteLine("  $Hint") }
    exit 1
}

function Get-BloodVersionText {
    param([string]$BloodExe)
    if (-not (Test-Path -LiteralPath $BloodExe -PathType Leaf)) { return "" }
    $ErrorActionPreference = "Continue"
    $lines = & $BloodExe --version 2>$null
    if ($LASTEXITCODE -ne 0 -or $null -eq $lines) { return "" }
    return (($lines | Out-String).Trim())
}

function Test-BloodVersion {
    param([string]$BloodExe)
    $text = Get-BloodVersionText $BloodExe
    return ($text -match '^blood 0\.0\.26(\s|$)')
}

function Get-InstalledBloodRoots {
    $roots = New-Object System.Collections.Generic.List[string]
    if ($env:LOCALAPPDATA) {
        $roots.Add((Join-Path $env:LOCALAPPDATA "Programs\Blood-$script:BloodVersion"))
    }
    if ($env:BLOOD_EXE) {
        $binDir = Split-Path -Parent $env:BLOOD_EXE
        $roots.Add((Split-Path -Parent $binDir))
    }
    $cmd = Get-Command blood.exe -ErrorAction SilentlyContinue
    if ($null -ne $cmd -and $cmd.Source) {
        $binDir = Split-Path -Parent $cmd.Source
        $roots.Add((Split-Path -Parent $binDir))
    }
    return $roots
}

function Expand-BloodArchive {
    param([string]$Archive, [string]$Destination)
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [System.IO.Compression.ZipFile]::OpenRead($Archive)
    try {
        foreach ($entry in $zip.Entries) {
            $relative = $entry.FullName.Replace('/', '\')
            if ($relative.StartsWith('\')) { $relative = $relative.Substring(1) }
            if (-not $relative) { continue }
            $target = Join-Path $Destination $relative
            if ($entry.FullName.EndsWith('/')) {
                New-Item -ItemType Directory -Force -Path $target | Out-Null
                continue
            }
            $parent = Split-Path -Parent $target
            if ($parent) { New-Item -ItemType Directory -Force -Path $parent | Out-Null }
            [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $target, $true)
        }
    } finally {
        $zip.Dispose()
    }
}

function Install-ToolchainBlood {
    param([string]$Root)

    $toolchainDir = Join-Path $Root ".toolchain"
    $target = Join-Path $toolchainDir $script:BloodVersion
    $exe = Join-Path $target "bin\blood.exe"

    if ((Test-Path -LiteralPath $exe) -and (Test-BloodVersion $exe)) {
        return $exe
    }
    if (Test-Path -LiteralPath $target) {
        Remove-Item -LiteralPath $target -Recurse -Force
    }

    foreach ($candidate in (Get-InstalledBloodRoots)) {
        $candidateExe = Join-Path $candidate "bin\blood.exe"
        if ((Test-Path -LiteralPath $candidateExe) -and (Test-BloodVersion $candidateExe)) {
            $copyStage = Join-Path $toolchainDir ("staging-" + [Guid]::NewGuid().ToString("N"))
            New-Item -ItemType Directory -Force -Path $copyStage | Out-Null
            # robocopy handles the deep std-store proof paths that Copy-Item cannot.
            $ErrorActionPreference = "Continue"
            & robocopy.exe $candidate $copyStage /E /NFL /NDL /NJH /NJS /NP /NC /NS | Out-Null
            $copyCode = $LASTEXITCODE
            $ErrorActionPreference = "Stop"
            if ($copyCode -lt 8 -and (Test-BloodVersion (Join-Path $copyStage "bin\blood.exe"))) {
                Move-Item -LiteralPath $copyStage -Destination $target
                return $exe
            }
            Remove-Item -LiteralPath $copyStage -Recurse -Force -ErrorAction SilentlyContinue
        }
    }

    $cacheDir = Join-Path $toolchainDir "cache"
    $archive = Join-Path $cacheDir $script:BloodArchiveName
    New-Item -ItemType Directory -Force -Path $cacheDir | Out-Null

    if (-not (Test-Path -LiteralPath $archive)) {
        Write-Host "Downloading Blood $script:BloodVersion from $script:BloodArchiveUrl"
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        try {
            Invoke-WebRequest -Uri $script:BloodArchiveUrl -OutFile $archive -UseBasicParsing
        } catch {
            if (Test-Path -LiteralPath $archive) { Remove-Item -LiteralPath $archive -Force -ErrorAction SilentlyContinue }
            Stop-WithToolchainError "could not download Blood $script:BloodVersion." "Check the network connection and rerun, or install Blood $script:BloodVersion so it can be copied into .toolchain."
        }
    }

    $actual = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -ne $script:BloodArchiveSha256) {
        Remove-Item -LiteralPath $archive -Force -ErrorAction SilentlyContinue
        Stop-WithToolchainError "SHA-256 mismatch for $script:BloodArchiveName (expected $script:BloodArchiveSha256, got $actual)." "The download was damaged or replaced. Delete .toolchain\cache and rerun."
    }

    $staging = Join-Path $toolchainDir ("staging-" + [Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Force -Path $staging | Out-Null
    try {
        Expand-BloodArchive -Archive $archive -Destination $staging
        $stagedExe = Join-Path $staging "bin\blood.exe"
        $stagedStore = Join-Path $staging "share\blood\std-store\sysroot.k2"
        if (-not (Test-Path -LiteralPath $stagedExe) -or -not (Test-Path -LiteralPath $stagedStore)) {
            Stop-WithToolchainError "the Blood archive does not contain bin\blood.exe and share\blood\std-store." "Delete .toolchain\cache and rerun."
        }
        Move-Item -LiteralPath $staging -Destination $target
    } catch {
        Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue
        throw
    }

    if (-not (Test-BloodVersion $exe)) {
        Stop-WithToolchainError "the extracted compiler at $exe does not report version $script:BloodVersion." "Delete .toolchain and rerun."
    }
    return $exe
}

function Get-VisualStudioRoots {
    $roots = New-Object System.Collections.Generic.List[string]
    $pf86 = ${env:ProgramFiles(x86)}
    if ($pf86) {
        $vswhere = Join-Path $pf86 "Microsoft Visual Studio\Installer\vswhere.exe"
        if (Test-Path -LiteralPath $vswhere) {
            $ErrorActionPreference = "Continue"
            $found = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null
            if ($LASTEXITCODE -eq 0 -and $found) {
                foreach ($line in @($found)) {
                    $trimmed = "$line".Trim()
                    if ($trimmed) { $roots.Add($trimmed) }
                }
            }
        }
    }
    foreach ($base in @($env:ProgramFiles, $pf86)) {
        if (-not $base) { continue }
        foreach ($edition in @("Enterprise", "Professional", "Community", "BuildTools", "Preview")) {
            $roots.Add((Join-Path $base "Microsoft Visual Studio\2022\$edition"))
        }
    }
    return $roots
}

function Find-VisualStudio {
    foreach ($root in (Get-VisualStudioRoots)) {
        if (-not $root) { continue }
        $vcvars = Join-Path $root "VC\Auxiliary\Build\vcvars64.bat"
        if (Test-Path -LiteralPath $vcvars -PathType Leaf) {
            return [pscustomobject]@{ InstallPath = $root; Vcvars = $vcvars }
        }
    }
    return $null
}

function Find-Clang {
    param([string]$VisualStudioPath)

    $candidates = New-Object System.Collections.Generic.List[string]
    if ($env:BLOOD_CC) { $candidates.Add($env:BLOOD_CC) }
    $cmd = Get-Command clang.exe -ErrorAction SilentlyContinue
    if ($null -ne $cmd -and $cmd.Source) { $candidates.Add($cmd.Source) }
    if ($env:ProgramFiles) {
        $candidates.Add((Join-Path $env:ProgramFiles "LLVM\bin\clang.exe"))
    }
    if (${env:ProgramFiles(x86)}) {
        $candidates.Add((Join-Path ${env:ProgramFiles(x86)} "LLVM\bin\clang.exe"))
    }
    if ($env:LLVM_HOME) {
        $candidates.Add((Join-Path $env:LLVM_HOME "bin\clang.exe"))
    }
    if ($env:USERPROFILE) {
        $candidates.Add((Join-Path $env:USERPROFILE "scoop\apps\llvm\current\bin\clang.exe"))
    }
    foreach ($vs in @($VisualStudioPath)) {
        if (-not $vs) { continue }
        $candidates.Add((Join-Path $vs "VC\Tools\Llvm\x64\bin\clang.exe"))
        $candidates.Add((Join-Path $vs "VC\Tools\Llvm\bin\clang.exe"))
    }
    foreach ($dir in (Get-VisualStudioRoots)) {
        if (-not $dir) { continue }
        $candidates.Add((Join-Path $dir "VC\Tools\Llvm\x64\bin\clang.exe"))
    }

    $seen = @{}
    $tooOld = ""
    foreach ($candidate in $candidates) {
        if (-not $candidate) { continue }
        $full = [System.IO.Path]::GetFullPath($candidate)
        $key = $full.ToLowerInvariant()
        if ($seen.ContainsKey($key)) { continue }
        $seen[$key] = $true
        if (-not (Test-Path -LiteralPath $full -PathType Leaf)) { continue }
        $versionText = ""
        $ErrorActionPreference = "Continue"
        $versionText = ((& $full --version 2>$null | Select-Object -First 1) | Out-String).Trim()
        $major = 0
        if ($versionText -match 'clang version (\d+)\.') { $major = [int]$Matches[1] }
        $binDir = Split-Path -Parent $full
        $lld = Join-Path $binDir "lld-link.exe"
        if ($major -ge 16 -and (Test-Path -LiteralPath $lld -PathType Leaf)) {
            return [pscustomobject]@{ Clang = $full; BinDir = $binDir; Major = $major; Version = $versionText }
        }
        if ($major -gt 0 -and $major -lt 16 -and -not $tooOld) {
            $tooOld = "$full ($versionText)"
        }
    }

    $detail = if ($tooOld) { " Found only an older compiler: $tooOld." } else { "" }
    $hint = "Install LLVM 16 or newer (https://github.com/llvm/llvm-project/releases, or 'winget install LLVM.LLVM'), reopen the terminal, or set BLOOD_CC to clang.exe beside lld-link.exe."
    Stop-WithToolchainError "Clang 16 or newer with lld-link was not found.$detail" $hint
}

function Import-VcvarsEnvironment {
    param([string]$Vcvars, [string]$VisualStudioPath)

    $ErrorActionPreference = "Continue"
    $lines = & cmd.exe /c "`"$Vcvars`" >nul && set" 2>$null
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    if ($code -ne 0) {
        Stop-WithToolchainError "vcvars64.bat failed with exit code $code ($Vcvars)." "Repair the Visual Studio C++ build tools installation."
    }
    foreach ($line in @($lines)) {
        if ($line -match '^([^=]+)=(.*)$') {
            [Environment]::SetEnvironmentVariable($Matches[1], $Matches[2], "Process")
        }
    }

    if (-not $env:INCLUDE -or -not $env:LIB -or -not $env:VCToolsInstallDir) {
        Stop-WithToolchainError "the Visual Studio C++ environment at $VisualStudioPath did not set INCLUDE, LIB and VCToolsInstallDir." "Install the 'Desktop development with C++' workload in the Visual Studio Installer."
    }
    $cl = Join-Path $env:VCToolsInstallDir "bin\Hostx64\x64\cl.exe"
    if (-not (Test-Path -LiteralPath $cl -PathType Leaf)) {
        Stop-WithToolchainError "MSVC x64 compiler was not found at $cl." "In the Visual Studio Installer, modify $VisualStudioPath and add the x64 C++ compiler."
    }

    $sdkDir = $env:WindowsSdkDir
    $sdkVersion = if ($env:WindowsSDKVersion) { $env:WindowsSDKVersion.TrimEnd('\') } else { "" }
    $sdkOk = $false
    if ($sdkDir -and $sdkVersion) {
        $winHeader = Join-Path $sdkDir "Include\$sdkVersion\um\Windows.h"
        $libDir = Join-Path $sdkDir "Lib\$sdkVersion\um\x64"
        $sdkOk = (Test-Path -LiteralPath $winHeader -PathType Leaf) -and (Test-Path -LiteralPath $libDir -PathType Container)
    }
    if (-not $sdkOk) {
        Stop-WithToolchainError "the Windows 10/11 SDK was not found in the Visual Studio environment ($VisualStudioPath)." "In the Visual Studio Installer, modify $VisualStudioPath and add 'Windows 11 SDK' (or 'Windows 10 SDK'), or run: winget install Microsoft.VisualStudio.2022.BuildTools --override `"--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended`""
    }
}

function Initialize-BloodifyToolchain {
    param([string]$Root)

    if (-not $Root) { $Root = Get-BloodifyRoot }
    $Root = [System.IO.Path]::GetFullPath($Root)

    $blood = Install-ToolchainBlood -Root $Root
    $vs = Find-VisualStudio
    if ($null -eq $vs) {
        $hint = "Install Visual Studio 2022 with the 'Desktop development with C++' workload (Visual Studio Installer), or run: winget install Microsoft.VisualStudio.2022.BuildTools --override `"--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended`""
        Stop-WithToolchainError "the Visual Studio C++ build tools (MSVC x64) were not found. vswhere and the standard Visual Studio 2022 folders had no vcvars64.bat." $hint
    }
    $clang = Find-Clang -VisualStudioPath $vs.InstallPath
    $env:BLOOD_CC = $clang.Clang
    $pathParts = $env:PATH -split ';'
    if (-not ($pathParts | Where-Object { $_.TrimEnd('\') -ieq $clang.BinDir.TrimEnd('\') })) {
        $env:PATH = "$($clang.BinDir);$env:PATH"
    }
    Import-VcvarsEnvironment -Vcvars $vs.Vcvars -VisualStudioPath $vs.InstallPath

    $stdStore = Join-Path (Split-Path -Parent (Split-Path -Parent $blood)) "share\blood\std-store"
    if (-not (Test-Path -LiteralPath (Join-Path $stdStore "sysroot.k2") -PathType Leaf)) {
        Stop-WithToolchainError "the Blood standard library was not found beside $blood." "Delete .toolchain and rerun."
    }

    Write-Host "Blood      $blood"
    Write-Host "Clang      $($clang.Clang) ($($clang.Version))"
    Write-Host "VisualStd  $($vs.InstallPath)"
    return [pscustomobject]@{
        Root = $Root
        Blood = $blood
        StdStore = $stdStore
        Clang = $clang.Clang
        VisualStudio = $vs.InstallPath
    }
}

if ($MyInvocation.InvocationName -ne '.') {
    try {
        $null = Initialize-BloodifyToolchain
    } catch {
        [Console]::Error.WriteLine("toolchain: $($_.Exception.Message)")
        exit 1
    }
}
