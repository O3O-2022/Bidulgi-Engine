# Builds the web player with Emscripten (docs: Docs/architecture/web-export.md).
#   tools/web/build.ps1 [-Target bidulgi_web] [-Build build-web] [-Generator "NMake Makefiles"] [-Jobs 8]
# Needs the Emscripten SDK (EMSDK variable, or C:\GameProjects\emsdk) and, for the NMake generator, Visual Studio's build tools. A missing
# SDK is reported with how to get it; nothing is downloaded here (CMake's FetchContent fetches SDL3 as the desktop build does).
param(
  [string]$Target = 'bidulgi_web',
  [string]$Build = 'build-web',
  [string]$Generator = 'NMake Makefiles',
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
$cmake = if ($env:CMAKE_EXE) { $env:CMAKE_EXE } else { 'cmake' }
$bd = Join-Path $root $Build
if (-not (Test-Path "$bd/CMakeCache.txt")) {
  & "$sdk\upstream\emscripten\emcmake.exe" $cmake -S "$root/Web" -B $bd -G $Generator -DCMAKE_BUILD_TYPE=Release
  if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
& $cmake --build $bd --target $Target -j $Jobs
exit $LASTEXITCODE
