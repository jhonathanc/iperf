[CmdletBinding()]
param(
    [ValidateSet('Baseline', 'BufferSweep', 'Stress', 'Sustained', 'Recovery', 'PoolComparison', 'ParallelRecovery')]
    [string]$Profile = 'Baseline',
    [string]$PS3 = '192.168.15.75',
    [ValidateRange(1, 65535)]
    [int]$Port = 5201,
    [string]$IperfPath = 'iperf3.exe',
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9_.-]*$')]
    [string]$Build = 'reference',
    [ValidateRange(1, 65536)]
    [int]$PoolKiB = 128,
    [ValidateRange(1, 600)]
    [int]$Seconds = 10,
    [ValidateRange(1, 65536)]
    [int]$FailureWindowKiB = 1024,
    [string]$OutputRoot = (Join-Path $PSScriptRoot 'build\benchmarks'),
    [string]$CompareWithCsv
)

$ErrorActionPreference = 'Stop'
$address = $null
if (![Net.IPAddress]::TryParse($PS3, [ref]$address) -or
    $address.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork) {
    throw 'Informe o IPv4 numerico do PS3.'
}
$executable = (Get-Command -Name $IperfPath -CommandType Application -ErrorAction Stop).Source
$reference = @()
if ($CompareWithCsv) {
    $reference = @(Import-Csv -LiteralPath $CompareWithCsv)
}
$run = [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ')
$directory = Join-Path (Join-Path (Join-Path $OutputRoot $run) $Build) "pool-$($PoolKiB)KiB"
$directory = (New-Item -ItemType Directory -Path $directory -Force).FullName
$csv = Join-Path $directory 'results.csv'
$csvFormat = @{ LiteralPath = $csv; Encoding = 'UTF8' }
if ($PSVersionTable.PSVersion.Major -lt 6) { $csvFormat.NoTypeInformation = $true }
$invariant = [Globalization.CultureInfo]::InvariantCulture

function New-Case($Group, $Streams, $Direction, $Duration, $Window, $Trial) {
    [pscustomobject]@{
        Group = $Group; Streams = $Streams; Direction = $Direction
        Seconds = $Duration; WindowKiB = $Window; Trial = $Trial
    }
}

function Get-Cases {
    if ($Profile -eq 'ParallelRecovery') {
        foreach ($trial in 1..3) {
            New-Case 'ParallelRecovery' 4 'reverse' 3 256 $trial
        }
        New-Case 'ParallelRecovery' 4 'reverse' $Seconds 256 4
    }
    if ($Profile -in @('Baseline', 'PoolComparison')) {
        foreach ($streams in 1, 2, 4) {
            foreach ($direction in 'forward', 'reverse') {
                New-Case 'Baseline' $streams $direction $Seconds 0 1
            }
        }
    }
    if ($Profile -in @('BufferSweep', 'PoolComparison')) {
        foreach ($window in 64, 128, 160, 192, 224, 256, 288, 320, 384, 448, 512, 768, 1024) {
            foreach ($direction in 'forward', 'reverse') {
                New-Case 'BufferSweep' 1 $direction $Seconds $window 1
            }
        }
    }
    if ($Profile -in @('Stress', 'PoolComparison')) {
        foreach ($direction in 'forward', 'reverse') {
            foreach ($trial in 1..10) {
                New-Case 'Stress' 1 $direction $Seconds 256 $trial
            }
        }
    }
    if ($Profile -in @('Sustained', 'PoolComparison')) {
        foreach ($duration in 120, 300) {
            foreach ($direction in 'forward', 'reverse') {
                New-Case 'Sustained' 1 $direction $duration 256 1
            }
        }
    }
    if ($Profile -eq 'Recovery') {
        New-Case 'RecoveryTrigger' 1 'reverse' ([Math]::Min(5, $Seconds)) $FailureWindowKiB 1
    }
}

function Invoke-Case($Case, $Index, $RecoveryFor) {
    $base = Join-Path $directory ('{0:000}-{1}-{2}-p{3}-w{4}k-r{5}' -f $Index,
        $Case.Group, $Case.Direction, $Case.Streams, $Case.WindowKiB, $Case.Trial)
    $argv = @('-c', $address.IPAddressToString, '-p', $Port, '-P', $Case.Streams,
        '-t', $Case.Seconds, '-J', '--connect-timeout', 3000)
    if ($Case.Direction -eq 'reverse') { $argv += '-R' }
    if ($Case.WindowKiB) { $argv += @('-w', "$($Case.WindowKiB)K") }

    $started = [DateTime]::UtcNow
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $info = New-Object Diagnostics.ProcessStartInfo
    $info.FileName = $executable
    $info.Arguments = $argv -join ' '
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $process = New-Object Diagnostics.Process
    $process.StartInfo = $info
    $stdout = ''
    $stderr = ''
    $exitCode = $null
    $timedOut = $false
    try {
        $null = $process.Start()
        $readOutput = $process.StandardOutput.ReadToEndAsync()
        $readError = $process.StandardError.ReadToEndAsync()
        $timedOut = !$process.WaitForExit(($Case.Seconds + 20) * 1000)
        if ($timedOut -and !$process.HasExited) {
            try { $process.Kill() } catch {
                if (!$process.HasExited) { throw }
            }
        }
        if ($process.WaitForExit(3000)) { $exitCode = $process.ExitCode }
        if ($readOutput.Wait(3000)) { $stdout = $readOutput.Result }
        if ($readError.Wait(3000)) { $stderr = $readError.Result }
    } catch {
        $stderr += [Environment]::NewLine + $_.Exception.Message
    } finally {
        $process.Dispose()
    }
    [IO.File]::WriteAllText("$base.stdout.txt", $stdout)
    [IO.File]::WriteAllText("$base.stderr.txt", $stderr)
    $json = $null
    if ($stdout.Trim()) {
        try { $json = ConvertFrom-Json -InputObject $stdout -ErrorAction Stop } catch {}
    }
    if ($null -ne $json) { [IO.File]::WriteAllText("$base.json", $stdout) }

    $reason = ($json.error, $stderr | Where-Object { $_ }) -join ' '
    $reason = $reason.Trim()
    $status = 'Failed'
    if ($timedOut) {
        $status = 'Timeout'
    } elseif ($exitCode -eq 0 -and $json.end.sum_sent -and $json.end.sum_received -and !$json.error) {
        $status = 'OK'
    } elseif ($reason -match 'connection refused|unable to connect to server|no route to host|actively refused') {
        $status = 'Unavailable'
    } elseif ($reason -match 'no buffer space|unable to set socket buffer|allocat|ENOBUFS|ENOMEM|socket buffer size not set correctly') {
        $status = 'AllocationOrBuffer'
    } elseif ($reason -match 'closed|reset|broken pipe|lost connection|forcibly closed') {
        $status = 'Interrupted'
    }
    if ($status -eq 'OK' -and $Case.Group -eq 'ParallelRecovery') {
        $active = @($json.end.streams | Where-Object { $_.receiver.bytes -gt 0 })
        if ($active.Count -ne $Case.Streams) {
            $status = 'Failed'
            $reason = 'Nem todos os fluxos receberam dados.'
        }
    }
    $sent = $null
    $received = $null
    if ($json.end.sum_sent) {
        $sent = ([Math]::Round($json.end.sum_sent.bits_per_second / 1000000, 3)).ToString($invariant)
    }
    if ($json.end.sum_received) {
        $received = ([Math]::Round($json.end.sum_received.bits_per_second / 1000000, 3)).ToString($invariant)
    }
    $prior = $reference | Where-Object {
        $_.Status -eq 'OK' -and $_.Group -eq $Case.Group -and $_.Direction -eq $Case.Direction -and
        $_.Streams -eq $Case.Streams -and $_.Seconds -eq $Case.Seconds -and
        $_.WindowKiB -eq $Case.WindowKiB -and $_.Trial -eq $Case.Trial
    } | Select-Object -First 1
    $delta = $null
    $priorMbps = 0.0
    if ($status -eq 'OK' -and $prior -and
        [double]::TryParse($prior.ReceivedMbps, [Globalization.NumberStyles]::Float,
            $invariant, [ref]$priorMbps) -and $priorMbps -gt 0) {
        $delta = ([Math]::Round(100 * ([double]$received / $priorMbps - 1), 2)).ToString($invariant)
    }
    [pscustomobject][ordered]@{
        Index = $Index; UTC = $started.ToString('o')
        RuntimeSeconds = ([Math]::Round($clock.Elapsed.TotalSeconds, 3)).ToString($invariant)
        Build = $Build; PoolKiB = $PoolKiB; PS3 = $address.IPAddressToString; Port = $Port
        Group = $Case.Group; Streams = $Case.Streams; Direction = $Case.Direction
        Seconds = $Case.Seconds; WindowKiB = $Case.WindowKiB; Trial = $Case.Trial
        ExitCode = $exitCode; TimedOut = $timedOut; Status = $status; RecoveryFor = $RecoveryFor
        SentMbps = $sent; ReceivedMbps = $received; SentBytes = $json.end.sum_sent.bytes
        ReceivedBytes = $json.end.sum_received.bytes; PriorBuild = $prior.Build
        PriorReceivedMbps = $prior.ReceivedMbps; ReceiveDeltaPercent = $delta
        Error = $reason; Arguments = $info.Arguments; OutputPrefix = [IO.Path]::GetFileName($base)
    }
}

$results = New-Object 'System.Collections.Generic.List[object]'
$index = 0
$intervention = $false
foreach ($case in Get-Cases) {
    $result = Invoke-Case $case (++$index) $null
    $results.Add($result)
    $results | Export-Csv @csvFormat
    Write-Host ("[{0}] {1} {2} P{3}: {4}" -f $index, $case.Group, $case.Direction,
        $case.Streams, $result.Status)
    if ($result.Status -eq 'Unavailable') {
        $intervention = $true
        break
    }
    if ($result.Status -ne 'OK' -or $Profile -in @('Recovery', 'ParallelRecovery')) {
        Start-Sleep -Milliseconds 500
        $probe = New-Case 'RecoveryProbe' 1 'forward' 2 64 1
        $recovery = Invoke-Case $probe (++$index) $result.Index
        $results.Add($recovery)
        $results | Export-Csv @csvFormat
        Write-Host ("[{0}] RecoveryProbe: {1}" -f $index, $recovery.Status)
        if ($recovery.Status -ne 'OK') {
            $intervention = $true
            break
        }
    }
}
Write-Host "Resultados: $csv"
if ($intervention) {
    Write-Warning 'Pare a bateria e confira manualmente se o servidor continua ativo no PS3.'
    exit 2
}
if ($Profile -eq 'ParallelRecovery' -and @($results | Where-Object Status -ne 'OK').Count) {
    exit 1
}
