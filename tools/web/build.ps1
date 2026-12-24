# Builds the web player with Emscripten (docs: Docs/architecture/web-export.md).
#   tools/web/build.ps1 -Source . -Target bidulgi_player -Build build-web-player    (the web player `bdg build --platform web` copies)
#   tools/web/build.ps1 [-Target bidulgi_web] [-Build build-web] [-Generator Ninja] [-Jobs 8]
# Needs the Emscripten SDK (EMSDK variable, or C:\GameProjects\emsdk) and, for the NMake generator, Visual Studio's build tools. A missing
# SDK is reported with how to get it; nothing is downloaded here (CMake's FetchContent fetches SDL3 as the desktop build does).
param(
  [string]$Target = 'bidulgi_web',
  [string]$Build = 'build-web',
  [string]$Source = 'Web',   # 'Web' = the small demo project; '.' = the engine's own CMakeLists (target bidulgi_player)
  [string]$KeepGoing = '',   # e.g. '-k 0' to list every failing file
  [string]$Pak = "",         # a game.bpak to embed (engine build)
  [string]$Generator = 'Ninja',
  [int]$Jobs = 8
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$sdk = $env:EMSDK
if (-not $sdk -and (Test-Path 'C:\GameProjects\emsdk')) { $sdk = 'C:\GameProjects\emsdk' }
if (-not $sdk -or -not (Test-Path "$sdk\upstream\emscripten\emcc.py")) {
  Write-Host "Emscripten SDK not found. Get it: git clone https://github.com/emscripten-core/emsdk, then 'emsdk install latest' and 'emsdk activate latest' (tested: 7.0.5), and set EMSDK to its folder."
  exit 2
}
$env:EMSDK_QUIET = '1'
cmd /c "call `"$sdk\emsdk_env.bat`" >nul 2>&1 && set" | ForEach-Object { if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }
if ($Generator -like 'NMake*') {
  $vc = Get-ChildItem 'C:\Program Files\Microsoft Visual Studio' -Recurse -Filter vcvars64.bat -ErrorAction SilentlyContinue | Select-Object -First 1
  if (-not $vc) { Write-Host 'Visual Studio build tools (nmake) not found; install them or pass -Generator Ninja.'; exit 2 }
  cmd /c "call `"$($vc.FullName)`" >nul 2>&1 && set" | ForEach-Object { if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] } }
}
$ninja = $null
if ($Generator -eq 'Ninja') { # CMAKE_MAKE_PROGRAM: NINJA_EXE, then PATH, then the pip install (pip install ninja)
  $ninja = if ($env:NINJA_EXE) { $env:NINJA_EXE } elseif (Get-Command ninja -ErrorAction SilentlyContinue) { (Get-Command ninja).Source } else { "$env:LOCALAPPDATA\Programs\Python\Python312\Scripts\ninja.exe" }
  if (-not (Test-Path $ninja)) { Write-Host 'ninja not found: pip install ninja, or set NINJA_EXE.'; exit 2 }
}
$cmake = if ($env:CMAKE_EXE) { $env:CMAKE_EXE } else { 'cmake' }
$bd = Join-Path $root "$Build"
if ((-not (Test-Path "$bd/CMakeCache.txt")) -or $Pak) {
  & "$sdk\upstream\emscripten\emcmake.exe" $cmake -S "$root/$Source" -B $bd -G $Generator -DCMAKE_BUILD_TYPE=Release $(if ($ninja) { "-DCMAKE_MAKE_PROGRAM=$ninja" }) $(if ($Pak) { "-DBDG_WEB_PAK=$Pak" })
  if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
$extra = @(); if ($KeepGoing) { $extra = @('--') + ($KeepGoing -split ' ') }
& $cmake --build $bd --target $Target -j $Jobs @extra
$code = $LASTEXITCODE
# The finished player (no game inside) goes next to bdg.exe, where `bdg build --platform web` looks: Bin/WebPlayer and, when the
# desktop build exists, build/Release/WebPlayer. One build folder, one copy step.
$files = 'bidulgi_player.html', 'bidulgi_player.js', 'bidulgi_player.wasm', 'bidulgi_player.data'
if ($code -eq 0 -and $Target -eq 'bidulgi_player' -and -not $Pak -and -not ($files | Where-Object { -not (Test-Path "$bd/$_") })) {
  foreach ($dest in "$root/Bin/WebPlayer", "$root/build/Release/WebPlayer") {
    if ($dest -like '*build/Release*' -and -not (Test-Path "$root/build/Release")) { continue }
    New-Item -ItemType Directory -Force $dest | Out-Null
    foreach ($f in $files) { Copy-Item "$bd/$f" "$dest/$f" -Force }
    Write-Host "web player installed: $dest"
  }
}
exit $code
