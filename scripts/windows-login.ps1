# SPDX-License-Identifier: GPL-3.0-only
# User-selected sign-in shortcut. No service, scheduled task or elevation.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$ClientExe,
    [switch]$Connect
)
$ErrorActionPreference='Stop'
$file=Get-Item -LiteralPath $ClientExe
if($file.PSIsContainer -or $file.Name -ne 'WirelessDockClient.exe'){
    throw 'Select the packaged WirelessDockClient.exe.'
}
$startup=[Environment]::GetFolderPath([Environment+SpecialFolder]::Startup)
if(!$startup -or !(Test-Path -LiteralPath $startup)){throw 'User Startup folder not found.'}
$shortcut=Join-Path $startup 'Wireless Dock.lnk'
$shell=New-Object -ComObject WScript.Shell
$link=$shell.CreateShortcut($shortcut)
$exists=Test-Path -LiteralPath $shortcut
if($exists -and ((Split-Path -Leaf $link.TargetPath) -ne 'WirelessDockClient.exe' -or
                 $link.Arguments -notin @('--tray', '--tray --connect'))){
    throw 'An unrelated shortcut already uses this name.'
}
$start=$Connect.IsPresent
if($exists -and !$PSBoundParameters.ContainsKey('Connect')){ $start=$link.Arguments -eq '--tray --connect' }
$launchArgs=if($start){'--tray --connect'}else{'--tray'}
$link.TargetPath=$file.FullName
$link.Arguments=$launchArgs
$link.WorkingDirectory=$file.DirectoryName
$link.Description='Wireless Dock display agent'
$link.Save()
$saved=$shell.CreateShortcut($shortcut)
if($saved.TargetPath -ne $file.FullName -or $saved.Arguments -ne $launchArgs){
    throw 'Shortcut verification failed.'
}
Write-Output ("Wireless Dock at sign-in: {0}" -f $saved.Arguments)
