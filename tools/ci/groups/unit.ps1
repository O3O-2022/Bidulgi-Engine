# CI smoke group "unit": the unit tests, the graph speed record and the design parity check (tokens + layout vs the design-system previews).
# Run through tools/ci/run.ps1 (dot-sourced after common.ps1, from the repository root); it adds to $errors.

# unit tests (the whole BidulgiTests list)
& build/Release/BidulgiTests.exe
if ($LASTEXITCODE -ne 0) { $errors += 'unit tests failed' }

# Graph speed (GX-P): the compiled graph runner against the old one (Tests/GraphPerfTests.cpp); generous limits, the numbers are the record
$out = (& build/Release/BidulgiTests.exe 'GX-P' 2>&1) -join "`n"
$ok = $LASTEXITCODE -eq 0
if ($out -match '(graph speed [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
if ($out -match '(graph runner comparison[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
if (-not $ok) { Write-Host $out; $errors += 'graph speed test failed' }

# Design parity (queue 0-10, tools/ui_compare/compare.py): tokens.json == the values the engine loaded, and the layout boxes of
# eight parts (Panel, Tabs, Button, Field, ListRow, Badge, Node, Cover) match the design-system previews within 1 px
# (the browser is headless Edge, no new dependency). A token or a box that is off fails the group.
python tools/ui_compare/compare.py --exe (Resolve-Path build/Release/BidulgiEditor.exe).Path # absolute: a relative exe path is not found from compare.py's subprocess on every PC
if ($LASTEXITCODE -ne 0) { $errors += 'design parity check failed (tokens or layout differ from the design-system previews)' }
