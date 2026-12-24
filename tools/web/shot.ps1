# Headless Chrome screenshot of a running web build + its console (docs: Docs/architecture/web-export.md).
# Start the page first: tools/web/serve.ps1 (another terminal), then
#   tools/web/shot.ps1 [-Name web-b] [-Url http://localhost:8000/bidulgi_web.html] [-Budget 8000] [-Size 1000,640]
param([string]$Name = 'web', [string]$Url = 'http://localhost:8000/bidulgi_web.html', [int]$Budget = 8000, [string]$Size = '1000,640')
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$chrome = 'C:\Program Files\Google\Chrome\Application\chrome.exe'
New-Item -ItemType Directory -Force "$root\shots\web" | Out-Null
$png = "$root\shots\web\$Name.png"
$err = Join-Path $env:TEMP "bdg-chrome-$Name.txt"
Start-Process $chrome -ArgumentList '--headless=new', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist',
  "--window-size=$Size", "--virtual-time-budget=$Budget", '--enable-logging=stderr', '--v=0', "--user-data-dir=$env:TEMP\bdg-chrome-prof-$Name",
  "--screenshot=$png", $Url -Wait -RedirectStandardError $err
Get-Content $err | Where-Object { $_ -match 'CONSOLE' -and $_ -notmatch 'GPU stall' } | Select-Object -First 15
if (Test-Path $png) { Write-Host "screenshot: $png ($((Get-Item $png).Length) bytes)" }
