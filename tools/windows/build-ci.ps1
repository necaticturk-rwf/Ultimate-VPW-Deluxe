#Requires -Version 7.4
[CmdletBinding()]
param([switch]$ToolsOnly)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

function Test-PortablePackage([string]$Package) {
    $required = @(
        'VPW64Deluxe.exe', 'SDL2.dll', 'dxcompiler.dll', 'dxil.dll', 'portable.txt',
        'recompcontrollerdb.txt', 'assets/InterVariable.ttf', 'LICENSE', 'THIRD_PARTY_NOTICES.md'
    )
    foreach ($file in $required) {
        if (!(Test-Path -LiteralPath (Join-Path $Package $file) -PathType Leaf)) {
            throw "Missing $file in the extracted ZIP."
        }
    }

    $systemDirectory = Join-Path $env:windir 'System32'
    $binaries = Get-ChildItem -LiteralPath $Package -File |
        Where-Object Extension -in '.exe', '.dll'
    foreach ($binary in $binaries) {
        $report = dumpbin.exe /nologo /headers /dependents $binary.FullName
        if (!($report -match '^\s+8664 machine \(x64\)\s*$')) {
            throw "$($binary.Name) is missing an AMD64 PE header."
        }
        foreach ($line in $report) {
            if ($line -notmatch '^\s+(?<dll>[\w.-]+\.dll)\s*$') { continue }
            $dll = $Matches.dll
            if ($dll -match '^(api|ext)-ms-win-' -or
                (Test-Path -LiteralPath (Join-Path $Package $dll) -PathType Leaf)) { continue }
            if ($dll -match '^(concrt|msvcp|vcruntime|vccorlib|vcomp)14' -or
                !(Test-Path -LiteralPath (Join-Path $systemDirectory $dll) -PathType Leaf)) {
                throw "$($binary.Name) imports $dll, which must ship in the portable ZIP."
            }
        }
    }

    python -I tools/release_scan.py $Package
    Write-Host "Verified $($binaries.Count) Windows AMD64 binaries and their DLL imports in the extracted ZIP."
}

function Test-PortableStartup([string]$Package, [string]$Rom) {
    $stdout = Join-Path $Package 'startup-stdout.log'
    $stderr = Join-Path $Package 'startup-stderr.log'
    $process = Start-Process -FilePath (Join-Path $Package 'VPW64Deluxe.exe') -PassThru -WorkingDirectory $Package -RedirectStandardOutput $stdout -RedirectStandardError $stderr -Environment @{
        WCW_AUTOBOOT = $Rom
        WCW_QUIT_AFTER = '45'
        VPW_MUTE = '1'
    }
    $finished = $process.WaitForExit(75000)
    if (!$finished) {
        Stop-Process -InputObject $process -ErrorAction SilentlyContinue
        $process.WaitForExit()
    }
    $log = Get-Content -LiteralPath $stdout, $stderr -Raw
    if (($log -match '\[wcw\] main start') -and
        ($log -match 'Unable to (initialize graphics API|find compatible graphics device)\.')) {
        Write-Output '::warning title=Windows rendering test limited::The extracted EXE started, but the runner lacks a compatible graphics device or graphics API.'
        return
    }
    if (!$finished -or $process.ExitCode -ne 0 -or
        !($log -match '\[wcw\]\[viswap#') -or
        !($log -match 'WCW_QUIT_AFTER=45: quitting')) {
        Get-Content -LiteralPath $stdout, $stderr -Tail 25 | Write-Host
        throw 'Windows startup did not complete the boot and timed exit check.'
    }
    Write-Host 'The extracted Windows EXE booted the ROM, presented frames and exited successfully.'
}

$checkout = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vsArgs = @('-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64',
    '-property', 'installationPath')
$visualStudio = & $vswhere @vsArgs
if (!$visualStudio) { throw 'Visual Studio 2022 x64 build tools are required on the runner.' }
Import-Module (Join-Path $visualStudio 'Common7/Tools/Microsoft.VisualStudio.DevShell.dll')
Enter-VsDevShell -VsInstallPath $visualStudio -SkipAutomaticLocation -DevCmdArguments '-arch=amd64 -host_arch=amd64'

# Keep deeply nested engine sources and object files under a short Windows path.
subst.exe V: $checkout
Push-Location 'V:\'
try {
    $configure = @(
        '-G', 'Ninja',
        '-DCMAKE_BUILD_TYPE=Release',
        '-DCMAKE_C_COMPILER=clang-cl',
        '-DCMAKE_CXX_COMPILER=clang-cl',
        '-DCMAKE_TLS_VERIFY=ON'
    )
    if ($ToolsOnly) {
        cmake -S vendor/N64Recomp -B build-win-tools @configure
        cmake --build build-win-tools --target N64RecompCLI RSPRecomp
        & ./build-win-tools/N64Recomp.exe
        & ./build-win-tools/RSPRecomp.exe
        & ./vendor/rt64/src/contrib/dxc/bin/x64/dxc.exe --version
        return
    }

    $rom = (Resolve-Path -LiteralPath 'rom/vpw64deluxe.z64').Path
    $expectedSHA1 = '2ad9eb023a93f74c4f77e313a8bd583cec0c53d9'
    if ((Get-FileHash -LiteralPath $rom -Algorithm SHA1).Hash -ne $expectedSHA1) {
        throw 'The build input SHA-1 does not match the VPW64 Deluxe ROM.'
    }

    $stage = Join-Path (Get-Location).Path ('work/windows-ci-' + [guid]::NewGuid().ToString('N'))
    $regen = Join-Path $stage 'regen'
    New-Item -ItemType Directory -Path $regen, (Join-Path $regen 'work') -Force | Out-Null
    Copy-Item -LiteralPath 'tools', 'syms', 'rsp', 'vpw2.toml' -Destination $regen -Recurse
    Copy-Item -LiteralPath 'build-win-tools/N64Recomp.exe', 'build-win-tools/RSPRecomp.exe' -Destination $regen
    Copy-Item -LiteralPath $rom -Destination (Join-Path $regen 'vpw2.z64')
    $gitBash = Join-Path $env:ProgramFiles 'Git/bin/bash.exe'
    $env:VPW_PYTHON = 'python'
    Push-Location $regen
    try {
        & $gitBash tools/regen.sh
        & ./RSPRecomp.exe rsp/vpw2_audio.toml
    } finally {
        Pop-Location
    }
    Move-Item -LiteralPath (Join-Path $regen 'RecompiledFuncs') -Destination .
    Copy-Item -LiteralPath (Join-Path $regen 'rsp/vpw2_audio.cpp') -Destination rsp

    cmake -S . -B build-win @configure
    cmake --build build-win --target VPW64Deluxe

    $name = 'Ultimate-VPW-Deluxe-Windows-x64'
    $package = Join-Path $stage $name
    New-Item -ItemType Directory -Path $package, 'dist' -Force | Out-Null
    $sdl = 'build-win/_deps/sdl2-src'
    $dxc = 'vendor/rt64/src/contrib/dxc/bin/x64'
    Copy-Item -LiteralPath 'build-win/VPW64Deluxe.exe', "$sdl/lib/x64/SDL2.dll",
        "$dxc/dxcompiler.dll", "$dxc/dxil.dll", 'recompcontrollerdb.txt',
        'LICENSE', 'THIRD_PARTY_NOTICES.md' -Destination $package
    Copy-Item -LiteralPath "$sdl/COPYING.txt" -Destination (Join-Path $package 'SDL2-COPYING.txt')
    Copy-Item -LiteralPath 'assets' -Destination $package -Recurse
    Remove-Item -LiteralPath (Join-Path $package 'assets/icon') -Recurse
    New-Item -ItemType File -Path (Join-Path $package 'portable.txt') | Out-Null

    $crt = Join-Path $env:VCToolsRedistDir 'x64/Microsoft.VC143.CRT'
    Copy-Item -Path (Join-Path $crt '*.dll') -Destination $package

    $archive = Join-Path (Get-Location).Path "dist/$name.zip"
    Compress-Archive -LiteralPath $package -DestinationPath $archive -Force
    $unpacked = Join-Path $stage 'extracted'
    Expand-Archive -LiteralPath $archive -DestinationPath $unpacked
    $extractedPackage = Join-Path $unpacked $name
    Test-PortablePackage $extractedPackage
    Get-FileHash -LiteralPath $archive -Algorithm SHA256 | Format-List
    if ($env:GITHUB_OUTPUT) {
        'zip_verified=true' >> $env:GITHUB_OUTPUT
    }
    Test-PortableStartup $extractedPackage $rom
} finally {
    Pop-Location
    subst.exe V: /D
}
