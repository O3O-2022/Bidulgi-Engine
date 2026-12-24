# A local test server for the web build: tools/web/serve.ps1 [-Dir build-web] [-Port 8000]; open http://localhost:8000/bidulgi_web.html
param([string]$Dir = 'build-web', [int]$Port = 8000)
$root = (Resolve-Path "$PSScriptRoot/../..").Path
python -m http.server $Port --directory (Join-Path $root $Dir)
