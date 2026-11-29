# Shared by the two interactive local-play shortcuts in the project root.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('Host','Client')][string]$Role,
    [Parameter(Mandatory)][ValidateRange(1,65535)][int]$Port,
    [Parameter(Mandatory)][string]$ProjectPath,
    [Parameter(Mandatory)][string]$EditorPath
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $ProjectPath
$projectName = [IO.Path]::GetFileNameWithoutExtension($ProjectPath)
$address = "127.0.0.1:$Port"
$isHostRole = $Role -eq 'Host'

function Test-LocalPlayPort {
    foreach ($endpoint in [Net.NetworkInformation.IPGlobalProperties]::GetIPGlobalProperties().GetActiveUdpListeners()) {
        if ($endpoint.Port -eq $Port -and $endpoint.Address.ToString() -in @('127.0.0.1','0.0.0.0','::')) { return $true }
    }
    return $false
}

if (!(Test-Path -LiteralPath $EditorPath -PathType Leaf)) { throw "Unreal Editor was not found: $EditorPath" }
$module = Join-Path $projectRoot "Binaries\Win64\UnrealEditor-$projectName.dll"
if (!(Test-Path -LiteralPath $module -PathType Leaf)) {
    throw "The project's Editor module is missing. Run BuildAndLaunch.cmd -NoLaunch once, then try again."
}

# Hold the host startup slot until the game net driver is listening. Clients can start in parallel.
$hostGate = $null
$ownsGate = $false
try {
    if ($isHostRole) {
        $hostGate = [Threading.Mutex]::new($false, "Local\HAL-LocalPlay-Host-$Port")
        try { $ownsGate = $hostGate.WaitOne(0) } catch [Threading.AbandonedMutexException] { $ownsGate = $true }
        if (!$ownsGate) { throw "A Host is starting on $address. Use StartClient.cmd to join it." }
        if (Test-LocalPlayPort) { throw "UDP $Port is in use. To join the running Host use StartClient.cmd, or use -Port with the same free port on both shortcuts." }
        $url = '/Game/Maps/MVPB_PracticeRoom?listen'
        $windowName = "HAL-Host-$Port"
        $readyLine = "LogNet: .*GameNetDriver.*listening on port $Port\b"
    } else {
        Write-Host "Waiting for the local Host on $address ..."
        $deadline = [DateTime]::UtcNow.AddSeconds(60)
        while (!(Test-LocalPlayPort)) {
            if ([DateTime]::UtcNow -ge $deadline) { throw "No local Host is listening on $address. Open StartHost.cmd with the same port." }
            Start-Sleep -Milliseconds 350
        }
        $url = $address
        $windowName = "HAL-Client-$PID"
        $readyLine = 'UPendingNetGame::TravelCompleted Pending net game travel completed'
    }

    $logDir = Join-Path $projectRoot 'Saved\LocalMultiplayer'
    [void][IO.Directory]::CreateDirectory($logDir)
    $logPath = Join-Path $logDir ('{0}-{1:yyyyMMdd-HHmmss-fff}-{2}.log' -f $windowName,(Get-Date),$PID)
    # Let the other local editor-game window replace an asset while this window still reads its old version.
    $gameArgs = @('"{0}"' -f $ProjectPath) + @($url,'-game','-windowed','-ResX=960','-ResY=540',
        '-ini:Engine:[ConsoleVariables]:file.allowdeleteopenfiles=1',
        '-multiprocess','-NoLiveCoding','-nosplash',("-ini:Game:[/Script/EngineSettings.GeneralProjectSettings]:ProjectDisplayedTitle=$windowName"),
        ('-abslog="{0}"' -f $logPath))
    if ($isHostRole) {
        $gameArgs += @("-port=$Port",'-MULTIHOME=127.0.0.1','-ini:Engine:[/Script/OnlineSubsystemUtils.IpNetDriver]:MaxPortCountToTry=0')
    }
    # These are the playable windows, so keep graphics, sound and local input enabled.
    $game = Start-Process -FilePath $EditorPath -ArgumentList $gameArgs -WorkingDirectory $projectRoot -WindowStyle Normal -PassThru
    Write-Host "$Role PID $($game.Id) | $address | $logPath"
    $deadline = [DateTime]::UtcNow.AddSeconds(90)
    while (!$game.HasExited -and [DateTime]::UtcNow -lt $deadline) {
        if (Test-Path -LiteralPath $logPath) {
            if (Select-String -LiteralPath $logPath -Pattern $readyLine -Quiet) {
                Write-Host "$Role ready on $address."
                return
            }
            if (Select-String -LiteralPath $logPath -Pattern 'LogNet: (Error: )?(Network Failure|NetworkFailure)|BroadcastNetworkFailure: FailureType|Failed to init net driver' -Quiet) { break }
        }
        Start-Sleep -Milliseconds 400
    }
    throw "Could not confirm that $Role is ready on $address. See the game window and $logPath"
} finally {
    if ($ownsGate) { $hostGate.ReleaseMutex() }
    if ($hostGate) { $hostGate.Dispose() }
}
