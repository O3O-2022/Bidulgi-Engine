# Shared by every CI smoke group (tools/ci/groups/*.ps1); dot-sourced by tools/ci/run.ps1 from the repository root.
# Do not run on its own.
function Invoke-Editor([string]$cfg, [hashtable]$envs, [int]$frames) {
  # an empty settings folder per run: a key or volume saved by a game on this PC (or by an earlier check) must not count here
  $ownSettings = if (-not $env:BDG_SETTINGS_DIR -and -not $envs.ContainsKey('BDG_SETTINGS_DIR')) { Join-Path ([IO.Path]::GetTempPath()) "bdg-ci-settings-$PID" }
  if ($ownSettings) { Remove-Item -Recurse -Force $ownSettings -ErrorAction SilentlyContinue; $env:BDG_SETTINGS_DIR = $ownSettings }
  foreach ($k in $envs.Keys) { Set-Item "Env:$k" $envs[$k] }
  $p = Start-Process "build/$cfg/BidulgiEditor.exe" -ArgumentList '--frames', $frames -WorkingDirectory $PWD -PassThru
  $null = $p.Handle # keeps ExitCode readable
  # not -Wait: that also waits for child processes, and the C# build server a project build starts lives 15 min
  if (-not $p.WaitForExit(600000)) { $p.Kill(); Write-Host "editor stopped after 10 min ($($envs.Keys -join ','))" }
  foreach ($k in $envs.Keys) { Remove-Item "Env:$k" -ErrorAction SilentlyContinue }
  if ($ownSettings) { Remove-Item Env:BDG_SETTINGS_DIR; Remove-Item -Recurse -Force $ownSettings -ErrorAction SilentlyContinue }
  $log = Get-Content $(if ($env:BDG_LOG) { $env:BDG_LOG } else { 'Bidulgi.log' }) -Raw -Encoding utf8 # BDG_LOG: when groups run side by side here
  Write-Host "----- $cfg $($envs.Keys -join ',') (exit $($p.ExitCode))"; Write-Host $log
  if ($p.ExitCode -ne 0) { throw "editor exited with $($p.ExitCode)" }
  return $log
}
$errors = @()
# UI scales the checks repeat at: a wide window (1920 units) and a narrow one (768 units) on CI's 1280x720 drawable
$wideScale = '0.6667'; $narrowScale = '1.6667'

# Ends a group: prints every failure as an annotation and fails the run, or says it passed.
function Complete-CiGroup([string]$name) {
  if ($errors) { $errors | ForEach-Object { Write-Host "::error::$_" }; Write-Host "Group '$name' FAILED ($($errors.Count) problem(s))."; exit 1 }
  Write-Host "Group '$name': all smoke tests passed."
}
