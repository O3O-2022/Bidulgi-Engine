# CI smoke group "game": packages, prefabs, animation, sequencer, native modules, multiplayer basics, saves, then lighting and image regression.
# Run through tools/ci/run.ps1 (dot-sourced after common.ps1, from the repository root); it adds to $errors.
# 4-6b async waits: game time (paused = no progress), cancelled on delete / disable / self-destroy, back on the game thread;
# WaitForEvent, RunOnWorker + Jobs.ParallelFor, a job after another (4-6c)
$env:BDG_SCRIPT_ASSEMBLIES = "$PWD/build/Release/Managed/Bidulgi.Samples.dll" # the engine's sample behaviours, for the C# parts below (removed before the hub check)
$log = Invoke-Editor 'Release' @{ BDG_AWAIT_TEST = '1' } 70
if ($log -notmatch 'await test: pause=1 deleted=1 disabled=1 timed=1 self=1 jobs=1 errors=0') { $errors += 'C# await test failed' }
# 4-6b / 4-6c in Play: a Lua wait, a graph Game.Wait node and a C++ BTask wait 0.25 s of game time (paused: no
# progress), then WaitForEvent("Go"); destroying an object cancels its waits in all three; RunOnWorker + ParallelFor;
# a worker's scene edit is refused (the one error line is that refusal); Stop ends every wait
foreach ($tkScale in '1', $narrowScale) {
  $tk = Join-Path $env:RUNNER_TEMP 'bdg-tasks'
  Remove-Item -Recurse -Force $tk -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$tk/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_TASKS_TEST = '1'; BDG_ASSETS = "$tk/Assets"; BDG_UI_SCALE = $tkScale } 140
  if ($log -notmatch 'tasks test: lua=1 graph=1 cpp=1 paused=1 cancel=1 event=1 worker=1 threadcheck=1 stopped=1 errors=0') { $errors += "waiting / jobs test failed (scale $tkScale)" }
  if ($log -match '(tasks test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
}
# 4-6c shuffle mode: the same run with ParallelFor and the job queue in a seeded random order
$env:BDG_JOBS_SHUFFLE = '12345'
$log = Invoke-Editor 'Release' @{ BDG_TASKS_TEST = '1'; BDG_ASSETS = "$tk/Assets" } 140
Remove-Item Env:BDG_JOBS_SHUFFLE
if ($log -notmatch 'tasks test: lua=1 graph=1 cpp=1 paused=1 cancel=1 event=1 worker=1 threadcheck=1 stopped=1 errors=0') { $errors += 'waiting / jobs test failed (shuffle mode)' }
# AI-1 navigation: a baked mesh in the Scene view; a door closes and the Lua agent goes round, no way = OnNavFailed,
# opened = straight back; a physics character and a graph follower walk; a C# NavProbe arrives
$nv = Join-Path $env:RUNNER_TEMP 'bdg-nav'
Remove-Item -Recurse -Force $nv -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$nv/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_NAV_TEST = '1'; BDG_ASSETS = "$nv/Assets" } 2500
if ($log -notmatch 'nav test: view=1 around=1 arrived=1 failed=1 reopened=1 physics=1 follow=1 csharp=1 lua_errors=0') { $errors += 'navigation test failed' }
if ($log -match '(nav test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# AI-2 behavior trees: the .btree in the graph editor (no errors, add + undo), patrol -> target interrupts -> Lua Attack
# task -> lost = patrol again, the running branch marked, a C# task
$bt = Join-Path $env:RUNNER_TEMP 'bdg-btree'
Remove-Item -Recurse -Force $bt -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$bt/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_BTREE_TEST = '1'; BDG_ASSETS = "$bt/Assets" } 1500
if ($log -notmatch 'btree test: view=1 patrol=1 interrupt=1 attack=1 marked=1 back=1 csharp=1 lua_errors=0') { $errors += 'behavior tree test failed' }
if ($log -match '(btree test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# AI-3 perception: not seen behind a wall or turned away, seen and chased, forgotten out of range, a noise walked to
$sn = Join-Path $env:RUNNER_TEMP 'bdg-sense'
Remove-Item -Recurse -Force $sn -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$sn/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_SENSE_TEST = '1'; BDG_ASSETS = "$sn/Assets" } 1500
if ($log -notmatch 'sense test: wall=1 angle=1 seen=1 chase=1 lost=1 heard=1 search=1 csharp=1 lua_errors=0') { $errors += 'perception test failed' }
if ($log -match '(sense test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# The enemy AI together: the sample (Samples/EnemyAI) plays patrol -> chase -> attack -> lost -> patrol again;
# fifty enemies with paths, trees and senses take under 2 ms a frame
$ea = Join-Path $env:RUNNER_TEMP 'bdg-enemyai'
Remove-Item -Recurse -Force $ea -ErrorAction SilentlyContinue
Copy-Item -Recurse "$PWD/Samples/EnemyAI" $ea
$log = Invoke-Editor 'Release' @{ BDG_ENEMYAI_TEST = '1'; BDG_ASSETS = "$ea/Assets" } 4000
if ($log -notmatch 'enemy ai test: patrol=1 chase=1 attack=1 lost=1 back=1 frames=\d+ lua_errors=0') { $errors += 'enemy AI sample test failed' }
if ($log -match '(enemy ai test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
$ap = Join-Path $env:RUNNER_TEMP 'bdg-aiperf'
Remove-Item -Recurse -Force $ap -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$ap/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_AIPERF_TEST = '1'; BDG_ASSETS = "$ap/Assets" } 1300
if ($log -notmatch 'ai perf test: enemies=50 [^\r\n]* under2ms=1') { $errors += '50 enemy AI time test failed' }
if ($log -match '(ai perf test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# GUI-5 OnGUI: Lua and C# controls over the game take real clicks and typing, the game does not get them, a debug
# window goes in Shipping, 200 controls under 1 ms
$og = Join-Path $env:RUNNER_TEMP 'bdg-ongui'
Remove-Item -Recurse -Force $og -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$og/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_ONGUI_TEST = '1'; BDG_ASSETS = "$og/Assets" } 900
if ($log -notmatch 'ongui test: draw=1 click=1 block=1 toggle=1 slider=1 text=1 toolbar=1 passthrough=1 debug=1 csharp=1 many=1 [^\r\n]*under1ms=1 lua_errors=0') { $errors += 'OnGUI test failed' }
if ($log -match '(ongui test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# Packages: Package Manager panel adds a package folder, its prefab shows in Project (read-only), Embed makes it editable
foreach ($pkScale in @('1', $narrowScale)) {
  $pk = Join-Path $env:RUNNER_TEMP 'bdg-pkg'
  Remove-Item -Recurse -Force $pk -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$pk/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_PKG_TEST = '1'; BDG_ASSETS = "$pk/Assets"; BDG_UI_SCALE = $pkScale } 40
  if ($log -notmatch 'packages test: panel=1 installed=1 project=1 readonly=1 instance=1 embed=1') { $errors += "package manager test failed (scale $pkScale)" }
  if ($log -match '(packages test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
}
# 4-4d data tables: a .table.jsonl with a header and a .csv read from C# with Data.Get / All / TryGet / Row
$log = Invoke-Editor 'Release' @{ BDG_DATATABLE_TEST = '1' } 12
if ($log -notmatch 'data probe: get=1 defaults=1 all=1 csv=1 missing=1 untyped=1') { $errors += 'C# data table test failed' }
# 6-2 physics (Jolt 3D, Box2D 2D): a box falls and rests, a sphere rolls down a ramp, a trigger fires, a 2D box
# rests, two paused step-by-step runs end bit-identical; C# PhysicsProbe gets OnCollisionEnter / OnTriggerEnter and AddImpulse
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_PHYSICS_TEST = '1' } 330
if ($log -notmatch 'physics test: fall=1 roll=1 trigger=1 2d=1 deterministic=1 csharp=1 button=1') { $errors += 'physics test failed' }
if ($log -match '(physics test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# 6-4 input actions: Input/Actions.jsonl + contexts; injected D / Space / mouse reach a C# InputProbe through the
# focused Game view (Update and FixedUpdate), Escape returns the input to the editor, a click takes it back, a
# higher-priority context takes Space
Remove-Item -Recurse -Force "$PWD/ci-input" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$PWD/ci-input/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_INPUT_TEST = '1'; BDG_ASSETS = "$PWD/ci-input/Assets" } 26
if ($log -notmatch 'input test: focus=1 move=1 jump=1 fixed=1 look=1 escape=1 click=1 context=1') { $errors += 'input actions test failed' }
# 6-1 prefabs: create from an object, place (command, Scene view drop), override (Inspector bar), prefab edit
# reaches only the instance without the override, revert + undo, apply, save / reopen, build keeps the prefab,
# Hierarchy -> Project folder, C# Spawn("Prefabs/Enemy.prefab")
Remove-Item -Recurse -Force "$PWD/ci-prefab" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$PWD/ci-prefab/Assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_PREFAB_TEST = '1'; BDG_ASSETS = "$PWD/ci-prefab/Assets" } 20 # BDG_SCRIPT_ASSEMBLIES: set above
if ($log -notmatch 'prefab test: create=1 place=1 inspector=1 propagate=1 revert=1 apply=1 reopen=1 build=1 drop=1 csharp=1') { $errors += 'prefab test failed' }
# 7-1 skeletal animation: the generated test rig (glTF skin, 3 clips) and its .animgraph in a new project; the
# Scene view skins it on the GPU (rest-pose bounds), in play C# AnimProbe's SetFloat("Speed") cross-fades
# Idle -> Run over 0.25 s (Inspector shows state and Speed), root motion moves it, bounds follow the pose,
# Footstep events reach C#, the Inspector preview plays the first clip; then the project is built and the
# built player plays it (events reach C# there too)
$anim = Join-Path $env:RUNNER_TEMP 'bdg-anim'
Remove-Item -Recurse -Force $anim -ErrorAction SilentlyContinue
& "$PWD/build/Release/bdg.exe" new $anim | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_ANIM_TEST = '1'; BDG_ASSETS = "$anim/Assets" } 120 # BDG_SCRIPT_ASSEMBLIES: set above
if ($log -notmatch 'anim test: render=1 inspector=1 fade=1 bounds=1 rootmotion=1 events=1 csharp=1 preview=1') { $errors += 'animation test failed' }
Push-Location $anim
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" build --scripts "$env:GITHUB_WORKSPACE/build/Release/Managed/Bidulgi.Samples.dll" | Out-String | Write-Host
$animBuild = $LASTEXITCODE
Pop-Location
Copy-Item "$env:GITHUB_WORKSPACE/build/mesa/*.dll" "$anim/Builds/Windows-Development/" -Force # software OpenGL next to the built game (no GPU on the runner)
$env:BDG_PLAYER_CACHE = Join-Path $env:RUNNER_TEMP 'bdg-anim-cache'; $env:BDG_PLAYER_QUIET = '1'
$p = Start-Process "$anim/Builds/Windows-Development/My Game.exe" -ArgumentList '--frames', 120 -PassThru -Wait
Remove-Item Env:BDG_PLAYER_CACHE, Env:BDG_PLAYER_QUIET
$alog = Get-Content "$anim/Builds/Windows-Development/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- built animation game (exit $($p.ExitCode))"; Write-Host $alog
if ($animBuild -ne 0 -or $p.ExitCode -ne 0 -or $alog -notmatch 'anim probe: run=1 events=[2-9]' -or $alog -notmatch 'animation: stopped \(1 animators') { $errors += 'built animation game failed' }
# 7-1 part 2 / 7-1b: the generated humanoid three times on physics ground: blend weights follow Speed (set from C#),
# foot IK lifts the left foot onto a 20 cm step, the head turns to a target (aim offset), C# Ragdoll.Activate()
# on "death": the skeleton falls
$ik = Join-Path $env:RUNNER_TEMP 'bdg-ik'
Remove-Item -Recurse -Force $ik -ErrorAction SilentlyContinue
& "$PWD/build/Release/bdg.exe" new $ik | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_IK_TEST = '1'; BDG_ASSETS = "$ik/Assets" } 100 # BDG_SCRIPT_ASSEMBLIES: set above
if ($log -notmatch 'ik test: render=1 blend=1 footik=1 lookat=1 ragdoll=1 csharp=1') { $errors += 'IK / blend space / ragdoll test failed' }
# 7-1b part 2: a character on a 12 degree slope (feet on it, turned with it), a per-bone ragdoll setup written
# through the bus, Lua Ragdoll.Enable in Play (blends in, falls, settles), spring bones swing behind a slide and settle
foreach ($paScale in @('1', $narrowScale)) {
  $log = Invoke-Editor 'Release' @{ BDG_PHYSANIM_TEST = '1'; BDG_ASSETS = "$ik/Assets"; BDG_UI_SCALE = $paScale } 185
  if ($log -notmatch 'physanim test: feet=1 tilt=1 setup=1 ragdoll=1 settle=1 spring=1 springsettle=1') { $errors += "physics animation test failed (scale $paScale)" }
  if ($log -match '(physanim test: feet [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
}
# lane C animation editing: in the Animation workspace click the hero's Head joint, drag the rotate gizmo, Add Key
# (an additive layer over Idle; undo / redo); on Wave a new montage with a looping section and notifies; Play
# (stepped): C# PlayMontage, the notify states begin (effect on the hand, sound, C# SwordTrail, HitWindow),
# StopMontage while they run: every state ends (interrupted), the effect and the sound had started
$ae = Join-Path $env:RUNNER_TEMP 'bdg-animedit'
Remove-Item -Recurse -Force $ae -ErrorAction SilentlyContinue
& "$PWD/build/Release/bdg.exe" new $ae | Out-Null
# (Unreal-style layout: the sound is added with a right-click on a Notify track, overlapping states stack,
# nothing is clipped; again 768 units wide where the toolbar's Key button sits in "»")
foreach ($aeScale in '1', $narrowScale) {
  Remove-Item -Recurse -Force $ae -ErrorAction SilentlyContinue
  & "$PWD/build/Release/bdg.exe" new $ae | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_ANIMEDIT_TEST = '1'; BDG_ASSETS = "$ae/Assets"; BDG_UI_SCALE = $aeScale } 170 # BDG_SCRIPT_ASSEMBLIES: set above
  if ($log -notmatch 'animedit test: select=1 gizmo=1 key=1 undo=1 notifies=1 montage=1 menu=1 stack=1 fit=1 begin=1 end=1 sound=1 effect=1 interrupted=1 csharp=1 rig=1') { $errors += "animation editing test failed (scale $aeScale)" }
}
# 7-1 Anim Graph editor: a new graph from the Anim Graph tab's menu, open its state machine, two states from the
# canvas menu, a transition dragged from Idle's rim, rules (Speed > 0.5, Speed > 3, the Stop trigger); Play
# (stepped): Walk with the 0.25 s blend at the right weights, the canvas shows the running state, Run, Stop -> Idle
$ag = Join-Path $env:RUNNER_TEMP 'bdg-animgraph'
foreach ($agScale in '1', $narrowScale) {
  Remove-Item -Recurse -Force $ag -ErrorAction SilentlyContinue
  & "$PWD/build/Release/bdg.exe" new $ag | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_ANIMGRAPH_TEST = '1'; BDG_ASSETS = "$ag/Assets"; BDG_UI_SCALE = $agScale } 200
  if ($log -notmatch 'animgraph test: create=1 open=1 states=1 link=1 fit=1 walk=1 blend=1 run=1 trigger=1 debug=1') { $errors += "anim graph test failed (scale $agScale)" }
}
# Animation editor modes (lane C): 스켈레톤 / 애니메이션 / 몽타주 / 애님 그래프 each show only their panels and nothing is clipped
# (Fits, at the narrow scale too); a clip clicked in Assets opens, a new montage switches mode, and the Graph mode's preview runs the
# graph (Speed set in Details -> the state machine goes to Run) with "내 그래프" listing the machines and the variables
$am = Join-Path $env:RUNNER_TEMP 'bdg-animmodes'
foreach ($amScale in '1', $narrowScale) {
  Remove-Item -Recurse -Force $am -ErrorAction SilentlyContinue
  & "$PWD/build/Release/bdg.exe" new $am | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_ANIMMODES_TEST = '1'; BDG_ASSETS = "$am/Assets"; BDG_UI_SCALE = $amScale } 260
  if ($log -notmatch 'animmodes test: skeleton=1 chips=1 animation=1 assets=1 montage=1 graph=1 mine=1 preview=1 overlap=1 arranged=1 pushed=1') { $errors += "animation modes test failed (scale $amScale)" }
}
# 7-2 Sequencer: new sequence from the panel's menu, K at 0 s and at 2 s (moved like the Inspector), camera cut
# (A then B blended) and event tracks (the event section added with a right-click on its lane); scrubbing moves
# the object and blends the Game camera; a SequencePlayer plays it (event at 1.5 s); closing restores the scene
$sq = Join-Path $env:RUNNER_TEMP 'bdg-seq'
foreach ($sqScale in '1', $narrowScale) {
  Remove-Item -Recurse -Force $sq -ErrorAction SilentlyContinue
  & "$PWD/build/Release/bdg.exe" new $sq | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_SEQUENCER_TEST = '1'; BDG_ASSETS = "$sq/Assets"; BDG_UI_SCALE = $sqScale } 170
  if ($log -notmatch 'sequencer test: new=1 key=1 tracks=1 menu=1 scrub=1 camera=1 fit=1 play=1 event=1 restored=1') { $errors += "sequencer test failed (scale $sqScale)" }
}
# 1.0 project hub: no project -> the hub; 새 프로젝트, the FPS card, 만들기 -> the editor opens it (scripts built),
# the guide tab (the first-run tutorial since UX-2) shows and is closed, the project's picture is written; File > 프로젝트 허브 lists it
# first, a click goes back to it, another project asks for its own editor, × takes it off the list
$hb = Join-Path $env:RUNNER_TEMP 'bdg-hub'
foreach ($hbScale in '1', $narrowScale) {
  Remove-Item -Recurse -Force $hb -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force $hb | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_HUB_TEST = '1'; BDG_HUB = '1'; BDG_RECENTS = "$hb/recents.jsonl"; BDG_HUB_DIR = $hb; BDG_HUB_NOLAUNCH = '1'; BDG_TUTORIAL = '1'; BDG_UI_SCALE = $hbScale } 160
  if ($log -notmatch 'hub test: hub=1 created=1 opened=1 tutorial=1 thumb=1 recent=1 reopen=1 relaunch=1 removed=1 fit=1') { $errors += "project hub test failed (scale $hbScale)" }
}
# engine versions side by side (§2): the hub opens each project with the engine it records: another installed engine is started,
# a newer one that is not installed is refused, an older one asks (and can record this version); the log ends up in the opened project
$ev = Join-Path $env:RUNNER_TEMP 'bdg-enginever'
Remove-Item -Recurse -Force $ev -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $ev | Out-Null
Remove-Item -Recurse -Force "$env:TEMP/bdg-enginever-check" -ErrorAction SilentlyContinue
$null = Invoke-Editor 'Release' @{ BDG_ENGINEVER_TEST = '1'; BDG_HUB = '1'; BDG_HUB_NOLAUNCH = '1'; BDG_RECENTS = "$ev/recents.jsonl"; BDG_ENGINES = "$ev/engines"; BDG_ENGINE_VERSION = '1.2.3'; BDG_TUTORIAL = '0' } 40
$elog = Get-Content "$env:TEMP/bdg-enginever-check/VerOld/Bidulgi.log" -Raw -Encoding utf8
if ($elog -notmatch 'enginever test: badge=1 launch=1 blocked=1 ask=1 record=1') { $errors += 'engine version test failed' }
# --project <dir> opens that project directly (the log is written in the project folder)
$p = Start-Process 'build/Release/BidulgiEditor.exe' -ArgumentList '--project', "$hb/HubFps", '--frames', 30 -WorkingDirectory $PWD -PassThru -Wait
$plog = Get-Content "$hb/HubFps/Bidulgi.log" -Raw -Encoding utf8
if ($p.ExitCode -ne 0 -or $plog -notmatch 'project: opened .*HubFps') { $errors += "--project did not open the project (exit $($p.ExitCode))" }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# 6-3 audio (no device: mixed and measured): a 3D AudioSource plays, fades with distance, pauses; C# Audio API
$log = Invoke-Editor 'Release' @{ BDG_AUDIO_TEST = '1' } 30
if ($log -notmatch 'audio test: plays=1 distance=1 pause=1 csharp=1 stopped=1') { $errors += 'audio test failed' }
Remove-Item Env:BDG_SCRIPT_ASSEMBLIES -ErrorAction SilentlyContinue

# 4-4 hot reload: v2 of the samples written over the loaded copy while playing; values, state and new code kept
$log = Invoke-Editor 'Release' @{ BDG_HOTRELOAD_TEST = '1' } 18
if ($log -notmatch 'hot reload test: reloaded=1 kept=1 newcode=1 state=1 stopped=1') { $errors += 'C# hot reload test failed' }

# 4-6 fast C++ iteration: a game C++ module (Native/Probe, SDK headers only, no engine library) built by the
# editor (MSVC) and played; Probe.cpp edited (swapped while playing: its State and the scene kept), broken (the
# compiler's error line, the last good module keeps running), fixed through its header. Edit -> running must
# stay under 5 s (queue 4-6 target); also at the narrow scale. Then bdg sdk + a clean `bdg native build`.
$cpp = Join-Path $env:RUNNER_TEMP 'bdg-cpp'
Remove-Item -Recurse -Force $cpp -ErrorAction SilentlyContinue
& "$PWD/build/Release/bdg.exe" new $cpp | Out-Null
foreach ($cs in @('1', $narrowScale)) {
  $log = Invoke-Editor 'Release' @{ BDG_CPPRELOAD_TEST = '1'; BDG_ASSETS = "$cpp/Assets"; BDG_UI_SCALE = $cs } 1000000 # ends itself
  if ($log -notmatch 'cppreload test: build=1 load=1 reload=1 state=1 scene=1 error=1 rollback=1 header=1') { $errors += "C++ module reload test failed (scale $cs)" }
  if ($log -match 'cppreload test: edit->running cpp ([\d.]+)s header ([\d.]+)s[^\r\n]*') {
    Write-Host "::notice::C++ edit->running (scale $cs): $($Matches[0])"
    if ([double]$Matches[1] -gt 5 -or [double]$Matches[2] -gt 5) { $errors += "C++ edit->running over 5 s: $($Matches[0])" }
  }
}
$sdk = Join-Path $env:RUNNER_TEMP 'bdg-sdk'
Remove-Item -Recurse -Force $sdk -ErrorAction SilentlyContinue
$out = (& "$PWD/build/Release/bdg.exe" sdk $sdk 2>&1) -join "`n"
if ($LASTEXITCODE -ne 0 -or -not (Test-Path "$sdk/include/bdg/game.h")) { $errors += "bdg sdk failed: $out" }
$out = (& "$PWD/build/Release/bdg.exe" native build --project "$sdk/Example" --clean 2>&1) -join "`n"
if ($LASTEXITCODE -ne 0) { $errors += "bdg native build of the SDK example failed: $out" }
elseif ($out -match '(C\+\+ [^\r\n]*클린 빌드[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }

# 7-4 build: a new project with C# behaviours -> bdg build (pack, scripts, report, zip) -> the built player
# runs the start scene for 90 frames and the behaviours with it (7-4b's broken-project check is a unit test)
$game = Join-Path $env:RUNNER_TEMP 'bdg-game'
Remove-Item -Recurse -Force $game -ErrorAction SilentlyContinue
& "$PWD/build/Release/bdg.exe" new $game | Out-Null
Add-Content -Encoding ascii "$game/Scenes/Main.scene" '{"id":"box","name":"Box","pos":[0,0.5,0],"MeshRenderer":{"mesh":"Cube"},"Spinner":{"speed":90},"LifecycleProbe":{}}'
Push-Location $game
$buildLog = & "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" build --zip --scripts "$env:GITHUB_WORKSPACE/build/Release/Managed/Bidulgi.Samples.dll" | Out-String
$buildExit = $LASTEXITCODE
Pop-Location
Write-Host $buildLog
if ($buildExit -ne 0) { $errors += 'bdg build failed' }
$built = "$game/Builds/Windows-Development"
if (-not (Test-Path "$built/Content/game.bpak") -or -not (Test-Path "$built/build-report.txt") -or -not (Test-Path "$game/Builds/My Game-0.1.0-Development.zip")) { $errors += 'bdg build output incomplete' }
Copy-Item "$env:GITHUB_WORKSPACE/build/mesa/*.dll" "$built/" -Force # software OpenGL next to the built game (no GPU on the runner)
$env:BDG_PLAYER_CACHE = Join-Path $env:RUNNER_TEMP 'bdg-game-cache'; $env:BDG_PLAYER_QUIET = '1'
$p = Start-Process "$built/My Game.exe" -ArgumentList '--frames', 90 -PassThru -Wait
Remove-Item Env:BDG_PLAYER_CACHE, Env:BDG_PLAYER_QUIET
$plog = Get-Content "$built/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- built player (exit $($p.ExitCode))"; Write-Host $plog
if ($p.ExitCode -ne 0 -or $plog -notmatch 'player: 90 frames, 1.50 s of game time, 2 C# behaviours, camera yes' -or $plog -notmatch 'probe: box .*update=90') { $errors += 'built game player failed' }

# 4-6 C++ modules in a built game: a new project with Native/Lifter (moves Box) -> bdg build compiles it (Release,
# MSVC) into Native/ + modules.txt -> the built game, started from another folder, runs it (log line from the
# module). A mismatched DLL and a missing one are explained; a compile error fails bdg build with its line.
$ng = Join-Path $env:RUNNER_TEMP 'bdg-native-game'
Remove-Item -Recurse -Force $ng -ErrorAction SilentlyContinue
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" new $ng | Out-Null
Add-Content -Encoding ascii "$ng/Scenes/Main.scene" '{"id":"box","name":"Box","pos":[0,0.5,0],"MeshRenderer":{"mesh":"Cube"}}'
New-Item -ItemType Directory -Force "$ng/Native/Lifter" | Out-Null
$lifter = @(
  '#include <bdg/game.h>', '#include <string>',
  'struct LifterState { int frames = 0; };',
  'struct Lifter : bdg::Module<LifterState> {',
  '  void OnPlay() override { state = {}; bdg::Log("lifter: playing"); }',
  '  void Update(double) override {',
  '    const std::string box = bdg::Find("Box");',
  '    if (box.empty()) return;',
  '    bdg::Set(box, "Transform.position.y", 0.5 + ++state.frames * 0.01);',
  '    if (state.frames == 60) bdg::Log("lifter: box y=" + std::to_string(bdg::GetNumber(box, "Transform.position.y")).substr(0, 4) + " at frame 60");',
  '  }',
  '};', 'BDG_MODULE(Lifter)')
[IO.File]::WriteAllLines("$ng/Native/Lifter/Lifter.cpp", $lifter)
Push-Location $ng
$out = & "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" build | Out-String
$code = $LASTEXITCODE
Pop-Location
Write-Host $out
$nbuilt = "$ng/Builds/Windows-Development"
if ($code -ne 0 -or -not (Test-Path "$nbuilt/Native/Lifter.dll") -or -not (Test-Path "$nbuilt/Native/modules.txt")) { $errors += 'bdg build of a C++ module failed' }
if (Test-Path "$env:GITHUB_WORKSPACE/build/mesa") { Copy-Item "$env:GITHUB_WORKSPACE/build/mesa/*.dll" "$nbuilt/" -Force }
$env:BDG_PLAYER_CACHE = Join-Path $env:RUNNER_TEMP 'bdg-native-cache'; $env:BDG_PLAYER_QUIET = '1'
function Invoke-NativeGame {
  Remove-Item "$nbuilt/Bidulgi.log" -ErrorAction SilentlyContinue
  $p = Start-Process "$nbuilt/My Game.exe" -ArgumentList '--frames', 90 -WorkingDirectory $env:RUNNER_TEMP -PassThru -Wait # not the game folder
  $l = Get-Content "$nbuilt/Bidulgi.log" -Raw -Encoding utf8
  Write-Host "----- built game with a C++ module (exit $($p.ExitCode))"; Write-Host $l
  if ($p.ExitCode -ne 0 -or $l -notmatch 'player: 90 frames') { $script:errors += 'built game with a C++ module did not run' }
  return $l
}
$plog = Invoke-NativeGame
if ($plog -notmatch 'player: 1 C\+\+ module\(s\) loaded' -or $plog -notmatch 'C\+\+: lifter: box y=1\.10 at frame 60') { $errors += 'built game: the C++ module did not run' }
Copy-Item "$env:GITHUB_WORKSPACE/build/TestModules/Release/BdgTestModule5.dll" "$nbuilt/Native/Lifter.dll" -Force # exports only the ABI
$plog = Invoke-NativeGame
if ($plog -notmatch 'C\+\+ 모듈 Lifter을\(를\) 불러올 수 없습니다') { $errors += 'built game: no message for a mismatched C++ module' }
Remove-Item "$nbuilt/Native/Lifter.dll"
$plog = Invoke-NativeGame
if ($plog -notmatch 'C\+\+ 모듈 Lifter이\(가\) 없습니다') { $errors += 'built game: no message for a missing C++ module' }
Remove-Item Env:BDG_PLAYER_CACHE, Env:BDG_PLAYER_QUIET
Add-Content -Encoding ascii "$ng/Native/Lifter/Lifter.cpp" 'this is not C++'
Push-Location $ng
$out = & "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" build | Out-String
$code = $LASTEXITCODE
Pop-Location
Write-Host $out
if ($code -eq 0 -or $out -notmatch 'Native\\Lifter\\Lifter\.cpp\(\d+\): .*error C\d{4}') { $errors += 'bdg build: a C++ compile error did not fail the build with its line' }

# N-5 "멀티플레이 기본": bdg new --multiplayer (C# built by dotnet) -> the editor in that folder plays it as the
# project says (a listen server + one client window, the N-4 multi-client Play, nothing set by the check): W held
# in the editor moves the host's player, the client's [ClientOnly] PlayerView logs seeing it move, the
# [ServerOnly] GameRules logs the join on the host and never runs in the client. A project made without the option
# plays standalone as before.
$mp = Join-Path $env:RUNNER_TEMP 'bdg-mp-project'
Remove-Item -Recurse -Force $mp, "$mp-plain" -ErrorAction SilentlyContinue
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" new $mp --multiplayer --name 'Net Demo' | Out-String | Write-Host
if (-not (Test-Path "$mp/.cache/Scripts/NetDemo.dll")) { $errors += 'multiplayer project: scripts not built' }
$env:BDG_MPPROJECT_TEST = '1'; $env:BDG_AUDIO_NULL = '1'; $env:BDG_HIDDEN = '1'
$p = Start-Process "$env:GITHUB_WORKSPACE/build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 100000 -WorkingDirectory $mp -PassThru -Wait
$mlog = Get-Content "$mp/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- multiplayer project in the editor (exit $($p.ExitCode))"; Write-Host $mlog
if ($p.ExitCode -ne 0 -or $mlog -notmatch 'mp project test: option=1 spawn=1 moved=1 seen=1 serveronly=1') {
  $errors += 'multiplayer project (N-5) play test failed'
  Get-ChildItem "$mp/.cache/net/*.log" -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "----- $($_.Name)"; Get-Content $_ -Raw -Encoding utf8 | Write-Host }
}
if ($mlog -match '(mp project test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" new "$mp-plain" | Out-Null
$env:BDG_MPPROJECT_TEST = 'plain'
$p = Start-Process "$env:GITHUB_WORKSPACE/build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 600 -WorkingDirectory "$mp-plain" -PassThru -Wait
Remove-Item Env:BDG_MPPROJECT_TEST, Env:BDG_AUDIO_NULL, Env:BDG_HIDDEN
$mlog = Get-Content "$mp-plain/Bidulgi.log" -Raw -Encoding utf8
if ($p.ExitCode -ne 0 -or $mlog -notmatch 'mp project test: plain=1') { $errors += 'a project without the multiplayer option no longer plays standalone' }
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" new "$mp-fps" --template fps --multiplayer 2>&1 | Out-Null
if ($LASTEXITCODE -ne 2 -or (Test-Path "$mp-fps")) { $errors += 'bdg new --multiplayer with a game template was not refused' }

# FPS template: bdg new --template fps (C# built by dotnet) -> the editor plays it in that folder with injected
# input (walk, jump, shoot the first target: hit, pushed, score 1, look; the HUD score text and pixels change;
# sparks fly, the best score 1 is saved to the default save folder %APPDATA%/My Studio/Range Test/Saves)
# -> bdg build -> the built game runs it with its HUD and starts with the saved best score (6-5b)
$fps = Join-Path $env:RUNNER_TEMP 'bdg-fps'
Remove-Item -Recurse -Force $fps -ErrorAction SilentlyContinue
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" new $fps --template fps --name 'Range Test' | Out-String | Write-Host
if (-not (Test-Path "$fps/.cache/Scripts/RangeTest.dll")) { $errors += 'fps template: scripts not built' }
$env:BDG_FPS_TEST = '1'; $env:BDG_AUDIO_NULL = '1'
$p = Start-Process "$env:GITHUB_WORKSPACE/build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 300 -WorkingDirectory $fps -PassThru -Wait
Remove-Item Env:BDG_FPS_TEST
$flog = Get-Content "$fps/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- fps template in the editor (exit $($p.ExitCode))"; Write-Host $flog
if ($p.ExitCode -ne 0 -or $flog -notmatch 'fps test: play=1 moved=1 jumped=1 hit=1 pushed=1 look=1 hud=1 sparks=1 best=1 trail=1 debris=1 explosion=1') { $errors += 'fps template play test failed' }
$fpsSave = "$env:APPDATA/My Studio/Range Test/Saves/main.save.json"
if (-not (Test-Path $fpsSave) -or (Get-Content $fpsSave -Raw -Encoding utf8) -notmatch '"format":"bidulgi-save","version":1,"game":"Range Test".*"data":\{"best":1\}') { $errors += 'fps template: the best score is not in the default save folder' }
Push-Location $fps
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" build | Out-String | Write-Host
$fpsBuild = $LASTEXITCODE
Pop-Location
Copy-Item "$env:GITHUB_WORKSPACE/build/mesa/*.dll" "$fps/Builds/Windows-Development/" -Force # software OpenGL next to the built game (no GPU on the runner)
$env:BDG_PLAYER_CACHE = Join-Path $env:RUNNER_TEMP 'bdg-fps-cache'; $env:BDG_PLAYER_QUIET = '1'
$p = Start-Process "$fps/Builds/Windows-Development/Range Test.exe" -ArgumentList '--frames', 120 -PassThru -Wait
Remove-Item Env:BDG_PLAYER_CACHE, Env:BDG_PLAYER_QUIET, Env:BDG_AUDIO_NULL
$fplog = Get-Content "$fps/Builds/Windows-Development/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- built fps game (exit $($p.ExitCode))"; Write-Host $fplog
if ($fpsBuild -ne 0 -or $p.ExitCode -ne 0 -or $fplog -notmatch 'player: 120 frames, 2.00 s of game time, 20 C# behaviours, camera yes, ui elements 7' -or $fplog -notmatch 'physics: jolt 31 bodies') { $errors += 'fps template build / player failed' }
if ($fplog -notmatch 'best score: 1') { $errors += 'fps template: the built game did not load the best score the editor run saved' }
Remove-Item -Recurse -Force "$env:APPDATA/My Studio/Range Test" -ErrorAction SilentlyContinue
# 2D platformer template: Box2D hero runs right through two coins, jumps, the camera follows, a click on the HUD's
# help button reaches C#; build and run it (HUD in the built game)
$plat = Join-Path $env:RUNNER_TEMP 'bdg-platformer'
Remove-Item -Recurse -Force $plat -ErrorAction SilentlyContinue
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" new $plat --template platformer2d --name 'Coin Run' | Out-String | Write-Host
$env:BDG_PLATFORMER_TEST = '1'; $env:BDG_AUDIO_NULL = '1'
$p = Start-Process "$env:GITHUB_WORKSPACE/build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 76 -WorkingDirectory $plat -PassThru -Wait
Remove-Item Env:BDG_PLATFORMER_TEST
$plog = Get-Content "$plat/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- platformer template in the editor (exit $($p.ExitCode))"; Write-Host $plog
if ($p.ExitCode -ne 0 -or $plog -notmatch 'platformer test: ran=1 jumped=1 coins=1 camera=1 button=1 hud=1') { $errors += 'platformer template play test failed' }
Push-Location $plat
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" build | Out-String | Write-Host
$platBuild = $LASTEXITCODE
Pop-Location
Copy-Item "$env:GITHUB_WORKSPACE/build/mesa/*.dll" "$plat/Builds/Windows-Development/" -Force # software OpenGL next to the built game (no GPU on the runner)
$env:BDG_PLAYER_CACHE = Join-Path $env:RUNNER_TEMP 'bdg-platformer-cache'; $env:BDG_PLAYER_QUIET = '1'
$p = Start-Process "$plat/Builds/Windows-Development/Coin Run.exe" -ArgumentList '--frames', 90 -PassThru -Wait
Remove-Item Env:BDG_PLAYER_CACHE, Env:BDG_PLAYER_QUIET, Env:BDG_AUDIO_NULL
$pplog = Get-Content "$plat/Builds/Windows-Development/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- built platformer (exit $($p.ExitCode))"; Write-Host $pplog
if ($platBuild -ne 0 -or $p.ExitCode -ne 0 -or $pplog -notmatch 'player: 90 frames, 1.50 s of game time, 13 C# behaviours, camera yes, ui elements 4' -or $pplog -notmatch 'box2d 20 bodies') { $errors += 'platformer template build / player failed' }
# Third-person template (7-1b): generated humanoid with blend spaces and foot IK, follow camera; the editor plays it
# with injected keys (walk, jump, run up the stairs, the camera stops at a wall, mouse look, K = death ragdoll), then the built game
$tp = Join-Path $env:RUNNER_TEMP 'bdg-thirdperson'
Remove-Item -Recurse -Force $tp -ErrorAction SilentlyContinue
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" new $tp --template thirdperson --name 'Hero Test' | Out-String | Write-Host
if (-not (Test-Path "$tp/.cache/Scripts/HeroTest.dll") -or -not (Test-Path "$tp/Assets/Models/Hero.gltf")) { $errors += 'thirdperson template: scripts or model missing' }
$env:BDG_THIRDPERSON_TEST = '1'; $env:BDG_AUDIO_NULL = '1'; $env:BDG_ASSETS = "$tp/Assets"
$p = Start-Process "$env:GITHUB_WORKSPACE/build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 300 -WorkingDirectory $tp -PassThru -Wait
Remove-Item Env:BDG_THIRDPERSON_TEST, Env:BDG_ASSETS
$tlog = Get-Content "$tp/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- thirdperson template in the editor (exit $($p.ExitCode))"; Write-Host $tlog
if ($p.ExitCode -ne 0 -or $tlog -notmatch 'third person test: moved=1 walk=1 run=1 jump=1 footik=1 hud=1 collide=1 look=1 die=1') { $errors += 'thirdperson template play test failed' }
Push-Location $tp
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" build | Out-String | Write-Host
$tpBuild = $LASTEXITCODE
Pop-Location
Copy-Item "$env:GITHUB_WORKSPACE/build/mesa/*.dll" "$tp/Builds/Windows-Development/" -Force # software OpenGL next to the built game (no GPU on the runner)
$env:BDG_PLAYER_CACHE = Join-Path $env:RUNNER_TEMP 'bdg-thirdperson-cache'; $env:BDG_PLAYER_QUIET = '1'
$p = Start-Process "$tp/Builds/Windows-Development/Hero Test.exe" -ArgumentList '--frames', 120 -PassThru -Wait
Remove-Item Env:BDG_PLAYER_CACHE, Env:BDG_PLAYER_QUIET, Env:BDG_AUDIO_NULL
$tplog = Get-Content "$tp/Builds/Windows-Development/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- built thirdperson game (exit $($p.ExitCode))"; Write-Host $tplog
if ($tpBuild -ne 0 -or $p.ExitCode -ne 0 -or $tplog -notmatch 'player: 120 frames, 2.00 s of game time, 2 C# behaviours, camera yes, ui elements 4' -or $tplog -notmatch 'animation: stopped \(1 animators') { $errors += 'thirdperson template build / player failed' }

# Round 7 multiplayer arena template: bdg new --template arena -> bdg build -> the built game as a dedicated server
# (--server, no window) and two clients (--connect, 5 % loss): both join, get their players, and the server's
# replicated round clock reaches them. The quit clocks start at the join (clients) and when both players are in
# (server: --expect-players), so slow software-GL starts cannot end the match early; --timeout is the hard limit
# --net-timeout: a client's first frames can take over 5 s here (shader compiles), and with the default timeout the
# server dropped it before it joined. The clients stay 20 s so the first one is still there when the second joins
$ar = Join-Path $env:RUNNER_TEMP 'bdg-arena'
Remove-Item -Recurse -Force $ar -ErrorAction SilentlyContinue
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" new $ar --template arena --name 'Arena Test' | Out-String | Write-Host
if (-not (Test-Path "$ar/.cache/Scripts/ArenaTest.dll")) { $errors += 'arena template: scripts not built' }
Push-Location $ar
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" build | Out-String | Write-Host
$arenaBuild = $LASTEXITCODE
Pop-Location
Copy-Item "$env:GITHUB_WORKSPACE/build/mesa/*.dll" "$ar/Builds/Windows-Development/" -Force # software OpenGL next to the built game (no GPU on the runner)
$aexe = "$ar/Builds/Windows-Development/Arena Test.exe"
$env:BDG_PLAYER_CACHE = Join-Path $env:RUNNER_TEMP 'bdg-arena-cache'; $env:BDG_PLAYER_QUIET = '1'; $env:BDG_HIDDEN = '1'; $env:BDG_AUDIO_NULL = '1'
$srv = Start-Process $aexe -ArgumentList '--server', '--port', 47811, '--expect-players', 2, '--quit-after', 8, '--net-timeout', 60, '--timeout', 170, '--log', "$ar/server.log" -PassThru
Start-Sleep -Seconds 3
$c1 = Start-Process $aexe -ArgumentList '--connect', '127.0.0.1:47811', '--name', 'Ann', '--sim-loss', 5, '--quit-after', 20, '--net-timeout', 60, '--timeout', 160, '--log', "$ar/client1.log" -PassThru
$c2 = Start-Process $aexe -ArgumentList '--connect', '127.0.0.1:47811', '--name', 'Bo', '--sim-loss', 5, '--quit-after', 20, '--net-timeout', 60, '--timeout', 160, '--log', "$ar/client2.log" -PassThru
$srv, $c1, $c2 | Wait-Process -Timeout 200 -ErrorAction SilentlyContinue
$srv, $c1, $c2 | Where-Object { -not $_.HasExited } | Stop-Process -Force
Remove-Item Env:BDG_PLAYER_CACHE, Env:BDG_PLAYER_QUIET, Env:BDG_HIDDEN, Env:BDG_AUDIO_NULL
$slog = Get-Content "$ar/server.log" -Raw -Encoding utf8
$clogs = @("$ar/client1.log", "$ar/client2.log") | ForEach-Object { Get-Content $_ -Raw -Encoding utf8 -ErrorAction SilentlyContinue }
Write-Host "----- arena dedicated server (exit $($srv.ExitCode))"; Write-Host $slog
$clogs | ForEach-Object { Write-Host '----- arena client'; Write-Host $_ }
# the two clients start together, so either may join first: Ann and Bo each as player 1 or 2, not the same number
$annN = if ($slog -match 'player (\d+) "Ann" joined') { [int]$Matches[1] } else { 0 }
$boN = if ($slog -match 'player (\d+) "Bo" joined') { [int]$Matches[1] } else { 0 }
$joined = ($annN -in 1, 2) -and ($boN -in 1, 2) -and ($annN -ne $boN)
if ($arenaBuild -ne 0 -or $srv.ExitCode -ne 0 -or $slog -notmatch 'server: Arena Test on port 47811' -or -not $joined -or
    $slog -notmatch 'server: \d+ ticks, 2 player\(s\) at most') { $errors += "arena dedicated server failed (Ann joined as $annN, Bo as $boN)" }
foreach ($c in $clogs) {
  if ($c -notmatch 'net: joined as player [12]' -or $c -notmatch 'arena: round clock \d+ s from the server') { $errors += 'arena client failed' }
}
# E-9 camera shake: a near source shakes the game camera in play mode, a far one does not, Camera.Shake node
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_SHAKE_TEST = '1' } 80
if ($log -notmatch 'shake test: start=1 moves=1 ends=1 node=1 stop=1') { $errors += 'camera shake test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 28) 3-5b cascaded shadows: medium (one map) vs high (3 cascades): sharper near edge, shadows at 73 m, cascade view
#     3-4b point / spot shadows: a spot tile and point cube faces darken the ground behind boxes, tier light limits
$log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-shadows'; BDG_RENDER_TEST = '1' } 5
if ($log -notmatch 'shadow test: .*cascades=ok near=ok far=ok blob=ok local=ok local_tiers=ok result=pass') { $errors += 'cascaded / blob / point-spot shadow test failed' }
if ($log -match '(shadow test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# 29) 3-5b SSAO: open flat surfaces stay unoccluded, a box's foot and an inside corner darken, only on high
$log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-ao'; BDG_RENDER_TEST = '1' } 5
if ($log -notmatch 'ao test: .*flat=ok contact=ok tiers=ok aniso=ok grading=ok result=pass') { $errors += 'SSAO / anisotropy / grading test failed' }
if ($log -match '(ao test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# 30) 3-5b Forward+: 256 lights, cluster lists give the same picture as every light per pixel
$log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-lights'; BDG_RENDER_TEST = '1' } 5
if ($log -notmatch 'lights test: .*same=ok lights=ok lists=ok result=pass') { $errors += 'Forward+ test failed' }
if ($log -match '(lights test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# 3-5c quality automation: device benchmark -> tier (cached per GPU), frame drop steps down, texture groups per tier
Remove-Item -Recurse -Force "$PWD/ci-autoq-assets" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$PWD/ci-autoq-assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_AUTOQ_TEST = '1'; BDG_ASSETS = "$PWD/ci-autoq-assets" } 8
if ($log -notmatch 'autoq test: bench=1 cached=1 tier=\w+ ms=[\d.]+ governor=1 groups=1') { $errors += 'quality automation test failed' }
if ($log -match '(autoq test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# 3-8b indoor composite scene (generated, CC0): every material / texture group loads, light and shadow limits,
# a point light shadow in the side room and the window piers' sun shadow
python tools/make_indoor_scene.py
git diff --exit-code -- Tests/IndoorScene
if ($LASTEXITCODE -ne 0) { $errors += 'Tests/IndoorScene is out of date: run tools/make_indoor_scene.py' }
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_ASSETS = "$PWD/Tests/IndoorScene/Assets"; BDG_SCENE_FILE = "$PWD/Tests/IndoorScene/Assets/Scenes/Cloister.scene"; BDG_INDOOR_TEST = '1' } 16
if ($log -notmatch 'indoor test: objects=74 materials=10/10 textures=6,4,2 .* textures=ok lights=ok room=ok sun=ok') { $errors += 'indoor scene test failed' }
if ($log -match '(indoor test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# 3-9b image regression: every bookmark of both test scenes at 480x270 against the committed baselines of this
# renderer (Tests/RenderBaselines/software here). Missing baselines are a notice, not a failure: the pictures are
# uploaded as the render-regression artifact; copy them into Tests/RenderBaselines/software/<scene>/ to accept them.
Remove-Item -Recurse -Force "$PWD/ci-regress" -ErrorAction SilentlyContinue
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
foreach ($s in @(@('RenderReference', 'RenderReference'), @('IndoorScene', 'Cloister'))) {
  $a = "$PWD/Tests/$($s[0])/Assets"
  $log = Invoke-Editor 'Release' @{ BDG_ASSETS = $a; BDG_SCENE_FILE = "$a/Scenes/$($s[1]).scene"; BDG_RENDER_COMPARE = 'repo'; BDG_COMPARE_OUT = "$PWD/ci-regress/$($s[1])" } 42
  if ($log -notmatch 'compare summary: compared=\d+ created=0 failed=0 .* missing=\d+ renderer=\S+') { $errors += "image regression failed: $($s[1]) (see the render-regression artifact)" }
  if ($log -match 'missing=([1-9]\d*) renderer=(\S+)') { Write-Host "::notice::$($s[1]): $($Matches[1]) bookmark(s) have no $($Matches[2]) baseline yet; pictures are in the render-regression artifact" }
  if ($log -match '(compare summary: [^\r\n]*)') { Write-Host "::notice::$($s[1]) $($Matches[1])" }
}
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# Material graph (5-2b): the scene shader with every node of the library as its surface compiles on the GPU driver, the example graph too,
# and a broken surface is refused (a broken graph never replaces the shader in use)
$log = Invoke-Editor 'Release' @{ BDG_MATGRAPH_TEST = '1' } 20
if ($log -notmatch 'matgraph test: standard=1 nodes=\d+ bad=0 refused=1') { $errors += 'material graph GPU compile test failed' }
# Material graph in the renderer (5-2b): the standard parameters written as a graph give the same picture (the Scene view, pixel for pixel),
# and 50 graph materials cost no more than 50 standard ones (frame time; the numbers are in the notice; a generous limit for CI noise)
Add-Type -AssemblyName System.Drawing
$mr = Join-Path $env:RUNNER_TEMP 'bdg-matrender'
$mrAvg = @{}
foreach ($mode in 'standard', 'graph', 'perf-standard', 'perf-graph') {
  $d = Join-Path $mr $mode
  Remove-Item -Recurse -Force $d -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$d/Assets" | Out-Null
  $envs = @{ BDG_MATRENDER_TEST = $mode; BDG_ASSETS = "$d/Assets" }
  if ($mode -notlike 'perf*') { $envs.BDG_SCREENSHOT = "$d/shot.png" }
  $log = Invoke-Editor 'Release' $envs 90
  if ($log -match "matrender test: mode=$mode avg_ms=([\d.]+)") { $mrAvg[$mode] = [double]$Matches[1] } else { $errors += "material render test ($mode) did not report" }
}
if ((Test-Path "$mr/standard/shot.png") -and (Test-Path "$mr/graph/shot.png")) {
  $a = [System.Drawing.Bitmap]::FromFile("$mr/standard/shot.png"); $b = [System.Drawing.Bitmap]::FromFile("$mr/graph/shot.png")
  $diff = 0; $rounding = 0; $most = 0 # another shader for the same surface may round the last bits differently (software OpenGL): up to 2 of 255 is the same picture
  $x0 = [int]($a.Width * 0.21); $x1 = [int]($a.Width * 0.74); $y0 = [int]($a.Height * 0.2); $y1 = [int]($a.Height * 0.67) # the Scene view below its statistics text
  for ($y = $y0; $y -lt $y1; $y += 2) { for ($x = $x0; $x -lt $x1; $x += 2) { $p = $a.GetPixel($x, $y); $q = $b.GetPixel($x, $y)
    $d = [math]::Max([math]::Abs($p.R - $q.R), [math]::Max([math]::Abs($p.G - $q.G), [math]::Abs($p.B - $q.B)))
    if ($d -gt $most) { $most = $d }; if ($d -gt 2) { $diff++ } elseif ($d) { $rounding++ } } }
  $a.Dispose(); $b.Dispose()
  Write-Host "::notice::graph material vs standard material: $diff differing pixels, $rounding in the last bits, largest step $most (sampled); 50 materials: standard $($mrAvg['perf-standard']) ms, graph $($mrAvg['perf-graph']) ms per frame"
  if ($diff -gt 0) { $errors += "a graph material does not give the standard material's picture ($diff pixels differ, by up to $most)" }
} else { $errors += 'material render test: no screenshots' }
if ($mrAvg['perf-standard'] -and $mrAvg['perf-graph'] -and $mrAvg['perf-graph'] -gt $mrAvg['perf-standard'] * 1.5 + 1) { $errors += "50 graph materials cost much more than 50 standard ones ($($mrAvg['perf-graph']) vs $($mrAvg['perf-standard']) ms)" }
# Material graph editor (5-2b): a .material opens in the Graph tab (same canvas, link search, node list, small map), the link list offers what can
# feed an output and wires it, saving keeps the header and parameter lines and writes the new node (one undo step), an error sits on its node
foreach ($meScale in '1', $narrowScale) {
  $me = Join-Path $env:RUNNER_TEMP 'bdg-matedit'
  Remove-Item -Recurse -Force $me -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $me --name 'ME' | Out-Null
  $env:BDG_MATEDIT_TEST = '1'; $env:BDG_UI_SCALE = $meScale
  $p = Start-Process 'build/Release/BidulgiEditor.exe' -ArgumentList '--frames', 300 -WorkingDirectory $me -PassThru -Wait
  Remove-Item Env:BDG_MATEDIT_TEST, Env:BDG_UI_SCALE
  $melog = Get-Content "$me/Bidulgi.log" -Raw -Encoding utf8
  if ($p.ExitCode -ne 0 -or $melog -notmatch 'matedit test: opened=1 red=1 node=1 link=1 saved=1 undo=1 error=1' -or $melog -notmatch 'matedit test: preview=1 details=1 follow=1' -or $melog -notmatch 'matedit test: param=1' -or $melog -notmatch 'matedit test: node=1' -or $melog -notmatch 'matedit test: selmesh=true' -or $melog -notmatch 'matedit test: ball=true') { $errors += "material graph editor test failed (scale $meScale)" }
}
# 2D sprites (queue 2D-1, sheets 2D-3): a project with two pictures (a 16 px coin named *_px = pixel art, a smooth card) and sprites; the Scene view draws them,
# picks the one on top, gives a selected sprite its box, makes one from a dropped image (one undo removes it) and flips u with flipX
Add-Type -AssemblyName System.Drawing
foreach ($spCfg in @(@('1', ''), @($narrowScale, ''), @('1', '853x480'))) { # UI scales, and the small window with a display scale of 1
  $spScale = $spCfg[0]; $spSize = $spCfg[1]
  $sp = Join-Path $env:RUNNER_TEMP 'bdg-sprites'
  Remove-Item -Recurse -Force $sp -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $sp --name 'SP' | Out-Null
  $coin = New-Object System.Drawing.Bitmap 16, 16
  for ($y = 0; $y -lt 16; $y++) { for ($x = 0; $x -lt 16; $x++) { $d = [math]::Sqrt(($x - 7.5) * ($x - 7.5) + ($y - 7.5) * ($y - 7.5)); if ($d -lt 7) { $coin.SetPixel($x, $y, [System.Drawing.Color]::FromArgb(255, 255, 205, 40)) } } }
  $coin.Save("$sp/Assets/coin_px.png", [System.Drawing.Imaging.ImageFormat]::Png); $coin.Dispose()
  $card = New-Object System.Drawing.Bitmap 64, 64
  for ($y = 0; $y -lt 64; $y++) { for ($x = 0; $x -lt 64; $x++) { $card.SetPixel($x, $y, [System.Drawing.Color]::FromArgb(255, 40 + $y * 3, 120, 255 - $y * 3)) } }
  $card.Save("$sp/Assets/card.png", [System.Drawing.Imaging.ImageFormat]::Png); $card.Dispose()
  $sheet = New-Object System.Drawing.Bitmap 64, 32 # 4 x 2 cells of 16 px, each its own colour
  for ($y = 0; $y -lt 32; $y++) { for ($x = 0; $x -lt 64; $x++) { $cell = [math]::Floor($x / 16) + 4 * [math]::Floor($y / 16); $sheet.SetPixel($x, $y, [System.Drawing.Color]::FromArgb(255, 30 * $cell, 255 - 30 * $cell, 128)) } }
  $sheet.Save("$sp/Assets/sheet.png", [System.Drawing.Imaging.ImageFormat]::Png); $sheet.Dispose()
  $scene = @(Get-Content "$sp/Scenes/Main.scene" -Encoding utf8)
  $scene += '{"id":"back","name":"back","pos":[0,0,0],"Sprite":{"image":"card.png","pixelsPerUnit":50,"order":0}}'
  $scene += '{"id":"front","name":"front","pos":[0.2,0.1,0],"Sprite":{"image":"coin_px.png","pixelsPerUnit":16,"order":3}}'
  $scene += '{"id":"lone","name":"lone","pos":[2.5,0,0],"Sprite":{"image":"coin_px.png","pixelsPerUnit":8}}'
  $scene += '{"id":"deep","name":"deep","pos":[2.5,1.2,-4],"Sprite":{"image":"coin_px.png","pixelsPerUnit":8}}'
  $scene += '{"id":"sheet","name":"sheet","pos":[4,0,0],"Sprite":{"image":"sheet.png","pixelsPerUnit":16,"columns":4,"rows":2,"frame":5}}'
  $scene += '{"id":"flipper","name":"flipper","pos":[-2.5,0,0],"Sprite":{"image":"card.png","pixelsPerUnit":64,"flipX":true}}'
  [System.IO.File]::WriteAllLines("$sp/Scenes/Main.scene", $scene, (New-Object System.Text.UTF8Encoding $false))
  $env:BDG_SPRITE_TEST = '1'; $env:BDG_UI_SCALE = $spScale
  $spArgs = @('--frames', 30); if ($spSize) { $spArgs += @('--size', $spSize); $env:BDG_DISPLAY_SCALE = '1' }
  $p = Start-Process 'build/Release/BidulgiEditor.exe' -ArgumentList $spArgs -WorkingDirectory $sp -PassThru -Wait
  Remove-Item Env:BDG_SPRITE_TEST, Env:BDG_UI_SCALE, Env:BDG_DISPLAY_SCALE -ErrorAction SilentlyContinue
  $splog = Get-Content "$sp/Bidulgi.log" -Raw -Encoding utf8
  if ($p.ExitCode -ne 0 -or $splog -notmatch 'sprite test: drawn=1 pick=1 bounds=1 drop=1 flip=1 ortho=1 persp=1 sheet=1') { $errors += "sprite test failed at UI scale ${spScale}: $($splog -split '\r?\n' | Where-Object { $_ -match 'sprite test' })" }
}
# 2D tilemap (queue 2D-4): a Tilemap object and one picture; the Tilemap tool paints a stroke (one undo step), erases, fills a rectangle and adds the
# image selected in the Project panel to the palette; the tile row stays inside the view; the tiles are drawn by the sprite renderer
foreach ($tmCfg in @(@('1', ''), @($narrowScale, ''), @('1', '853x480'))) {
  $tmScale = $tmCfg[0]; $tmSize = $tmCfg[1]
  $tm = Join-Path $env:RUNNER_TEMP 'bdg-tilemap'
  Remove-Item -Recurse -Force $tm -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $tm --name 'TM' | Out-Null
  $stone = New-Object System.Drawing.Bitmap 16, 16
  for ($y = 0; $y -lt 16; $y++) { for ($x = 0; $x -lt 16; $x++) { $edge = ($x -eq 0 -or $y -eq 0 -or $x -eq 15 -or $y -eq 15); $stone.SetPixel($x, $y, [System.Drawing.Color]::FromArgb(255, $(if ($edge) { 70 } else { 130 }), 130, 140)) } }
  $stone.Save("$tm/Assets/stone.png", [System.Drawing.Imaging.ImageFormat]::Png); $stone.Save("$tm/Assets/gem.png", [System.Drawing.Imaging.ImageFormat]::Png); $stone.Dispose()
  $tmScene = @(Get-Content "$tm/Scenes/Main.scene" -Encoding utf8)
  $tmScene += '{"id":"map","name":"Map","Tilemap":{"palette":[{"symbol":"#","image":"stone.png"}]}}'
  [System.IO.File]::WriteAllLines("$tm/Scenes/Main.scene", $tmScene, (New-Object System.Text.UTF8Encoding $false))
  $env:BDG_TILEMAP_TEST = '1'; $env:BDG_UI_SCALE = $tmScale
  $tmArgs = @('--frames', 60); if ($tmSize) { $tmArgs += @('--size', $tmSize); $env:BDG_DISPLAY_SCALE = '1' }
  $p = Start-Process 'build/Release/BidulgiEditor.exe' -ArgumentList $tmArgs -WorkingDirectory $tm -PassThru -Wait
  Remove-Item Env:BDG_TILEMAP_TEST, Env:BDG_UI_SCALE, Env:BDG_DISPLAY_SCALE -ErrorAction SilentlyContinue
  $tmlog = Get-Content "$tm/Bidulgi.log" -Raw -Encoding utf8
  if ($p.ExitCode -ne 0 -or $tmlog -notmatch 'tilemap test: brush=1 undo=1 eraser=1 rect=1 add=1 panel=1 drawn=1') { $errors += "tilemap test failed at UI scale ${tmScale} ${tmSize}: $($tmlog -split '\r?\n' | Where-Object { $_ -match 'tilemap test' })" }
}
# Pixel hop template (queue 2D-5): bdg new --template pixelhop -> the editor plays it with injected keys (run, coins, jump, the sprite sheet clips, a coin spinning, flip)
# -> bdg build -> the built game (the packaged files) draws the pictures: grass and dirt tiles are in its last frame and no sprite image is missing
$ph = Join-Path $env:RUNNER_TEMP 'bdg-pixelhop'
Remove-Item -Recurse -Force $ph -ErrorAction SilentlyContinue
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" new $ph --template pixelhop --name 'Pixel Hop' | Out-String | Write-Host
$env:BDG_PIXELHOP_TEST = '1'; $env:BDG_AUDIO_NULL = '1'
$p = Start-Process "$env:GITHUB_WORKSPACE/build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 6000 -WorkingDirectory $ph -PassThru -Wait
Remove-Item Env:BDG_PIXELHOP_TEST
$phlog = Get-Content "$ph/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- pixel hop template in the editor (exit $($p.ExitCode))"; Write-Host $phlog
if ($p.ExitCode -ne 0 -or $phlog -notmatch 'pixelhop test: level=1 ran=1 coins=1 jumped=1 anim=1 spin=1 flip=1') { $errors += 'pixel hop template play test failed' }
if ($phlog -match 'sprite: image') { $errors += 'pixel hop: a sprite image was not found in the editor' }
Push-Location $ph
& "$env:GITHUB_WORKSPACE/build/Release/bdg.exe" build | Out-String | Write-Host
$phBuild = $LASTEXITCODE
Pop-Location
Copy-Item "$env:GITHUB_WORKSPACE/build/mesa/*.dll" "$ph/Builds/Windows-Development/" -Force -ErrorAction SilentlyContinue # software OpenGL next to the built game (no GPU on the runner)
$env:BDG_PLAYER_CACHE = Join-Path $env:RUNNER_TEMP 'bdg-pixelhop-cache'; $env:BDG_PLAYER_QUIET = '1'; $env:BDG_SCREENSHOT = "$ph/built.png"
$p = Start-Process "$ph/Builds/Windows-Development/Pixel Hop.exe" -ArgumentList '--frames', 90 -PassThru -Wait
Remove-Item Env:BDG_PLAYER_CACHE, Env:BDG_PLAYER_QUIET, Env:BDG_SCREENSHOT, Env:BDG_AUDIO_NULL
$phplog = Get-Content "$ph/Builds/Windows-Development/Bidulgi.log" -Raw -Encoding utf8
Write-Host "----- built pixel hop (exit $($p.ExitCode))"; Write-Host $phplog
if ($phBuild -ne 0 -or $p.ExitCode -ne 0 -or $phplog -notmatch 'player: 90 frames' -or $phplog -match 'sprite: image' -or $phplog -notmatch 'hop: level read') { $errors += 'pixel hop build / player failed' }
if (Test-Path "$ph/built.png") { # grass (green) and dirt (brown) tiles in the last picture of the packaged game: the images came through the package
  $bm = [System.Drawing.Bitmap]::FromFile("$ph/built.png"); $grass = 0; $dirt = 0
  for ($y = 0; $y -lt $bm.Height; $y += 3) { for ($x = 0; $x -lt $bm.Width; $x += 3) { $c = $bm.GetPixel($x, $y)
    if ($c.G -gt $c.R + 40 -and $c.G -gt $c.B + 40) { $grass++ } elseif ($c.R -gt $c.G + 15 -and $c.G -gt $c.B + 15 -and $c.R -lt 200) { $dirt++ } } }
  $bm.Dispose()
  Write-Host "::notice::pixel hop built game: grass pixels $grass, dirt pixels $dirt (sampled)"
  if ($grass -lt 300 -or $dirt -lt 300) { $errors += "pixel hop built game: the tiles are not in the picture (grass $grass, dirt $dirt)" }
} else { $errors += 'pixel hop built game: no screenshot' }
# Morph targets (queue ANIM-8): two glTF quads with blend shapes (one skinned) with MorphTargets components; the Scene view draws the file's own
# weights, the weight changes the picture for the static and the skinned quad alike, a weight command is one undo step, unchanged weights upload nothing
foreach ($mtCfg in @(@('1', ''), @($narrowScale, ''), @('1', '853x480'))) {
  $mtScale = $mtCfg[0]; $mtSize = $mtCfg[1]
  $mt = Join-Path $env:RUNNER_TEMP 'bdg-morph'
  Remove-Item -Recurse -Force $mt -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $mt --name 'MT' | Out-Null
  Copy-Item 'Tests/Morph/morph_static.gltf', 'Tests/Morph/morph_skin.gltf', 'Tests/Morph/morph_static_anim.gltf', 'Tests/Morph/morph_quad.fbx' "$mt/Assets/"
  $mtScene = @(Get-Content "$mt/Scenes/Main.scene" -Encoding utf8)
  $mtScene = @($mtScene | ForEach-Object { if ($_ -match '"id":"sky"') { '{"id":"sky","name":"Sky","Sky":{"zenith":[0.01,0.01,0.03,1],"horizon":[0.01,0.01,0.03,1],"ground":[0.01,0.01,0.03,1],"sunSize":0,"intensity":0.3}}' } else { $_ } }) # a dark background: the lit quads stand out
  $mtScene += '{"id":"stat","name":"stat","pos":[0,0,0],"MeshRenderer":{"mesh":"morph_static.gltf"},"MorphTargets":{}}'
  $mtScene += '{"id":"skin","name":"skin","pos":[1.5,0,0],"MeshRenderer":{"mesh":"morph_skin.gltf"},"MorphTargets":{}}'
  $mtScene += '{"id":"talk","name":"talk","pos":[4.5,0,0],"MeshRenderer":{"mesh":"morph_skin.gltf"},"MorphTargets":{},"Animator":{"clip":"Talk"}}'
  $mtScene += '{"id":"talk2","name":"talk2","pos":[6,0,0],"MeshRenderer":{"mesh":"morph_static_anim.gltf"},"MorphTargets":{},"Animator":{"clip":"Talk"}}'
  $mtScene += '{"id":"fbx","name":"fbx","pos":[8,0,0],"MeshRenderer":{"mesh":"morph_quad.fbx"},"MorphTargets":{}}'
  $mtScene += '{"id":"plain","name":"plain","pos":[3,0.5,0],"MeshRenderer":{"mesh":"Cube"}}'
  [System.IO.File]::WriteAllLines("$mt/Scenes/Main.scene", $mtScene, (New-Object System.Text.UTF8Encoding $false))
  $env:BDG_MORPH_TEST = '1'; $env:BDG_UI_SCALE = $mtScale
  $mtArgs = @('--frames', 60); if ($mtSize) { $mtArgs += @('--size', $mtSize); $env:BDG_DISPLAY_SCALE = '1' }
  $p = Start-Process 'build/Release/BidulgiEditor.exe' -ArgumentList $mtArgs -WorkingDirectory $mt -PassThru -Wait
  Remove-Item Env:BDG_MORPH_TEST, Env:BDG_UI_SCALE, Env:BDG_DISPLAY_SCALE -ErrorAction SilentlyContinue
  $mtlog = Get-Content "$mt/Bidulgi.log" -Raw -Encoding utf8
  if ($p.ExitCode -ne 0 -or $mtlog -notmatch 'morph test: rest=1 weights=1 names=1 undo=1 cost=1 clip=1 clip2=1 fbx=1') { $errors += "morph test failed at UI scale ${mtScale} ${mtSize}: $($mtlog -split '\r?\n' | Where-Object { $_ -match 'morph test' })" }
}
