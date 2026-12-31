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
  [string]$Game = '',     # 'decal': two decals and a GPU particle effect (GFX-14); 'webrunner': check Templates/webrunner instead (bdg new, web build, keys + touch + coins + saved best score); 'pixelhop': Templates/pixelhop (2D sprites and tilemap: the browser picture against the packaged desktop game's)
  [string]$Shot = '',     # webrunner / pixelhop / skin / decal: where to write a picture of the canvas (PNG)
  [switch]$Heavy          # skin: the crowd is 20 characters of 10,000 vertices and 52 joints (made by code) instead of the light one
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

if ($Game -eq 'skin') {
  # Skinning without compute shaders (the web): three characters frozen mid-bend (Animator speed 0) are drawn by the browser and by the packaged PC
  # game: same shapes; then twenty animated characters in the browser must hold the frame rate. Needs the web player and Bin/bdg.exe.
  try {
    $gen = Join-Path $work 'walker.gltf'
    & $python "$PSScriptRoot/gen_skin_gltf.py" $gen | Out-Null
    $heavyGen = Join-Path $work 'walker-heavy.gltf'
    if ($Heavy) { $env:SKIN_COLS = '100'; $env:SKIN_ROWS = '100'; $env:SKIN_JOINTS = '52'; & $python "$PSScriptRoot/gen_skin_gltf.py" $heavyGen | Out-Null; Remove-Item Env:SKIN_COLS, Env:SKIN_ROWS, Env:SKIN_JOINTS }
    function New-SkinProject($name, [string[]]$objects, $model = $gen) {
      $d = Join-Path $work $name
      & $Bdg new $d --template basic3d --name $name | Out-Null
      Copy-Item $model (Join-Path $d 'Assets/walker.gltf')
      $head = @(
        '{"v":1,"defaults":"1.0","scene":"Skin","mode":"3d"}',
        '{"id":"sky","name":"Sky","Sky":{"zenith":[0.2,0.52,0.95,1],"horizon":[0.2,0.52,0.95,1],"ground":[0.2,0.52,0.95,1],"sunSize":0}}',
        '{"id":"sun","name":"Sun","rot":[-40,-25,0],"Light":{"type":"Directional","intensity":3}}')
      [System.IO.File]::WriteAllLines((Join-Path $d 'Scenes/Main.scene'), ($head + $objects), (New-Object System.Text.UTF8Encoding $false))
      return $d
    }
    $pose = New-SkinProject 'SkinPose' (@('{"id":"cam","name":"Main Camera","pos":[0,1,10],"Camera":{"orthographic":true,"orthographicSize":1.5}}') +
      (0..2 | ForEach-Object { '{"id":"w' + $_ + '","name":"w' + $_ + '","pos":[' + (($_ - 1) * 1.6) + ',0,0],"MeshRenderer":{"mesh":"walker.gltf"},"Animator":{"clip":"Sway","speed":0}}' }))
    $crowdObjects = @('{"id":"cam","name":"Main Camera","pos":[3,2,10],"Camera":{"orthographic":true,"orthographicSize":4.6}}')
    foreach ($k in 0..19) { $crowdObjects += '{"id":"c' + $k + '","name":"c' + $k + '","pos":[' + (($k % 5) * 1.3 - 0.6) + ',' + ([math]::Floor($k / 5) * 2.3 - 2.3) + ',0],"MeshRenderer":{"mesh":"walker.gltf"},"Animator":{"clip":"Sway","speed":1}}' }
    $crowd = New-SkinProject 'SkinCrowd' $crowdObjects $(if ($Heavy) { $heavyGen } else { $gen })
    $code = 0
    $poseWeb = if ($Shot) { $Shot } else { Join-Path $work 'skin-web.png' }
    $ch = Start-Process $Chrome -ArgumentList ($gpu + @('--remote-debugging-port=9333', "--user-data-dir=$(Join-Path $work 'chrome')", 'about:blank')) -PassThru
    $started += $ch
    Start-Sleep 3
    $i = 0
    foreach ($proj in @($pose, $crowd)) {
      Invoke-Bdg $proj @('build', '--platform', 'web') | Out-Null
      $srv = Start-Process $Bdg -ArgumentList @('serve', (Join-Path $proj 'Builds/Web-Development'), '--port', ($Port + $i)) -PassThru -WindowStyle Hidden
      $started += $srv
      $ErrorActionPreference = 'Continue'
      $minFps = if ($i -eq 1) { 55 } else { 45 }
      $png = if ($i -eq 0) { $poseWeb } else { Join-Path $work 'skin-crowd.png' }
      $out = (& $python -I "$PSScriptRoot/check.py" --port 9333 --url "http://localhost:$($Port + $i)/index.html" --game skin --shot $png --min-fps $minFps 2>&1 | Out-String).Trim()
      $ErrorActionPreference = 'Stop'
      Write-Host "$(if ($i -eq 0) { 'POSE ' } else { 'CROWD' }) $out"
      if ($out -notmatch 'WEBCHECK SKIN PASS') { $code = 1 }
      $i++
    }
    # the packaged desktop game draws the posed characters with the GPU skinning pass
    Invoke-Bdg $pose @('build') | Out-Null
    $deskPng = Join-Path $work 'skin-desktop.png'
    $env:BDG_SCREENSHOT = $deskPng; $env:BDG_PLAYER_QUIET = '1'
    $exe = Get-ChildItem (Join-Path $pose 'Builds/Windows-Development') -Filter '*.exe' | Select-Object -First 1
    Start-Process $exe.FullName -ArgumentList @('--frames', 120) -PassThru -Wait | Out-Null
    Remove-Item Env:BDG_SCREENSHOT, Env:BDG_PLAYER_QUIET -ErrorAction SilentlyContinue
    if ((Test-Path $deskPng) -and (Test-Path $poseWeb)) {
      $bx = (& $python "$PSScriptRoot/boxes.py" $deskPng $poseWeb --parts 3 --tolerance 8 2>&1 | Out-String).Trim()
      Write-Host "WEBCHECK SKIN SHAPES: $bx"
      if ($bx -match 'FAIL') { $code = 1 }
      $cmp = (& $python "$PSScriptRoot/compare.py" $deskPng $poseWeb --max 2 2>&1 | Out-String).Trim()
      Write-Host "WEBCHECK SKIN PICTURE: $cmp"
      if ($cmp -match 'FAIL') { $code = 1 }
    } else { Write-Host 'WEBCHECK SKIN PICTURE FAIL: a picture is missing'; $code = 1 }
  } finally {
    foreach ($p in $started) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch {} }
  }
  exit $code
}

if ($Game -eq 'decal') { # GFX-14: two decals on a floor and a GPU particle effect, in the real web player
  try {
    $dir = Join-Path $work 'Decal'
    & $Bdg new $dir --template basic3d --name 'Decal' | Out-Null
    New-Item -ItemType Directory (Join-Path $dir 'Assets/Effects') -Force | Out-Null
    $vfx = @(
      '{"vfx":"GpuCheck"}',
      '{"emitter":"Sparks","max":300,"loop":true,"sim":"gpu"}',
      '{"stage":"emitter-update","module":"SpawnRate","rate":80}',
      '{"stage":"particle-spawn","module":"Lifetime","value":2}',
      '{"stage":"particle-spawn","module":"Size","value":0.5}',
      '{"stage":"particle-spawn","module":"Color","value":[1,0.9,0,1]}',
      '{"stage":"render","module":"Sprite","blend":"additive","intensity":4}')
    [System.IO.File]::WriteAllLines((Join-Path $dir 'Assets/Effects/GpuCheck.vfx'), $vfx, (New-Object System.Text.UTF8Encoding $false))
    $vfxCpu = $vfx.Clone(); $vfxCpu[0] = '{"vfx":"CpuCheck"}'; $vfxCpu[1] = '{"emitter":"Sparks","max":300,"loop":true}'; $vfxCpu[5] = '{"stage":"particle-spawn","module":"Color","value":[0,1,1,1]}'
    [System.IO.File]::WriteAllLines((Join-Path $dir 'Assets/Effects/CpuCheck.vfx'), $vfxCpu, (New-Object System.Text.UTF8Encoding $false))
    $scene = @(
      '{"v":1,"defaults":"1.0","scene":"Decal","mode":"3d"}',
      '{"id":"cam","name":"Main Camera","pos":[0,5,0],"rot":[-90,0,0],"Camera":{}}',
      '{"id":"sun","name":"Sun","rot":[-45,-30,0],"Light":{"type":"Directional","intensity":3}}',
      '{"id":"sky","name":"Sky","Sky":{}}',
      '{"id":"ground","name":"Ground","pos":[0,-0.5,0],"scale":[20,1,20],"MeshRenderer":{"mesh":"Plane","material":"bdg:Grid"}}',
      '{"id":"d1","name":"Decal","pos":[0.5,-0.5,0],"rot":[90,0,0],"Decal":{"material":"red","size":[3,3,1]}}',
      '{"id":"d2","name":"Decal 2","pos":[2.5,-0.5,1.5],"rot":[90,0,0],"Decal":{"material":"green","size":[2,2,1],"order":1}}',
      '{"id":"fx","name":"Particles (GPU)","pos":[-3,0,-2],"ParticleSystem":{"effect":"Effects/GpuCheck.vfx"}}',
      '{"id":"fx2","name":"Particles (CPU)","pos":[-3,0,2],"ParticleSystem":{"effect":"Effects/CpuCheck.vfx"}}')
    [System.IO.File]::WriteAllLines((Join-Path $dir 'Scenes/Main.scene'), $scene, (New-Object System.Text.UTF8Encoding $false))
    New-Item -ItemType Directory (Join-Path $dir 'ProjectSettings') -Force | Out-Null
    [System.IO.File]::WriteAllText((Join-Path $dir 'ProjectSettings/Project.json'), '{"description":{"name":"Decal","version":"0.1.0"},"maps":{"gameStartScene":"Scenes/Main.scene"},"display":{"width":1280,"height":720,"startQuality":"High"}}', (New-Object System.Text.UTF8Encoding $false))
    Invoke-Bdg $dir @('build', '--platform', 'web') | Out-Null
    $webPng = if ($Shot) { $Shot } else { Join-Path $work 'decal-web.png' }
    $srv = Start-Process $Bdg -ArgumentList @('serve', (Join-Path $dir 'Builds/Web-Development'), '--port', $Port) -PassThru -WindowStyle Hidden
    $started += $srv
    $ch = Start-Process $Chrome -ArgumentList ($gpu + @('--remote-debugging-port=9333', "--user-data-dir=$(Join-Path $work 'chrome')", 'about:blank')) -PassThru
    $started += $ch
    Start-Sleep 3
    $ErrorActionPreference = 'Continue'
    $out = (& $python -I "$PSScriptRoot/check.py" --port 9333 --url "http://localhost:$Port/index.html" --game decal --shot $webPng 2>&1 | Out-String).Trim()
    $ErrorActionPreference = 'Stop'
    Write-Host $out
    $code = if ($out -match '^WEBCHECK DECAL PASS') { 0 } else { 1 }
  } finally {
    foreach ($p in $started) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch {} }
  }
  exit $code
}

if ($Game -eq 'morph') {
  try {
    $dir = Join-Path $work 'Morph'
    & $Bdg new $dir --template basic3d --name 'Morph' | Out-Null
    Copy-Item (Join-Path $root 'Tests/Morph/morph_static.gltf'), (Join-Path $root 'Tests/Morph/morph_skin.gltf') (Join-Path $dir 'Assets')
    $scene = @(
      '{"v":1,"defaults":"1.0","scene":"Morph","mode":"3d"}',
      '{"id":"sky","name":"Sky","Sky":{"zenith":[0.2,0.52,0.95,1],"horizon":[0.2,0.52,0.95,1],"ground":[0.2,0.52,0.95,1],"sunSize":0}}',
      '{"id":"sun","name":"Sun","rot":[-40,-25,0],"Light":{"type":"Directional","intensity":3}}',
      '{"id":"cam","name":"Main Camera","pos":[2,0.8,10],"Camera":{"orthographic":true,"orthographicSize":2}}',
      '{"id":"stat","name":"stat","pos":[0,0,0],"MeshRenderer":{"mesh":"morph_static.gltf"},"MorphTargets":{"names":["Smile","Wide"],"values":[1,0]}}',
      '{"id":"skin","name":"skin","pos":[3,0,0],"MeshRenderer":{"mesh":"morph_skin.gltf"},"MorphTargets":{"names":["Smile","Wide"],"values":[0,1]}}')
    [System.IO.File]::WriteAllLines((Join-Path $dir 'Scenes/Main.scene'), $scene, (New-Object System.Text.UTF8Encoding $false))
    Invoke-Bdg $dir @('build', '--platform', 'web') | Out-Null
    $webPng = if ($Shot) { $Shot } else { Join-Path $work 'morph-web.png' }
    $srv = Start-Process $Bdg -ArgumentList @('serve', (Join-Path $dir 'Builds/Web-Development'), '--port', $Port) -PassThru -WindowStyle Hidden
    $started += $srv
    $ch = Start-Process $Chrome -ArgumentList ($gpu + @('--remote-debugging-port=9333', "--user-data-dir=$(Join-Path $work 'chrome')", 'about:blank')) -PassThru
    $started += $ch
    Start-Sleep 3
    $ErrorActionPreference = 'Continue'
    $out = (& $python -I "$PSScriptRoot/check.py" --port 9333 --url "http://localhost:$Port/index.html" --game morph --shot $webPng 2>&1 | Out-String).Trim()
    $ErrorActionPreference = 'Stop'
    Write-Host $out
    $code = if ($out -match '^WEBCHECK MORPH PASS') { 0 } else { 1 }
    Invoke-Bdg $dir @('build') | Out-Null
    $deskPng = Join-Path $work 'morph-desktop.png'
    $env:BDG_SCREENSHOT = $deskPng; $env:BDG_PLAYER_QUIET = '1'
    $exe = Get-ChildItem (Join-Path $dir 'Builds/Windows-Development') -Filter '*.exe' | Select-Object -First 1
    $pp = Start-Process $exe.FullName -ArgumentList @('--frames', 120) -PassThru -Wait
    Remove-Item Env:BDG_SCREENSHOT, Env:BDG_PLAYER_QUIET -ErrorAction SilentlyContinue
    if ((Test-Path $deskPng) -and (Test-Path $webPng)) {
      $cmp = (& $python "$PSScriptRoot/compare.py" $deskPng $webPng --max 2 2>&1 | Out-String).Trim()
      Write-Host "WEBCHECK MORPH PICTURE: $cmp"
      if ($cmp -match 'FAIL') { $code = 1 }
      $bx = (& $python "$PSScriptRoot/boxes.py" $deskPng $webPng 2>&1 | Out-String).Trim() # the quads are small on a flat sky: the mean hardly moves, so the boxes are compared too
      Write-Host "WEBCHECK MORPH SHAPES: $bx"
      if ($bx -match 'FAIL') { $code = 1 }
    } else { Write-Host 'WEBCHECK MORPH PICTURE FAIL: a picture is missing'; $code = 1 }
  } finally {
    foreach ($p in $started) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch {} }
  }
  exit $code
}

if ($Game -eq 'pixelhop') {
  try {
    $dir = Join-Path $work 'PixelHop'
    & $Bdg new $dir --template pixelhop --name 'Pixel Hop' | Out-Null
    Invoke-Bdg $dir @('build', '--platform', 'web') | Out-Null
    $webPng = if ($Shot) { $Shot } else { Join-Path $work 'hop-web.png' }
    $srv = Start-Process $Bdg -ArgumentList @('serve', (Join-Path $dir 'Builds/Web-Development'), '--port', $Port) -PassThru -WindowStyle Hidden
    $started += $srv
    $ch = Start-Process $Chrome -ArgumentList ($gpu + @('--remote-debugging-port=9333', "--user-data-dir=$(Join-Path $work 'chrome')", 'about:blank')) -PassThru
    $started += $ch
    Start-Sleep 3
    $ErrorActionPreference = 'Continue'
    $out = (& $python -I "$PSScriptRoot/check.py" --port 9333 --url "http://localhost:$Port/index.html" --game hop --shot $webPng 2>&1 | Out-String).Trim()
    $ErrorActionPreference = 'Stop'
    Write-Host $out
    $code = if ($out -match '^WEBCHECK HOP PASS') { 0 } else { 1 }
    # the packaged desktop game (the same files in the .exe's package): its first moments, drawn on the real GPU
    Invoke-Bdg $dir @('build') | Out-Null
    $deskPng = Join-Path $work 'hop-desktop.png'
    $env:BDG_SCREENSHOT = $deskPng; $env:BDG_PLAYER_QUIET = '1'
    $exe = Get-ChildItem (Join-Path $dir 'Builds/Windows-Development') -Filter '*.exe' | Select-Object -First 1
    $pp = Start-Process $exe.FullName -ArgumentList @('--frames', 120) -PassThru -Wait
    Remove-Item Env:BDG_SCREENSHOT, Env:BDG_PLAYER_QUIET -ErrorAction SilentlyContinue
    if ((Test-Path $deskPng) -and (Test-Path $webPng)) {
      $cmp = (& $python "$PSScriptRoot/compare.py" $deskPng $webPng --max 2 2>&1 | Out-String).Trim()
      Write-Host "WEBCHECK HOP PICTURE: $cmp"
      if ($cmp -match 'FAIL') { $code = 1 }
    } else { Write-Host 'WEBCHECK HOP PICTURE FAIL: a picture is missing'; $code = 1 }
  } finally {
    foreach ($p in $started) { try { Stop-Process -Id $p.Id -Force -ErrorAction Stop } catch {} }
  }
  exit $code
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
