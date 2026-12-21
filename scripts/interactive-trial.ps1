# SPDX-License-Identifier: GPL-3.0-only
# Run a single, time-limited, view-only display test in the signed-in desktop.
# The transient PIN stays in process pipes. No task, key or video is retained.
param(
    [Parameter(Mandatory)][ipaddress]$Server,
    [ValidateRange(1,65535)][int]$Port,
    [ValidateSet(1,2,3)][int]$Tracks = 3,
    [ValidateSet(60,90,120)][int]$Fps = 90,
    [ValidateRange(3,60)][int]$Seconds = 8,
    [ValidateSet(0,1)][int]$Portrait = 0,
    [ValidateSet(0,1)][int]$FullChroma = 0,
    [ValidateSet(0,1)][int]$DeskRate = 0,
    [ValidateSet(0,1)][int]$BorrowCenter = 0,
    [ValidateSet(0,1)][int]$HiDpi = 0,
    [ValidateSet('screens','preview')][string]$Mode = 'screens',
    [ValidatePattern('^WDTrial-[0-9a-f]{32}$')][string]$PipeName
)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$exe=Join-Path $root 'build\windows-client\WirelessDockClient.exe'
if(!(Test-Path -LiteralPath $exe)){throw "No trial executable at $exe"}
if($PipeName){
    $pipe=[IO.Pipes.NamedPipeClientStream]::new('.',$PipeName,[IO.Pipes.PipeDirection]::Out)
    $proc=[Diagnostics.Process]::new()
    try {
        $pipe.Connect(7000)
        $out=[IO.StreamWriter]::new($pipe,[Text.UTF8Encoding]::new($false))
        $out.AutoFlush=$true
        $proc.StartInfo.FileName=$exe
        $extra=if($Portrait){'--portrait'}else{''}
        if($FullChroma){ $extra+=' --444' }
        if($DeskRate){ $extra+=' --desk-rate' }
        if($BorrowCenter){ $extra+=' --borrow-center' }
        if($HiDpi){ $extra+=' --hidpi' }
        $proc.StartInfo.Arguments="--trial $Server $Port $Tracks $Fps $Seconds $extra --$Mode"
        $proc.StartInfo.UseShellExecute=$false
        $proc.StartInfo.RedirectStandardOutput=$true
        $proc.StartInfo.RedirectStandardError=$true
        $proc.StartInfo.EnvironmentVariables['PATH']="$root\deps\msvc-x64\bin;C:\Qt\6.8.1\msvc2022_64\bin;$env:PATH"
        if(!$proc.Start()){throw 'Client failed to start'}
        $errors=$proc.StandardError.ReadToEndAsync()
        while(($line=$proc.StandardOutput.ReadLine()) -ne $null){
            if($line -match '^PAIR [0-9]{4}$'){ $out.WriteLine($line) }
        }
        $proc.WaitForExit()
        $out.WriteLine($errors.Result)
        $out.WriteLine("EXIT "+$proc.ExitCode)
    } finally { $pipe.Dispose(); $proc.Dispose() }
    exit 0
}
$user=[Security.Principal.WindowsIdentity]::GetCurrent()
$name='WDTrial-'+[Guid]::NewGuid().ToString('N')
$security=[IO.Pipes.PipeSecurity]::new()
$security.AddAccessRule([IO.Pipes.PipeAccessRule]::new($user.User,'ReadWrite','Allow'))
$pipe=[IO.Pipes.NamedPipeServerStream]::new($name,'In',1,'Byte','Asynchronous',4096,4096,$security)
$registered=$false
$result=10
try {
    $cmd="-NoProfile -File `"$PSCommandPath`" -Server $Server -Port $Port -Tracks $Tracks -Fps $Fps -Seconds $Seconds -Mode $Mode -Portrait $Portrait -FullChroma $FullChroma -BorrowCenter $BorrowCenter -HiDpi $HiDpi -PipeName $name"
    $cmd+=" -DeskRate $DeskRate"
    $action=New-ScheduledTaskAction -Execute "$PSHOME\powershell.exe" -Argument $cmd
    $identity=New-ScheduledTaskPrincipal -UserId $user.Name -LogonType Interactive -RunLevel Limited
    $settings=New-ScheduledTaskSettingsSet -ExecutionTimeLimit (New-TimeSpan -Minutes 2) -AllowStartIfOnBatteries
    Register-ScheduledTask -TaskName $name -Action $action -Principal $identity -Settings $settings |Out-Null
    $registered=$true
    Start-ScheduledTask -TaskName $name
    if(!$pipe.WaitForConnectionAsync().Wait(14000)){ throw 'No signed-in desktop available' }
    $reader=[IO.StreamReader]::new($pipe)
    while(($line=$reader.ReadLine()) -ne $null){
        if($line -match '^PAIR [0-9]{4}$'){ [Console]::Out.WriteLine($line); [Console]::Out.Flush() }
        elseif($line -match '^EXIT (-?[0-9]+)$'){ $result=[int]$Matches[1] }
        else { [Console]::Error.WriteLine($line) }
    }
} finally {
    $pipe.Dispose()
    if($registered){Unregister-ScheduledTask -TaskName $name -Confirm:$false}
}
exit $result
