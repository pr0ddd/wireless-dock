# SPDX-License-Identifier: GPL-3.0-only
# User-selected sign-in shortcut. No service, scheduled task or elevation.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$ClientExe)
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
if((Test-Path -LiteralPath $shortcut) -and
   ((Split-Path -Leaf $link.TargetPath) -ne 'WirelessDockClient.exe' -or $link.Arguments -ne '--tray')){
    throw 'An unrelated shortcut already uses this name.'
}
$link.TargetPath=$file.FullName
$link.Arguments='--tray'
$link.WorkingDirectory=$file.DirectoryName
$link.Description='Wireless Dock display agent'
$link.Save()
$saved=$shell.CreateShortcut($shortcut)
if($saved.TargetPath -ne $file.FullName -or $saved.Arguments -ne '--tray'){
    throw 'Shortcut verification failed.'
}
Write-Output ("Verified user Startup shortcut: {0} {1}" -f $saved.TargetPath,$saved.Arguments)
