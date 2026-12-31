# SPDX-License-Identifier: GPL-3.0-only
#Requires -Version 5.1
[CmdletBinding()]
param(
    [string]$QtRoot = $env:QTDIR,
    [string]$DepsRoot = $env:WD_DEPS,
    [switch]$FetchDependencies,
    [ValidateSet('Ninja', 'Visual Studio 17 2022')]
    [string]$Generator = 'Ninja',
    [string]$BuildDir,
    [string]$OutputDir,
    [string]$ClientExe,
    [switch]$RunTests,
    [switch]$Installer,
    [string]$IsccPath
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($RunTests -and $ClientExe) { throw 'Run tests against a fresh build, without -ClientExe.' }
if ($env:OS -ne 'Windows_NT' -or ![Environment]::Is64BitProcess) {
    throw 'Use an x64 Developer PowerShell on Windows.'
}

function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program exited with code $LASTEXITCODE" }
}
function Require-File([string]$Name) {
    if (!(Test-Path -LiteralPath $Name -PathType Leaf)) { throw "Missing file: $Name" }
}

# Match the pinned Moonlight Qt setup-deps.ps1 release. Verify GitHub's published
# SHA-256 before extraction and use a new directory so an old SDK cannot leak in.
function Get-MoonlightSdk([string]$Parent) {
    $id = [Guid]::NewGuid().ToString('N')
    $work = Join-Path $Parent "moonlight-v26-$id"
    [void][IO.Directory]::CreateDirectory($work)
    $archive = Join-Path $work 'Windows-x64.zip'
    $url = 'https://github.com/moonlight-stream/moonlight-qt-deps/releases/download/v26/Windows-x64.zip'
    $expected = '7fc1af71c1bf1bc04ea2824c19f2f9dadb38c46d0c3a00593809794071d11696'
    Invoke-Checked 'curl.exe' @('--proto','=https','--proto-redir','=https','-fLsS','-o',$archive,$url)
    if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $expected) {
        throw 'Invalid Moonlight v26 archive digest.'
    }
    $unpack = Join-Path $work 'unpacked'
    Expand-Archive -LiteralPath $archive -DestinationPath $unpack
    $prefix = Join-Path $work 'msvc-x64'
    [void][IO.Directory]::CreateDirectory("$prefix\bin")
    [void][IO.Directory]::CreateDirectory("$prefix\lib")
    Copy-Item -Recurse -LiteralPath "$unpack\include\x64" -Destination "$prefix\include"
    foreach ($lib in $script:ImportLibs) {
        Copy-Item -LiteralPath "$unpack\lib\x64\$lib.lib" -Destination "$prefix\lib"
    }
    foreach ($dll in $script:RuntimeDlls) {
        Copy-Item -LiteralPath "$unpack\lib\x64\$dll" -Destination "$prefix\bin"
    }
    Write-Host "Verified Moonlight SDK: $prefix"
    return $prefix
}

$root = Split-Path -Parent $PSScriptRoot
$ImportLibs = @('avcodec','avutil','swscale','libcrypto','libssl','libexpat')
$RuntimeDlls = @('avcodec-63.dll','avutil-61.dll','swscale-10.dll','dav1d.dll',
                 'libcrypto-3-x64.dll','libssl-3-x64.dll','libexpat.dll')
if (!$BuildDir) { $BuildDir = Join-Path $root 'build\win' }
if (!$OutputDir) { $OutputDir = Join-Path $root 'dist\windows-x64' }
if (!$QtRoot) { throw 'Set QTDIR or pass -QtRoot pointing at Qt msvc2022_64.' }
$QtRoot = (Resolve-Path -LiteralPath $QtRoot).ProviderPath
Require-File "$QtRoot\bin\qtpaths.exe"
Require-File "$QtRoot\bin\windeployqt.exe"
Require-File "$QtRoot\plugins\tls\qopensslbackend.dll"
Require-File "$root\windows-client\ui\Main.qml"
Require-File "$root\LICENSE"
if ($Installer) {
    if (!$IsccPath) {
        $compiler = Get-Command ISCC.exe -ErrorAction SilentlyContinue
        if ($compiler) { $IsccPath = $compiler.Source }
        else { $IsccPath = Join-Path $env:ProgramFiles 'Inno Setup 7\ISCC.exe' }
    }
    Require-File $IsccPath
    Require-File "$PSScriptRoot\wireless-dock.iss"
    Require-File "$root\windows-client\wireless-dock.ico"
}

if ($FetchDependencies) { $DepsRoot = Get-MoonlightSdk (Join-Path $root 'build') }
if (!$DepsRoot) { throw 'Set WD_DEPS, pass -DepsRoot or request -FetchDependencies.' }
$DepsRoot = (Resolve-Path -LiteralPath $DepsRoot).ProviderPath
foreach ($lib in $ImportLibs) { Require-File "$DepsRoot\lib\$lib.lib" }
foreach ($dll in $RuntimeDlls) { Require-File "$DepsRoot\bin\$dll" }
foreach ($header in 'openssl\opensslv.h','expat.h','libavcodec\avcodec.h','libavutil\hwcontext_d3d11va.h','libswscale\swscale.h') {
    Require-File "$DepsRoot\include\$header"
}

$oldPath = $env:PATH
try {
    $env:PATH = "$DepsRoot\bin;$QtRoot\bin;$oldPath"
    if (!$ClientExe) {
        foreach ($source in 'third_party\sunshine\src\dock\pairing\server.cpp','third_party\moonlight-common-c\src\DockWire.h',
                 'third_party\moonlight-common-c\enet\CMakeLists.txt','third_party\moonlight-common-c\nanors\rs.c',
                 'third_party\moonlight-qt\app\dock\CMakeLists.txt','windows-client\CMakeLists.txt') {
            Require-File "$root\$source"
        }
        $testing = if ($RunTests) { 'ON' } else { 'OFF' }
        $configure = @('-S',$root,'-B',$BuildDir,'-G',$Generator,
            '-DCMAKE_BUILD_TYPE=Release',"-DCMAKE_PREFIX_PATH=$QtRoot;$DepsRoot",
            "-DQt6_DIR=$QtRoot\lib\cmake\Qt6","-DOPENSSL_ROOT_DIR=$DepsRoot",
            "-DWD_FFMPEG_ROOT=$DepsRoot",'-DWD_CORE_ONLY=OFF',"-DBUILD_TESTING=$testing",'-DWD_DEVELOPMENT_CLIENT=OFF',
            "-DWD_RENDER_TESTS=$testing","-DWD_UI_TESTS=$testing",'-DBUILD_SHARED_LIBS=OFF')
        if ($Generator -eq 'Ninja') {
            if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64') { throw 'Run vcvars64.bat or deps\env.cmd before Ninja.' }
            $ClientExe = Join-Path $BuildDir 'windows-client\WirelessDockClient.exe'
        } else {
            $configure += @('-A','x64')
            $ClientExe = Join-Path $BuildDir 'windows-client\Release\WirelessDockClient.exe'
        }
        Invoke-Checked 'cmake.exe' $configure
        $buildArgs = @('--build',$BuildDir,'--config','Release','--parallel','4')
        if (!$RunTests) { $buildArgs += @('--target','WirelessDockClient') }
        Invoke-Checked 'cmake.exe' $buildArgs
        if ($RunTests) {
            Invoke-Checked 'ctest.exe' @('--test-dir',$BuildDir,'-C','Release','--output-on-failure','--no-tests=error')
        }
    }
    Require-File $ClientExe
    if ((Split-Path -Leaf $ClientExe) -ne 'WirelessDockClient.exe') { throw 'Expected WirelessDockClient.exe' }

    $release = (Get-Content -Raw -LiteralPath "$root\VERSION").Trim()
    if ($release -notmatch '^(\d+\.\d+\.\d+)\+([1-9]\d{0,3})$') { throw 'Invalid VERSION.' }
    $version = $Matches[1]
    $build = $Matches[2]
    $metadata = (Get-Item -LiteralPath $ClientExe).VersionInfo
    if ($metadata.ProductVersion -cne $release -or $metadata.FileVersion -cne "$version.$build") {
        throw 'Client binary does not match VERSION. Rebuild before packaging.'
    }
    $stamp = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
    $run = Join-Path $OutputDir $stamp
    $stage = Join-Path $run 'WirelessDockClient'
    [void](New-Item -ItemType Directory -Path $stage)
    $stage = (Resolve-Path -LiteralPath $stage).ProviderPath
    $run = Split-Path -Parent $stage
    $exe = "$stage\WirelessDockClient.exe"
    Copy-Item -LiteralPath $ClientExe -Destination $exe
    $deploy = @('--release','--no-compiler-runtime','--no-translations',
                '--no-system-d3d-compiler','--no-system-dxc-compiler','--no-opengl-sw',
                '--skip-plugin-types','qmltooling','--force-openssl','--qtpaths',"$QtRoot\bin\qtpaths.exe",
                '--dir',$stage,'--plugindir',$stage,'--qml-deploy-dir',"$stage\qml",
                '--qmldir',"$root\windows-client\ui",$exe)
    Invoke-Checked "$QtRoot\bin\windeployqt.exe" $deploy
    foreach ($excluded in 'd3dcompiler_47.dll','dxcompiler.dll','dxil.dll','opengl32sw.dll','qmltooling') {
        if (Test-Path -LiteralPath "$stage\$excluded") { throw "Unexpected Qt deployment item: $excluded" }
    }
    foreach ($dll in $RuntimeDlls) {
        Copy-Item -LiteralPath "$DepsRoot\bin\$dll" -Destination "$stage\$dll" -Force
    }
    foreach ($required in 'Qt6Core.dll','Qt6Gui.dll','Qt6Network.dll','Qt6Widgets.dll','Qt6Quick.dll',
             'Qt6Qml.dll','Qt6Multimedia.dll','platforms\qwindows.dll','tls\qopensslbackend.dll',
             'qml\QtQuick\Controls\Basic\qmldir','qml\QtQuick\Layouts\qmldir') {
        Require-File "$stage\$required"
    }
    @('[Paths]','Prefix=.','Plugins=.','QmlImports=qml') | Set-Content -LiteralPath "$stage\qt.conf" -Encoding ASCII
    Copy-Item -LiteralPath "$root\LICENSE" -Destination "$stage\LICENSE.txt"
    Copy-Item -Recurse -LiteralPath "$root\licenses" -Destination "$stage\licenses"
    Copy-Item -LiteralPath "$DepsRoot\include\expat.h" -Destination "$stage\licenses\expat.h"
    Copy-Item -LiteralPath "$root\scripts\windows-login.ps1" -Destination "$stage\windows-login.ps1"
    $zip = "$run\WirelessDockClient-$version-$build-x64.zip"
    Compress-Archive -LiteralPath $stage -DestinationPath $zip -CompressionLevel Fastest
    Write-Host "Portable application: $exe"
    Get-FileHash -LiteralPath $zip -Algorithm SHA256 | Format-List
    if ($Installer) {
        Invoke-Checked $IsccPath @("/DStageDir=$stage","/DOutDir=$run","/DAppVersion=$version","/DBuildNumber=$build",
                                   "$PSScriptRoot\wireless-dock.iss")
        $setup = "$run\WirelessDockSetup-$version-$build-x64.exe"
        Require-File $setup
        $info = (Get-Item -LiteralPath $setup).VersionInfo
        if ($info.ProductVersion.Trim() -cne $release -or $info.FileVersion.Trim() -cne "$version.$build") {
            throw 'Installer version does not match VERSION.'
        }
        Get-FileHash -LiteralPath $setup -Algorithm SHA256 | Format-List
    }
} finally {
    $env:PATH = $oldPath
}
