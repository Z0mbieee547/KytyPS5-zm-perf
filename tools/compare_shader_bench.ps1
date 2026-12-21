param(
    [Parameter(Mandatory=$true)][string]$Baseline,
    [string]$Candidate = "",
    [int]$MinCalls = 10,
    [int]$Top = 15
)

$baseRows = Import-Csv $Baseline
if (-not $Candidate) {
    Write-Host "=== Single-Run Shader Bench Summary: $Baseline ($($baseRows.Count) unique shaders) ==="
    $totMs = ($baseRows | Measure-Object -Property total_ms -Sum).Sum
    $totCalls = ($baseRows | Measure-Object -Property calls -Sum).Sum
    Write-Host ("Total tracked shader CPU+wait time: {0:N1} ms across {1:N0} calls" -f $totMs, $totCalls)
    $baseRows | Sort-Object { [double]$_.total_ms } -Descending | Select-Object -First $Top |
        Format-Table -AutoSize kind, primary_hash, secondary_hash, calls, total_ms, avg_us, p50_us, p95_us, cpu_only_avg_us, gpu_comm_avg_us, fence_wait_avg_us, sync_buf_avg_us, find_buf_avg_us, commit_avg_us
    exit 0
}

$candRows = Import-Csv $Candidate
$candMap = @{}
foreach ($r in $candRows) {
    $k = "$($r.kind)|$($r.primary_hash)|$($r.secondary_hash)"
    $candMap[$k] = $r
}

$matched = @()
$baseTotMs = 0.0
$matchedBaseMs = 0.0
$wBaseAvgMs = 0.0; $wCandAvgMs = 0.0
$wBaseP50Ms = 0.0; $wCandP50Ms = 0.0
$wBaseCpuMs = 0.0; $wCandCpuMs = 0.0
$wBaseGpuMs = 0.0; $wCandGpuMs = 0.0
$wBaseFenceMs = 0.0; $wCandFenceMs = 0.0
$wBaseFindMs = 0.0; $wCandFindMs = 0.0
$wBaseRebindMs = 0.0; $wCandRebindMs = 0.0
$wBaseCommitMs = 0.0; $wCandCommitMs = 0.0

foreach ($b in $baseRows) {
    $bMs = [double]$b.total_ms
    $baseTotMs += $bMs
    $bCalls = [double]$b.calls
    if ($bCalls -lt $MinCalls) { continue }
    $k = "$($b.kind)|$($b.primary_hash)|$($b.secondary_hash)"
    if (-not $candMap.ContainsKey($k)) { continue }
    $c = $candMap[$k]
    if ([double]$c.calls -lt $MinCalls) { continue }

    $matchedBaseMs += $bMs
    $w = $bCalls / 1000.0 # weight in ms per us
    $bAvg = [double]$b.avg_us; $cAvg = [double]$c.avg_us
    $bP50 = [double]$b.p50_us; $cP50 = [double]$c.p50_us
    $bCpu = [double]$b.cpu_only_avg_us; $cCpu = [double]$c.cpu_only_avg_us
    $bGpu = [double]$b.gpu_comm_avg_us; $cGpu = [double]$c.gpu_comm_avg_us
    $bFnc = [double]$b.fence_wait_avg_us; $cFnc = [double]$c.fence_wait_avg_us
    $bFnd = [double]$b.find_buf_avg_us; $cFnd = [double]$c.find_buf_avg_us
    $bReb = [double]$b.rebind_buf_avg_us; $cReb = [double]$c.rebind_buf_avg_us
    $bCom = [double]$b.commit_avg_us; $cCom = [double]$c.commit_avg_us

    $wBaseAvgMs += $w * $bAvg; $wCandAvgMs += $w * $cAvg
    $wBaseP50Ms += $w * $bP50; $wCandP50Ms += $w * $cP50
    $wBaseCpuMs += $w * $bCpu; $wCandCpuMs += $w * $cCpu
    $wBaseGpuMs += $w * $bGpu; $wCandGpuMs += $w * $cGpu
    $wBaseFenceMs += $w * $bFnc; $wCandFenceMs += $w * $cFnc
    $wBaseFindMs += $w * $bFnd; $wCandFindMs += $w * $cFnd
    $wBaseRebindMs += $w * $bReb; $wCandRebindMs += $w * $cReb
    $wBaseCommitMs += $w * $bCom; $wCandCommitMs += $w * $cCom

    $matched += [PSCustomObject]@{
        kind = $b.kind
        primary = $b.primary_hash
        secondary = $b.secondary_hash
        b_calls = [int]$b.calls
        c_calls = [int]$c.calls
        b_avg = [math]::Round($bAvg, 2)
        c_avg = [math]::Round($cAvg, 2)
        d_pct = if ($bAvg -gt 0) { [math]::Round((($cAvg - $bAvg) / $bAvg) * 100.0, 1) } else { 0.0 }
        b_p50 = [math]::Round($bP50, 2)
        c_p50 = [math]::Round($cP50, 2)
        b_gpu = [math]::Round($bGpu, 2)
        c_gpu = [math]::Round($cGpu, 2)
        w_delta_ms = [math]::Round($w * ($cAvg - $bAvg), 2)
    }
}

function Show-Delta($name, $a, $b) {
    $pct = if ($a -gt 0) { (($b - $a) / $a) * 100.0 } else { 0.0 }
    Write-Host ("  {0,-18}: {1,9:N2} ms -> {2,9:N2} ms  ({3:+0.0;-0.0;0.0}%)" -f $name, $a, $b, $pct)
}

$covPct = if ($baseTotMs -gt 0) { ($matchedBaseMs / $baseTotMs) * 100.0 } else { 0.0 }
Write-Host "=== Camera-Independent Shader Hash Comparison ==="
Write-Host ("Baseline : {0}" -f $Baseline)
Write-Host ("Candidate: {0}" -f $Candidate)
Write-Host ("Matched  : {0} unique shaders (min_calls={1}, covers {2:N1}% of baseline shader time)" -f $matched.Count, $MinCalls, $covPct)
Write-Host ""
Write-Host "Weighted Totals (normalized to Baseline call counts):"
Show-Delta "Total (avg)" $wBaseAvgMs $wCandAvgMs
Show-Delta "Total (p50)" $wBaseP50Ms $wCandP50Ms
Show-Delta "CPU-only" $wBaseCpuMs $wCandCpuMs
Show-Delta "GPU comm/wait" $wBaseGpuMs $wCandGpuMs
Show-Delta "  FenceWait" $wBaseFenceMs $wCandFenceMs
Show-Delta "  FindBuf" $wBaseFindMs $wCandFindMs
Show-Delta "  RebindBuf" $wBaseRebindMs $wCandRebindMs
Show-Delta "  Commit" $wBaseCommitMs $wCandCommitMs

Write-Host ""
Write-Host "=== Top $Top Improvements (by weighted ms saved) ==="
$matched | Sort-Object w_delta_ms | Select-Object -First $Top | Format-Table -AutoSize

Write-Host "=== Top $Top Regressions (by weighted ms added) ==="
$matched | Sort-Object w_delta_ms -Descending | Select-Object -First $Top | Format-Table -AutoSize
