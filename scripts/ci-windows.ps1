# SPDX-License-Identifier: GPL-3.0-only
#Requires -Version 7.0
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if (!$env:RUNNER_TEMP -or !$env:QT_ROOT_DIR) { throw 'Set RUNNER_TEMP and QT_ROOT_DIR.' }
$dir = Join-Path $env:RUNNER_TEMP ('wd-iscc-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($dir)
$setup = Join-Path $dir 'inno.exe'
$compiler = Join-Path $dir 'compiler'
$url = 'https://github.com/jrsoftware/issrc/releases/download/is-7_1_1/innosetup-7.1.1-x64.exe'
Invoke-WebRequest -Uri $url -OutFile $setup -TimeoutSec 180
if ((Get-FileHash $setup).Hash -ne '8a5a6711c3766a6e5fb74f280ba0e3551e719ce94538d901fdbd1f8f9920b3f0') {
    throw 'Unexpected Inno Setup checksum.'
}
$signature = Get-AuthenticodeSignature $setup
if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notlike '*Pyrsys B.V.*') {
    throw 'Inno Setup publisher verification failed.'
}
$options = '/PORTABLE=1 /CURRENTUSER /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /NOICONS /DIR="' + $compiler + '"'
$process = Start-Process $setup -ArgumentList $options -PassThru -Wait
if ($process.ExitCode) { throw "Inno Setup returned $($process.ExitCode)" }
& "$PSScriptRoot\build-windows.ps1" -QtRoot $env:QT_ROOT_DIR -FetchDependencies -RunTests -Installer `
    -IsccPath "$compiler\ISCC.exe" -Generator 'Visual Studio 17 2022'
