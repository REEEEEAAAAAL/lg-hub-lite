param(
    [Parameter(Mandatory)][int]$ProcessId,
    [Parameter(Mandatory)][ValidateSet('Window', 'Tray')][string]$State,
    [ValidateSet('Still', 'Moving')][string]$Mouse = 'Still'
)

$ErrorActionPreference = 'Stop'
$process = Get-Process -Id $ProcessId
if ($process.ProcessName -ne 'LG Hub Lite') {
    throw "Process $ProcessId is not LG Hub Lite."
}

function Confirm-State {
    $process.Refresh()
    if ($process.HasExited) { throw 'LG Hub Lite exited during sampling.' }
    if (($process.MainWindowHandle -ne [IntPtr]::Zero) -ne ($State -eq 'Window')) {
        throw "LG Hub Lite did not stay in the $State state."
    }
}

Confirm-State
Start-Sleep -Seconds 30
Confirm-State
$initialCpu = $process.TotalProcessorTime.TotalSeconds
$timer = [Diagnostics.Stopwatch]::StartNew()
$peakPrivate = $peakWorking = $peakHandles = $peakThreads = 0
do {
    Confirm-State
    $peakPrivate = [Math]::Max($peakPrivate, $process.PrivateMemorySize64)
    $peakWorking = [Math]::Max($peakWorking, $process.WorkingSet64)
    $peakHandles = [Math]::Max($peakHandles, $process.HandleCount)
    $peakThreads = [Math]::Max($peakThreads, $process.Threads.Count)
    if ($timer.Elapsed.TotalSeconds -lt 300) { Start-Sleep -Seconds 1 }
} while ($timer.Elapsed.TotalSeconds -lt 300)
Confirm-State
$cpu = $process.TotalProcessorTime.TotalSeconds - $initialCpu
$elapsed = $timer.Elapsed.TotalSeconds
$cores = [Environment]::ProcessorCount
$normalized = 100 * $cpu / ($elapsed * $cores)
$privateLimit = if ($State -eq 'Tray') { 15 } else { 30 }
$workingLimit = if ($State -eq 'Tray') { 20 } else { 30 }
$cpuLimit = if ($State -eq 'Tray') { 0.1 } else { 0.5 }
[pscustomobject]@{
    State = $State
    Mouse = $Mouse
    Windows = [Environment]::OSVersion.VersionString
    Processor = $env:PROCESSOR_IDENTIFIER
    LogicalProcessors = $cores
    Seconds = [Math]::Round($elapsed, 2)
    CpuSeconds = [Math]::Round($cpu, 6)
    NormalizedCpuPercent = [Math]::Round($normalized, 6)
    PeakPrivateMiB = [Math]::Round($peakPrivate / 1MB, 2)
    PeakWorkingSetMiB = [Math]::Round($peakWorking / 1MB, 2)
    PeakHandles = $peakHandles
    PeakThreads = $peakThreads
    MeetsBudget = ($normalized -le $cpuLimit -and $peakPrivate / 1MB -le $privateLimit -and $peakWorking / 1MB -le $workingLimit)
}
