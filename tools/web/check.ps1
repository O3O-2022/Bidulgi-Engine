# Browser checks for the web export. Prints one result line (WEBCHECK PASS|FAIL ...); exit code 0 = everything passed.
#   tools/web/check.ps1 [-Chrome <chrome.exe>] [-Bdg <bdg.exe>] [-Port 8793]
# Builds two small check games with `bdg build --platform web` (3D: keys, mouse, touch, focus loss, sound, saves;
# 2D: Box2D bodies compared with the desktop picture), serves them with `bdg serve`, and drives Chrome through the
# DevTools protocol (tools/web/check.py). Chrome runs on the real GPU (the default headless mode would pick the
# software renderer WARP, ~15 fps). Needs: the web player next to bdg.exe (tools/web/build.ps1 -Source . -Target
# bidulgi_player installs it), Chrome, Python. Nothing is downloaded. Everything it starts, it stops again.
param(
  [string]$Chrome = 'C:\Program Files\Google\Chrome\Application\chrome.exe',
  [string]$Bdg = '',
  [int]$Port = 8793,
  [double]$Max2dDiff = 5.0,
  [string]$Game = '',     # 'webrunner': check Templates/webrunner instead (bdg new, web build, keys + touch + coins + saved best score)
  [string]$Shot = ''      # webrunner: where to write a picture of the canvas (PNG)
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
if (-not $Bdg) { $Bdg = Join-Path $root 'Bin/bdg.exe' }
if (-not (Test-Path $Bdg)) { Write-Host "WEBCHECK FAIL: $Bdg not found (build the engine first)"; exit 2 }
if (-not (Test-Path $Chrome)) { Write-Host "WEBCHECK FAIL: Chrome not found at $Chrome (-Chrome <chrome.exe>)"; exit 2 }
$python = (Get-Command python -ErrorAction SilentlyContinue).Source
if (-not $python) { Write-Host 'WEBCHECK FAIL: python not found'; exit 2 }

$work = Join-Path $env:TEMP 'bdg-webcheck'
if (Test-Path $work) { Remove-Item $work -Recurse -Force }
New-Item -ItemType Directory $work | Out-Null
$started = @()
$gpu = @('--headless=new', '--window-size=1280,720', '--use-angle=gl', '--use-gl=angle', '--ignore-gpu-blocklist', '--disable-gpu-sandbox', '--in-process-gpu')

function New-CheckProject($name, $kind) {
  $dir = Join-Path $work $name
  & $Bdg new $dir --template basic3d --name $name | Out-Null
  Remove-Item (Join-Path $dir 'Scenes/*') -Force
  Copy-Item "$PSScriptRoot/check/$kind/*" $dir -Recurse -Force
  return $dir
}
function Invoke-Bdg($dir, [string[]]$arguments) {
  Push-Location $dir
  try { $out = & $Bdg @arguments 2>&1 | Out-String } finally { Pop-Location }
  if ($LASTEXITCODE -ne 0) { throw "bdg $($arguments -join ' ') failed in ${dir}:`n$out" }
  return $out
}

if ($Game -eq 'webrunner') {
  try {
    $dir = Join-Path $work 'WebRunner'
    & $Bdg new $dir --template webrunner --name 'Web Runner' | Out-Null
    Invoke-Bdg $dir @('build', '--platform', 'web') | Out-Null
    $srv = Start-Process $Bdg -ArgumentList @('serve', (Join-Path $dir 'Builds/Web-Development'), '--port', $Port) -PassThru -WindowStyle Hidden
    $started += $srv
    $ch = Start-Process $Chrome -ArgumentList ($gpu + @('--remote-debugging-port=9333', "--user-data-dir=$(Join-Path $work 'chrome')", 'about:blank')) -PassThru
    $started += $ch
    Start-Sleep 3
    $ErrorActionPreference = 'Continue'
    $shotArgs = @(); if ($Shot) { $shotArgs = @('--shot', $Shot) }
    $out = (& $python -I "$PSScriptRoot/check.py" --port 9333 --url "http://localhost:$Port/index.html" --game runner @shotArgs 2>&1 | Out-String).Trim()
    $ErrorActionPreference = 'Stop'
    Write-Host $out
    $code = if ($out -match '^WEBCHECK RUNNER PASS') { 0 } else { 1 }
  } finally {
    foreach ($p in $started) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch {} }
  }
  exit $code
}

try {
  # ---- 3D: input, sound, saves ----
  $p3 = New-CheckProject 'Check3D' '3d'
  New-Item -ItemType Directory (Join-Path $p3 'Assets/Sounds') -Force | Out-Null
  & $python -c "import wave,math,struct,sys; w=wave.open(sys.argv[1],'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(22050); w.writeframes(b''.join(struct.pack('<h',int(12000*math.sin(2*math.pi*440*i/22050))) for i in range(22050))); w.close()" (Join-Path $p3 'Assets/Sounds/beep.wav')
  Invoke-Bdg $p3 @('build', '--platform', 'web') | Out-Null
  $srv = Start-Process $Bdg -ArgumentList @('serve', (Join-Path $p3 'Builds/Web-Development'), '--port', $Port) -PassThru -WindowStyle Hidden
  $started += $srv
  $prof = Join-Path $work 'chrome3d'
  $ch = Start-Process $Chrome -ArgumentList ($gpu + @("--remote-debugging-port=9333", "--user-data-dir=$prof", 'about:blank')) -PassThru
  $started += $ch
  Start-Sleep 3
  $ErrorActionPreference = 'Continue' # python's stderr (a traceback) must come back as text, not abort the script
  $line3 = (& $python -I "$PSScriptRoot/check.py" --port 9333 --url "http://localhost:$Port/index.html" 2>&1 | Out-String).Trim()
  $ErrorActionPreference = 'Stop'
  Stop-Process -Id $ch.Id -Force; Stop-Process -Id $srv.Id -Force
  $started = @()

  # ---- 2D: Box2D bodies, compared with the desktop picture ----
  $p2 = New-CheckProject 'Check2D' '2d'
  Invoke-Bdg $p2 @('build', '--platform', 'web') | Out-Null
  Invoke-Bdg $p2 @('build') | Out-Null
  $exe = (Get-ChildItem (Join-Path $p2 'Builds/Windows-Development') -Filter *.exe | Select-Object -First 1).FullName
  $deskPng = Join-Path $work 'desk2d.png'
  $env:BDG_SCREENSHOT = $deskPng
  & $exe --frames 600 2>&1 | Out-Null
  if (-not (Test-Path $deskPng)) { throw 'the desktop picture was not written (BDG_SCREENSHOT)' }
  Remove-Item Env:BDG_SCREENSHOT
  $recvDir = Join-Path $work 'recv'
  New-Item -ItemType Directory $recvDir | Out-Null
  $recv = Start-Process $python -ArgumentList @('-I', "$PSScriptRoot/recv.py", '8794', $recvDir) -PassThru -WindowStyle Hidden
  $started += $recv
  $srv = Start-Process $Bdg -ArgumentList @('serve', (Join-Path $p2 'Builds/Web-Development'), '--port', $Port) -PassThru -WindowStyle Hidden
  $started += $srv
  $ch = Start-Process $Chrome -ArgumentList ($gpu + @("--user-data-dir=$(Join-Path $work 'chrome2d')", "http://localhost:$Port/index.html?autostart&shot=http://localhost:8794/web2d.png&at=9000")) -PassThru
  $started += $ch
  $webPng = Join-Path $recvDir 'web2d.png'
  for ($i = 0; $i -lt 60 -and -not (Test-Path $webPng); $i++) { Start-Sleep 1 }
  $diff = $null
  if (Test-Path $webPng) {
    $cmp = (& $python -I "$PSScriptRoot/compare.py" $deskPng $webPng 2>&1 | Out-String)
    if ($cmp -match 'mean difference ([\d.]+) %') { $diff = [double]$Matches[1] }
  }
  $ok2d = ($null -ne $diff) -and ($diff -lt $Max2dDiff)
  $two = if ($null -eq $diff) { '2d=no-picture' } else { "2d_diff=$diff%" }
} catch {
  Write-Host "WEBCHECK FAIL: $($_.Exception.Message)"
  Write-Host $line3
  exit 1
} finally {
  foreach ($p in $started) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch {} }
}

$pass = ($line3 -match '^WEBCHECK PASS') -and $ok2d
if ($pass) { Write-Host ($line3 -replace '^WEBCHECK PASS', 'WEBCHECK PASS' ) "$two (limit $Max2dDiff%)" }
else {
  Write-Host $line3
  Write-Host "WEBCHECK FAIL: $(if ($line3 -notmatch '^WEBCHECK PASS') { '3d ' })$(if (-not $ok2d) { '2d ' })$two"
}
exit $(if ($pass) { 0 } else { 1 })
