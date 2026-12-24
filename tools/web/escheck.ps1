# Compiles every translated shader in a browser: BDG_DUMP_ES=<dir> bdg shot ... first (the desktop run writes <name>.vs/.fs.es.glsl), then
#   tools/web/escheck.ps1 -Dir C:\path\to\dump       (prints each failing shader with its error line)
param([string]$Dir, [int]$Port = 8799)
$files = Get-ChildItem $Dir -Filter '*.es.glsl' | ForEach-Object Name
$files | Set-Content "$Dir\list.txt"
Copy-Item "$PSScriptRoot\escheck.html" "$Dir\index.html" -Force
# serve $Dir first: python -m http.server 8799 --directory $Dir  (a started-from-script server is unreliable on this setup)
$err = Join-Path $env:TEMP 'bdg-escheck.txt'
Start-Process 'C:\Program Files\Google\Chrome\Application\chrome.exe' -ArgumentList '--headless=new', '--use-angle=swiftshader', '--enable-unsafe-swiftshader',
  '--virtual-time-budget=15000', '--enable-logging=stderr', '--v=0', "--user-data-dir=$env:TEMP\bdg-escheck-prof", "http://[::1]:$Port/index.html" -Wait -RedirectStandardError $err
(Get-Content $err -Raw) -split "`n" | Where-Object { $_ -match 'CONSOLE' } | Out-Null
$text = Get-Content $err -Raw
if ($text -match 'CONSOLE:\d+\] "(?s)(.*?)", source') { $Matches[1] -replace '\\n', "`n" } else { 'no result (see ' + $err + ')' }

