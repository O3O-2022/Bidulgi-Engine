<#
.SYNOPSIS
  Runs one CI smoke group (the same files CI runs) on this machine.
.EXAMPLE
  tools/ci/run.ps1 -Group core          # one group
  tools/ci/run.ps1 -Group all           # every smoke group in turn (about the old 50 minute script)
  tools/ci/run.ps1 -Group unit -Config Release
.NOTES
  Groups: core, ui, project, game (smoke tests), unit (unit tests + graph speed + design parity), perf (frame time, start-up, memory).
  Needs build/Release and build/Debug built (cmake --build build --config Release --target BidulgiEditor BidulgiTests bdg).
  CI's window is 1280x720 pixels with display scale 1. On a PC with another display scale this script passes the window size in
  window units that give a 1280x720 drawable (BDG_WINDOW_SIZE; e.g. 854x480 at 150 %) and sets BDG_DISPLAY_SCALE=1 so the UI is 1280x720 units like CI's (a test that sets BDG_UI_SCALE still wins); a failure here is a failure in CI.
  Pass -Size WxH to choose another. Leftovers of the run (Bidulgi.log, BugReports/, ci-* files) are removed at the end.
#>
param(
  [ValidateSet('core', 'ui', 'project', 'game', 'unit', 'perf', 'all')][string]$Group = 'all',
  [string]$Size = '',
  [switch]$Software,     # use Mesa software OpenGL like CI (needs the Mesa dlls beside the exe)
  [switch]$Compare,      # perf: compare with the committed baseline even on this PC
  [switch]$KeepFiles
)
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
Set-Location $repo

function Get-DisplayScale {
  try {
    Add-Type -Namespace Bdg -Name Shcore -MemberDefinition '[System.Runtime.InteropServices.DllImport("shcore.dll")] public static extern int GetScaleFactorForDevice(int deviceType);' -ErrorAction Stop
    $pct = [Bdg.Shcore]::GetScaleFactorForDevice(0)
    if ($pct -ge 100) { return $pct / 100.0 }
  } catch {}
  return 1.0
}

$onCI = [bool]$env:GITHUB_ACTIONS
if (-not $env:RUNNER_TEMP) { $env:RUNNER_TEMP = Join-Path ([IO.Path]::GetTempPath()) 'bdg-ci' }
New-Item -ItemType Directory -Force $env:RUNNER_TEMP | Out-Null
$env:PYTHONIOENCODING = 'utf-8'
if (-not $env:GITHUB_WORKSPACE) { $env:GITHUB_WORKSPACE = $repo } # a few checks name the checkout through it
if ($onCI -or $Software) {
  $env:MESA_GL_VERSION_OVERRIDE = '4.5'; $env:MESA_GLSL_VERSION_OVERRIDE = '450'; $env:GALLIUM_DRIVER = 'llvmpipe'
}
if ($Size) { $env:BDG_WINDOW_SIZE = $Size }
elseif (-not $onCI) {
  $scale = Get-DisplayScale
  if ($scale -gt 1.001) {
    $env:BDG_WINDOW_SIZE = '{0}x{1}' -f [int][math]::Ceiling(1280 / $scale), [int][math]::Ceiling(720 / $scale) # up: 853 at 150 % is 1279 pixels, and under 1280 the top row folds
    $env:BDG_DISPLAY_SCALE = '1' # CI's display scale: the UI is 1280x720 units there, not 853x480 (tests that set BDG_UI_SCALE still win)
  }
}
if ($env:BDG_WINDOW_SIZE) { Write-Host "window size: $($env:BDG_WINDOW_SIZE) (window units), UI scale $(if ($env:BDG_DISPLAY_SCALE) { $env:BDG_DISPLAY_SCALE } else { 'the display scale' })" }
if (-not $onCI -and -not $Compare) { $env:CI_PERF_COMPARE = '0' }

$groups = if ($Group -eq 'all') { 'core', 'ui', 'project', 'game', 'unit', 'perf' } else { @($Group) }
$failed = @()
try {
  foreach ($g in $groups) {
    Write-Host "=== group $g ($(Get-Date -Format HH:mm:ss))"
    $clock = [Diagnostics.Stopwatch]::StartNew()
    # a child shell per group (the same PowerShell that runs this script): each starts with clean variables and an exit in the
    # group ends only that group
    $psExe = (Get-Process -Id $PID).Path
    & $psExe -NoProfile -ExecutionPolicy Bypass -Command ". '$repo/tools/ci/common.ps1'; . '$repo/tools/ci/groups/$g.ps1'; Complete-CiGroup '$g'"
    if ($LASTEXITCODE -ne 0) { $failed += $g }
    Write-Host "=== group $g took $([int]$clock.Elapsed.TotalMinutes) min $($clock.Elapsed.Seconds) s"
  }
}
finally {
  if (-not $onCI -and -not $KeepFiles) {
    Remove-Item Bidulgi.log, perf-result.json -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force BugReports, ci-* -ErrorAction SilentlyContinue
    Remove-Item ProjectSettings/Shortcuts.jsonl -ErrorAction SilentlyContinue
  }
}
if ($failed) { Write-Host "FAILED groups: $($failed -join ', ')"; exit 1 }
Write-Host "All requested groups passed: $($groups -join ', ')"
