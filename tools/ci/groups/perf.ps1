# CI group "perf" (queue: performance regression CI): frame time, start-up time, memory and graph speed on a FIXED scene
# (Tests/RenderReference, its bookmark 1 view, Release, 120 frames; the median of 3 runs), compared with the committed
# baseline tools/ci/perf-baseline.json. A hosted runner is noisy, so a metric that is 1.5x the baseline only warns and
# only 2x (or more) fails. No baseline recorded yet = a notice with the numbers to commit. Writes perf-result.json
# (uploaded as an artifact). Run through tools/ci/run.ps1 (dot-sourced after common.ps1, from the repository root).

$warnAt = 1.5; $failAt = 2.0
function Get-Median([double[]]$v) { $s = $v | Sort-Object; return $s[[int][math]::Floor(($s.Count - 1) / 2)] }

$a = "$PWD/Tests/RenderReference/Assets"
$startup = @(); $frame = @(); $ram = @()
for ($i = 0; $i -lt 3; $i++) {
  $env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
  $log = Invoke-Editor 'Release' @{ BDG_ASSETS = $a; BDG_SCENE_FILE = "$a/Scenes/RenderReference.scene" } 120
  Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
  if ($log -match 'perf: startup_to_first_frame_ms=(\d+)') { $startup += [double]$Matches[1] } else { $errors += 'perf: startup line missing' }
  if ($log -match 'perf: avg_frame_ms=([\d.]+)') { $frame += [double]$Matches[1] } else { $errors += 'perf: avg_frame_ms line missing' }
  if ($log -match 'perf: ram_mb=(\d+)') { $ram += [double]$Matches[1] } else { $errors += 'perf: ram_mb line missing' }
}
$metrics = [ordered]@{}
if ($startup.Count) { $metrics['startup_ms'] = Get-Median $startup }
if ($frame.Count) { $metrics['avg_frame_ms'] = Get-Median $frame }
if ($ram.Count) { $metrics['ram_mb'] = Get-Median $ram }

$out = (& build/Release/BidulgiTests.exe 'GX-P' 2>&1) -join "`n"
if ($out -match 'graph speed \(ns per pass, old -> new\): set [\d.]+ -> ([\d.]+), ops [\d.]+ -> ([\d.]+), call [\d.]+ -> ([\d.]+); 100 objects x 10 nodes: [\d.]+ -> ([\d.]+) ms') {
  $metrics['graph_set_ns'] = [double]$Matches[1]; $metrics['graph_ops_ns'] = [double]$Matches[2]
  $metrics['graph_call_ns'] = [double]$Matches[3]; $metrics['graph_100x10_ms'] = [double]$Matches[4]
} else { $errors += 'perf: graph speed line missing' }

$result = [ordered]@{ runner = $(if ($env:RUNNER_OS) { "$env:RUNNER_OS hosted (software OpenGL)" } else { 'local' }); metrics = $metrics }
$result | ConvertTo-Json -Depth 4 | Set-Content perf-result.json -Encoding utf8
foreach ($k in $metrics.Keys) { Write-Host "perf $k = $($metrics[$k])" }

$basePath = 'tools/ci/perf-baseline.json'
$compare = $env:CI_PERF_COMPARE -ne '0'
$base = if ($compare -and (Test-Path $basePath)) { (Get-Content $basePath -Raw -Encoding utf8 | ConvertFrom-Json).metrics } else { $null }
$rows = @('| metric | now | baseline | ratio |', '|---|---|---|---|')
$missing = $false
foreach ($k in $metrics.Keys) {
  $now = $metrics[$k]; $b = if ($base) { $base.$k } else { $null }
  if ($null -eq $b -or [double]$b -le 0) { $missing = $true; $rows += "| $k | $now | (none) | |"; continue }
  $ratio = $now / [double]$b
  $rows += "| $k | $now | $b | $([math]::Round($ratio, 2))x |"
  if ($ratio -ge $failAt) { $errors += "perf regression: $k is $([math]::Round($ratio, 2))x the baseline ($now vs $b)" }
  elseif ($ratio -ge $warnAt) { Write-Host "::warning::perf: $k is $([math]::Round($ratio, 2))x the baseline ($now vs $b)" }
}
if ($env:GITHUB_STEP_SUMMARY) { $rows | Add-Content $env:GITHUB_STEP_SUMMARY -Encoding utf8 }
if ($missing -and $compare) {
  Write-Host "::notice::perf: no baseline for some metrics yet. Copy perf-result.json (artifact 'perf') to $basePath to start the comparison."
}
