# CI smoke group "core": editor start-up, docking, command bus, crash report, scene files, inspector, graph and Lua editors, UI designer (the first third of the old script).
# Run through tools/ci/run.ps1 (dot-sourced after common.ps1, from the repository root); it adds to $errors.

# 1) Editor screen renders, tokens and font load, UI draws in one call
$log = Invoke-Editor 'Release' @{ BDG_SCREENSHOT = 'ci-editor.png' } 30
if ($log -notmatch 'tokens: \d+ colors') { $errors += 'design tokens not loaded' }
# UI review B5: the tokens keep text at 4.5:1 on its surfaces and input borders at 3:1 (Tests/ThemeContrastTests.cpp)
$contrast = (& build/Release/BidulgiTests.exe 'design tokens' 2>&1) -join "`n"
if ($LASTEXITCODE -ne 0) { $errors += "design token contrast: $contrast" }
if ($log -notmatch 'frame stats: .*ui_draws=1 ') { $errors += 'editor UI is not a single draw call' }
if ($log -notmatch 'frame stats: .*draws3d=[1-9]') { $errors += 'scene view drew nothing in 3D' }
if ($log -match '\[error\]') { $errors += 'errors in editor log' }
# Start-up time (queue 2-3b): shown on the run page; software GL on CI is much slower than a GPU
if ($log -match '(startup: .*)') { Write-Host "::notice::$($Matches[1])" }
if ($log -match '(perf: startup_to_first_frame_ms=\d+[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }

# 2) UI self-test: click, focus, Korean text input, IME composition
$log = Invoke-Editor 'Debug' @{ BDG_SCREEN = 'gallery'; BDG_UI_SELFTEST = '1' } 20
if ($log -notmatch 'clicks\(Apply\)=1') { $errors += 'button click failed' }
if ($log -notmatch 'field\.speed="한글 입력" composing="ㅋ"') { $errors += 'text input / IME self-test failed' }

# 3) 10k rects in one draw call
$log = Invoke-Editor 'Release' @{ BDG_BATCH_STRESS = '1' } 10
if ($log -notmatch 'quads=10000 flushes=1 ui_draws=1 draws3d=0 draws=1 ') { $errors += 'batch stress test failed' }

# 4) Bug report folder is created (no browser in CI)
$log = Invoke-Editor 'Release' @{ BDG_BUG_TEST = '1' } 10
if ($log -notmatch 'bug report: ') { $errors += 'bug report not written' }
$report = Get-ChildItem BugReports -Directory | Sort-Object LastWriteTime | Select-Object -Last 1
if ($report) {
  foreach ($f in Get-ChildItem $report.FullName -File -Exclude *.png) {
    if ((Get-Content $f.FullName -Raw -Encoding utf8) -match [regex]::Escape($env:USERNAME)) { $errors += "user name found in $($f.Name)" }
  }
  $png = Get-Item (Join-Path $report.FullName 'screenshot.png')
  if ($png.Length -gt 500KB) { $errors += "bug report screenshot is $([int]($png.Length / 1KB)) KB (limit 500)" }
}

# 5) Idle editor sleeps (queue 0-13): almost no frames while idle, wakes at once on an event
$env:BDG_IDLE_TEST = '3'
$log = Invoke-Editor 'Release' @{} 0
Remove-Item Env:BDG_IDLE_TEST
# frames drawn for input from someone at the desk do not count (local runs); CI has no mouse moving
if ($log -match 'idle: .*frames=(\d+) .*wake_latency_ms=([\d.]+).* frames_without_input=(\d+)') {
  if ([int]$Matches[3] -gt 6) { $errors += "idle editor kept drawing ($($Matches[3]) frames without input in 3 s)" }
  if ([double]$Matches[2] -gt 50) { $errors += "idle wake-up too slow ($($Matches[2]) ms)" }
} else { $errors += 'idle test line missing' }

# 6) Docking (queue 1-1): splitter drag + tab move, then the saved layout comes back after a restart
$env:BDG_LAYOUT = "$PWD/ci-layout.jsonl"
Remove-Item $env:BDG_LAYOUT -ErrorAction SilentlyContinue
$log = Invoke-Editor 'Release' @{ BDG_DOCK_TEST = '1' } 10
if ($log -notmatch 'dock test: hierarchy_w ([\d.]+) -> ([\d.]+)  console_leaf_tabs=1') { $errors += 'dock test line missing or tab not moved' }
elseif ([math]::Abs(([double]$Matches[2] - [double]$Matches[1]) - 100) -gt 1) { $errors += "splitter drag moved $([double]$Matches[2] - [double]$Matches[1]) instead of 100" }
$final1 = if ($log -match 'dock final: (.*)') { $Matches[1].Trim() } else { '' }
$log = Invoke-Editor 'Release' @{} 5
$final2 = if ($log -match 'dock final: (.*)') { $Matches[1].Trim() } else { '' }
if ($log -notmatch 'dock: layout loaded' -or $final1 -ne $final2 -or -not $final1) { $errors += "dock layout not restored ('$final1' vs '$final2')" }
Remove-Item Env:BDG_LAYOUT

# 7) Command bus (queue 1-3): Inspector edit -> Ctrl+Z -> Ctrl+Y, selection; the saved log replays to the same scene
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_CMD_TEST = '1'; BDG_CMD_LOG = "$PWD/ci-commands.jsonl"; BDG_SCENE_DUMP = "$PWD/ci-scene1.jsonl" } 18
if ($log -notmatch 'cmd test: edit=\[3,4,5\] undo=\[0,1,0\] redo=\[3,4,5\] maxHealth=100 undo_depth=1 selected=g9 light_card=1') { $errors += 'command bus test failed' }
if ($log -notmatch 'history: Player: Transform.position = \[3,4,5\] \| Player: Health.maxHealth = 250 \(undone\)') { $errors += 'history panel jump failed' }
$env:BDG_SCENE_DUMP = "$PWD/ci-scene2.jsonl"
Start-Process build/Release/BidulgiEditor.exe -ArgumentList '--frames', '3', '--replay', "$PWD/ci-commands.jsonl" -WorkingDirectory $PWD -Wait
Remove-Item Env:BDG_SCENE_DUMP
if ((Get-Content Bidulgi.log -Raw -Encoding utf8) -notmatch 'replay: \d+ commands') { $errors += 'replay did not run' }
if ((Get-Content ci-scene1.jsonl -Raw) -ne (Get-Content ci-scene2.jsonl -Raw)) { $errors += 'replayed command log gives a different scene' }
Remove-Item Env:BDG_LAYOUT

# 8) Crash report (queue 1-4b): a deliberate crash writes a minidump; the next start offers to report it
$env:BDG_CRASH_TEST = '1'
$p = Start-Process build/Release/BidulgiEditor.exe -ArgumentList '--frames', '10' -WorkingDirectory $PWD -PassThru -Wait
Remove-Item Env:BDG_CRASH_TEST
$crash = Get-ChildItem BugReports -Directory -Filter 'crash-*' -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
if (-not $crash -or -not (Test-Path "$($crash.FullName)/crash.dmp") -or -not (Test-Path BugReports/pending-crash.txt)) { $errors += "crash report not written (exit $($p.ExitCode))" }
$log = Invoke-Editor 'Release' @{} 5
if ($log -notmatch 'crash: the previous session crashed' -or $log -notmatch 'crash: report button shown') { $errors += 'crash not offered on the next start' }

# 9) Fault injection (queue 1-4c): a crashing panel and a failed check; the editor survives and autosaves
$log = Invoke-Editor 'Release' @{ BDG_FAULT_TEST = '1' } 10
if ($log -notmatch 'fault test: guard_failures=1 check_failures=1 frames=10 survived=1' -or $log -notmatch 'autosave: ') { $errors += 'fault injection test failed' }

# 10) Shortcuts (queue 1-5): first-run banner -> Unity keys; Unreal preset -> other keys for the same actions
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$env:BDG_SHORTCUTS = "$PWD/ci-shortcuts.jsonl"
Remove-Item $env:BDG_SHORTCUTS -ErrorAction SilentlyContinue
$log = Invoke-Editor 'Release' @{ BDG_SHORTCUT_TEST = '1' } 14
if ($log -notmatch 'shortcut test: banner_shown=1 unity_play=1 unreal_play=0 objects=10 preset=unreal conflicts=0 saved=1') { $errors += 'shortcut test failed' }
$log = Invoke-Editor 'Release' @{} 3
if ($log -notmatch 'shortcuts: preset unreal loaded') { $errors += 'shortcut preset not kept' }
Remove-Item Env:BDG_SHORTCUTS, Env:BDG_LAYOUT

# 11) Accessibility (queue 1-6): a UI Automation client reads the focused button; Ctrl+F6 moves to the next panel
#     (its first control: the Hierarchy's "+" button, UI review B1)
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_A11Y_TEST = '1' } 8
if ($log -notmatch 'a11y test: focused_name=컴포넌트 추가 control=Button children=(\d+) next_panel=h\.create') { $errors += 'accessibility test failed' }
elseif ([int]$Matches[1] -lt 10) { $errors += "accessibility tree too small ($($Matches[1]) elements)" }
Remove-Item Env:BDG_LAYOUT

# 12) Scene model (queue 2-1): drag Weapon onto "Main" in the Hierarchy; it keeps its world position
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_DRAG_TEST = '1' } 6
if ($log -notmatch 'drag test: weapon_parent="" world_kept=1 undo_depth=1') { $errors += 'hierarchy drag (keep world) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 13) Scene files (queue 2-2): Ctrl+S saves; opening that file and saving again gives the same bytes
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$env:BDG_SCENE_FILE = "$PWD/ci-test.scene"
Remove-Item $env:BDG_SCENE_FILE -ErrorAction SilentlyContinue
$log = Invoke-Editor 'Release' @{ BDG_SAVE_TEST = '1' } 5
if ($log -notmatch 'scene: saved .* \(9 objects\)') { $errors += 'Ctrl+S did not save the scene' }
Copy-Item ci-test.scene ci-test-first.scene
$log = Invoke-Editor 'Release' @{ BDG_SAVE_TEST = '1' } 5
if ($log -notmatch 'scene: opened') { $errors += 'saved scene did not open' }
if ((Get-FileHash ci-test.scene).Hash -ne (Get-FileHash ci-test-first.scene).Hash) { $errors += 'save -> open -> save changed the file' }
Remove-Item Env:BDG_SCENE_FILE, Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 14) Asset database (queue 2-3): .meta files, a move in the editor and one outside it keep GUIDs and references
$assets = "$PWD/ci-assets"
Remove-Item -Recurse -Force $assets -ErrorAction SilentlyContinue
New-Item -ItemType Directory $assets | Out-Null
foreach ($n in 'Knight', 'Sword', 'Crystal', 'Plane') { Set-Content "$assets/$n.glb" "glb-$n" -NoNewline }
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_ASSETS = $assets; BDG_ASSET_TEST = '1' } 120
if ($log -notmatch 'asset test: knight_guid_kept=1 player_mesh="Characters/Knight.glb" weapon_mesh="Weapons/Sword.glb" watcher=1 orphans=0 assets=4') { $errors += 'asset database test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 15) Inspector (queue 2-4): Range slider drag + undo, F2 rename, Button as a command + undo, ShowIf
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_INSPECTOR_TEST = '1' } 20
if ($log -notmatch 'inspector test: slider=25 undo_steps=1 after_undo=5 name=Hero revive=100 revive_undo=10 range_hidden=1 range_shown=1') { $errors += 'inspector test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 16) Multi-object editing (queue 2-4b): common components, "—" for differing values, one undo step for all,
#     copy -> paste as new component, preset save and apply; the Inspector scrolls with the wheel
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_MULTI_TEST = '1'; BDG_PRESETS = "$PWD/ci-presets" } 24
if ($log -notmatch 'multi test: common=Transform,MeshRenderer mixed=1 same=1 shared="M_Shared","M_Shared" undo_steps=1 restored="M_Gold","M_Knight" pasted=321 preset=321') { $errors += 'multi-object editing test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# UI review B1: Hierarchy "+" -> Cube, row right-click -> child Point Light (menu shows the keys), "+ Add
# Component" -> type "rigid" -> Enter, empty-space right-click -> UI Text under a new Canvas, Ctrl+Shift+N, undo
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_CREATE_TEST = '1' } 40
if ($log -notmatch 'create test: plus=1 child=1 hints=1 addcomp=1 ui=1 shortcut=1 undo=1') { $errors += 'create objects / Add Component test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# UI review B12 (U12): engine terms stay English with the Korean name as the tooltip's first line (real hover,
# design-system/project/editor.ko.json); no button mixes Korean with non-term English; Add Component finds "강체"
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_LANG_TEST = '1' } 30
if ($log -notmatch 'lang test: names=1 tooltip=1 card=1 mixed=1 search=1') { $errors += 'language rule test (U12) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# UI review B6: widget states with the real mouse and keys: hover / pressed fills, a greyed button (no click, not in
# the Tab order, says why), the focus ring on a field, toggles and ranges without the accent, Save not primary when clean
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_STATES_TEST = '1' } 40
if ($log -notmatch 'states test: hover=1 press=1 disabled=1 ring=1 tab=1 toggle=1 slider=1 save=1') { $errors += 'widget states test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# UI review B7 + B15: the component card's ⋯ menu with real clicks (copy, paste, undo, header right-click, defaults,
# remove), FOV / UI Element names, #RRGGBB colours, a UI element's fields by kind and no 3D Transform card
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_COMPMENU_TEST = '1' } 50
if ($log -notmatch 'compmenu test: menu=1 copy=1 paste=1 undo=1 right=1 reset=1 removed=1 names=1 hex=1 uikind=1 uinot3d=1') { $errors += 'component menu / Inspector cleanup test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# Queue 5-2: the graph editor with real clicks: new graph from the file menu, right-click + search adds nodes, wires
# dragged between pins, a typed input, undo / redo (command bus), box select, move, wheel zoom, a bad node shown red,
# Save, then Play runs the file on a GraphBehaviour (Health goes down) and Stop brings it back; then wire lanes (two wires in
# one gap have different x), hover highlights, operator nodes: the bool-only list from an empty Branch.cond, search by
# symbol (>=), a `>` node feeding the Branch in Play
$gr = Join-Path $env:RUNNER_TEMP 'bdg-graph'
Remove-Item -Recurse -Force $gr -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$gr/Assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_GRAPH_TEST = '1'; BDG_ASSETS = "$gr/Assets" } 200
if ($log -notmatch 'graph test: open=1 add=1 wire=1 edit=1 undo=1 select=1 move=1 zoom=1 bad=1 save=1 play=1 lanes=1 hover=1 bool=1 symbol=1 gt=1') { $errors += 'graph editor test (5-2) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# Queue 5-3: Lua (Luau) scripts: a LuaBehaviour moves its object in Play, the file is edited while playing and the
# instance reloads keeping its state; stopping Play restores the object. (Sandbox, time / memory limits and the
# easy API are in the unit tests: BidulgiTests 'lua'.) 5-3b: the Lua and C# API names must match.
$lu = Join-Path $env:RUNNER_TEMP 'bdg-lua'
Remove-Item -Recurse -Force $lu -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$lu/Assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_LUA_TEST = '1'; BDG_ASSETS = "$lu/Assets" } 130
if ($log -notmatch 'lua test: moves=1 reload=1 state=1 restored=1 errors=0') { $errors += 'lua script test (5-3) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
$names = (& python tools/check_api_names.py 2>&1) -join "`n"
if ($LASTEXITCODE -ne 0) { $errors += "Lua / C# API names differ: $names" }
