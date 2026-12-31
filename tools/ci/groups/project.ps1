# CI smoke group "project": asset tools, hierarchy and inspector details, the bdg command line, C# debugging, multiplayer.
# Run through tools/ci/run.ps1 (dot-sourced after common.ps1, from the repository root); it adds to $errors.
# 4-4b: Debug.DrawLine / Box / Sphere / Capsule / Arrow / Ray / Text from a Lua behaviour in Play: segments over the Scene view and
# the Game view (the scene's camera), gone when Play stops
$dd = Join-Path $env:RUNNER_TEMP 'bdg-debugdraw'
Remove-Item -Recurse -Force $dd -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$dd/Assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_DEBUGDRAW_TEST = '1'; BDG_ASSETS = "$dd/Assets"; BDG_UI_SCALE = $narrowScale } 50
if ($log -notmatch 'debugdraw test: live=1 scene=1 game=1 cleared=1') { $errors += 'debug draw test (4-4b) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# 1.0 game basics: the FPS template's pause / settings / save menus in Play with real clicks in the Game view: P opens the
# pause menu, settings > audio slider (volume), controls > Jump key rebound (J) and Sprint given J (conflict warning),
# save; Play restarted: volume and key are back; save slot written (timestamp) and deleted; the quit button stops Play
$gs = Join-Path $env:RUNNER_TEMP 'bdg-gamesettings'
Remove-Item -Recurse -Force $gs -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$gs/Assets", "$gs/settings", "$gs/saves" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_GAMESETTINGS_TEST = '1'; BDG_ASSETS = "$gs/Assets"; BDG_SETTINGS_DIR = "$gs/settings"; BDG_SAVE_DIR = "$gs/saves"; BDG_AUDIO_NULL = '1'; BDG_UI_SCALE = $narrowScale } 140
if ($log -notmatch 'settings test: menus=1 volume=1 rebind=1 conflict=1 saved=1 persisted=1 slots=1 quit=1') { $errors += 'settings / save menu test (game basics) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 3-3c greybox: Blockout tool, add chips, face push / pull on the grid, Esc, undo, all shapes, picking
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_BLOCKOUT_TEST = '1' } 24
if ($log -notmatch 'blockout test: create=1 push=1 top=1 cancel=1 undo=1 shapes=3 pick=1') { $errors += 'greybox test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# Round 6 terrain: a heightmap terrain (hills, 4 layers) in the Scene view: chunks at several LODs, culled ones,
# no sky through cracks looking straight down; the Terrain tool (T) raises ground (one undo step, undo / redo),
# paints a layer (colour map rebaked there, the grass on the other layer goes); per tier triangles / grass / ms;
# in play a C# TerrainProbe capsule stands on the Jolt height field where Terrain.HeightAt says
$tr = Join-Path $env:RUNNER_TEMP 'bdg-terrain'
Remove-Item -Recurse -Force $tr -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$tr/Assets", "$tr/FoliageAssets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_TERRAIN_TEST = '1'; BDG_ASSETS = "$tr/Assets"; BDG_SCRIPT_ASSEMBLIES = "$PWD/build/Release/Managed/Bidulgi.Samples.dll" } 200
if ($log -notmatch 'terrain test: render=1 lods=1 cracks=1 sculpt=1 undo=1 paint=1 foliage=1 tiers=1 stand=1') { $errors += 'terrain test failed' }
if ($log -match '(terrain test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# Round 6 foliage: grass and trees (LOD 0, LOD 1, far cards) scattered on a terrain; wind sways them (two wind times
# differ, wind 0 does not), fade with distance, culled facing away, the low tier's grass budget
$log = Invoke-Editor 'Release' @{ BDG_FOLIAGE_TEST = '1'; BDG_ASSETS = "$tr/FoliageAssets" } 40
if ($log -notmatch 'foliage test: plants=1 lods=1 wind=1 calm=1 fade=1 culled=1 budget=1') { $errors += 'foliage test failed' }
if ($log -match '(foliage test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# 6-5c splines: N + four clicks draw a spline on the ground, Alt+drag inserts a point (undo / redo), a point drags;
# a SplineMesh road and SplineScatter posts (the row's 배치 button); in Play a SplineFollower cart drives along it
# and a crate lands on the road's mesh collider; the point row fits the Scene view (normal and narrow)
foreach ($spScale in '1', $narrowScale) {
  $log = Invoke-Editor 'Release' @{ BDG_SPLINE_TEST = '1'; BDG_UI_SCALE = $spScale } 120
  if ($log -notmatch 'spline test: draw=1 shortcut=1 insert=1 undo=1 drag=1 road=1 scatter=1 panel=1 collider=1 follow=1 crate=1') { $errors += "spline test failed (scale $spScale)" }
  if ($log -match '(spline test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
}

# 3-6 play mode: a copy of the world runs (Rotator), edits inside play undo among themselves, Stop restores
# the edited world and its history, the kept values are one undo step, the Game view renders the camera
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_PLAY_TEST = '1' } 18
if ($log -notmatch 'play test: start=1 runs=1 history=1 restored=1 pending=2 keep=1 undo=1 game=1 pause=1 step=1 scale=1 frame=1 marked=1') { $errors += 'play mode test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 3-7 platform budget: Budget chip, platform badge, bars from the last render, over budget, pick the heaviest
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_BUDGET_TEST = '1' } 11
if ($log -notmatch 'budget test: panel=1 platform=Android bars=4 values=1 over=1 chip=1 culprit=1') { $errors += 'platform budget test failed' }
if ($log -match '(budget: Android[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 2-5b references: a small project (a model and a material the open scene uses, a texture the material uses,
# unused files), find references, unused, delete warning, delete, replace in the open scene, batch rename
Remove-Item -Recurse -Force "$PWD/ci-refs" -ErrorAction SilentlyContinue
$refs = "$PWD/ci-refs/Assets"
foreach ($d in 'Characters','Materials','Textures','Models') { New-Item -ItemType Directory -Force "$refs/$d" | Out-Null }
Set-Content -Path "$refs/Characters/Knight.glb" -Value 'knight' -NoNewline
Set-Content -Path "$refs/Characters/Other.glb" -Value 'other' -NoNewline
Set-Content -Path "$refs/Models/Unused.glb" -Value 'unused' -NoNewline
Set-Content -Path "$refs/Textures/knight.png" -Value 'png1' -NoNewline
Set-Content -Path "$refs/Textures/old.png" -Value 'png2' -NoNewline
[IO.File]::WriteAllText("$refs/Materials/M_Knight.material", "{`"material`":`"M_Knight`"}`n{`"param`":`"BaseColorMap`",`"type`":`"texture`",`"value`":`"Textures/knight.png`"}`n")
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_REFS_TEST = '1'; BDG_ASSETS = $refs } 28
if ($log -notmatch 'refs test: refs=1 jump=1 unused=1 warn=1 delete=1 replace=1 undo=1 rename=1') { $errors += 'references / unused / replace test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 2-5c theme editor: a project Theme.json applied at start, picker, live swatch, slider, revert, hand edit, reset
Remove-Item -Recurse -Force "$PWD/ci-theme" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$PWD/ci-theme" | Out-Null
[IO.File]::WriteAllText("$PWD/ci-theme/Theme.json", "{`"colors`":{`"panel`":`"#203040`"}}`n")
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_THEME_TEST = '1'; BDG_THEME_FILE = "$PWD/ci-theme/Theme.json" } 45
if ($log -notmatch 'theme test: start=1 open=1 live=1 slider=1 revert=1 file=1 reset=1') { $errors += 'theme editor test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 2-5d drag-and-drop import: an 8x8 PNG and a glTF with an external .bin outside an empty project whose rules
# want T_ textures up to 4 px; drop on the Project panel, again (renamed), on the Scene view, change the .bin
Remove-Item -Recurse -Force "$PWD/ci-import" -ErrorAction SilentlyContinue
$imp = "$PWD/ci-import"
foreach ($d in 'src','Project/Assets','Project/ProjectSettings') { New-Item -ItemType Directory -Force "$imp/$d" | Out-Null }
Add-Type -AssemblyName System.Drawing
$bmp = New-Object System.Drawing.Bitmap 8, 8
$bmp.Save("$imp/src/rock.png", [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
$tri = New-Object byte[] 36
[BitConverter]::GetBytes([single]1).CopyTo($tri, 12)
[BitConverter]::GetBytes([single]1).CopyTo($tri, 28)
[IO.File]::WriteAllBytes("$imp/src/Box.bin", $tri)
[IO.File]::WriteAllText("$imp/src/Box.gltf", '{"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"buffers":[{"uri":"Box.bin","byteLength":36}],"bufferViews":[{"buffer":0,"byteLength":36}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}]}')
[IO.File]::WriteAllText("$imp/Project/ProjectSettings/AssetRules.json", '{"prefix":{"texture":"T_"},"maxTextureSize":4}')
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_IMPORT_TEST = '1'; BDG_IMPORT_SRC = "$imp/src"; BDG_ASSETS = "$imp/Project/Assets"; BDG_SCENE_FILE = "$imp/Main.scene" } 60
if ($log -notmatch 'import test: import=1 rename=1 rules=1 view=1 place=1 reimport=1 save=1') { $errors += 'drag-and-drop import test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 2-6 new scene: Ctrl+N gives the basic 3D scene; camera, grid, fog, exposure, Ctrl+S writes it
Remove-Item -Recurse -Force "$PWD/ci-newscene" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$PWD/ci-newscene" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_NEWSCENE_TEST = '1'; BDG_SCENE_FILE = "$PWD/ci-newscene/Main.scene" } 20
if ($log -notmatch 'new scene test: scene=1 camera=1 grid=1 fog=1 exposure=1 saved=1') { $errors += 'new scene test failed' }
if (-not (Test-Path "$PWD/ci-newscene/New Scene.scene")) { $errors += 'new scene file missing' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# E-1 previews: a red texture, a glTF triangle, a red material; tiles, thumbnails, Inspector preview turning
Remove-Item -Recurse -Force "$PWD/ci-preview" -ErrorAction SilentlyContinue
$pv = "$PWD/ci-preview/Assets"
New-Item -ItemType Directory -Force $pv | Out-Null
Add-Type -AssemblyName System.Drawing
$bmp = New-Object System.Drawing.Bitmap 16, 16
$gfx = [System.Drawing.Graphics]::FromImage($bmp); $gfx.Clear([System.Drawing.Color]::Red); $gfx.Dispose()
$bmp.Save("$pv/T_Red.png", [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
$tri = New-Object byte[] 36
[BitConverter]::GetBytes([single]1).CopyTo($tri, 12)
[BitConverter]::GetBytes([single]1).CopyTo($tri, 28)
[IO.File]::WriteAllBytes("$pv/Tri.bin", $tri)
[IO.File]::WriteAllText("$pv/Tri.gltf", '{"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"buffers":[{"uri":"Tri.bin","byteLength":36}],"bufferViews":[{"buffer":0,"byteLength":36}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],"materials":[{"doubleSided":true}]}')
[IO.File]::WriteAllText("$pv/M_Red.material", "{`"material`":`"M_Red`"}`n{`"param`":`"BaseColor`",`"type`":`"color`",`"value`":`"#e02020`"}`n")
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_PREVIEW_TEST = '1'; BDG_ASSETS = $pv } 80
if ($log -notmatch 'preview test: tiles=1 thumbs=1 material=1 model=1 inspect=1 orbit=1 back=1 list=1') { $errors += 'asset preview test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# E-2 hierarchy tree: guide lines, fold arrow, reveal on pick, Alt+click branch, saved folds
Remove-Item -Recurse -Force "$PWD/ci-tree" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$PWD/ci-tree" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_TREE_TEST = '1'; BDG_FOLDS = "$PWD/ci-tree/folds.jsonl" } 14
if ($log -notmatch 'tree test: guides=1 fold=1 lines=1 reveal=1 altfold=1 altopen=1 saved=1') { $errors += 'hierarchy tree test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# E-3 scene icons: component icons drawn, camera frustum, light range, Icons chip, icon click picks
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_SCENEICON_TEST = '1' } 14
if ($log -notmatch 'scene icon test: icons=1 drawn=1 frustum=1 range=1 chip=1 pick=1') { $errors += 'scene icon test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# Quit: unsaved changes ask with a save checklist, Cancel stays, autosave backup + recovery offer, Don't Save quits
$log = Invoke-Editor 'Release' @{ BDG_QUIT_TEST = '1' } 20
if ($log -notmatch 'quit test: dirty=1 ask=1 cancel=1 autosave=1 quit=1 cleaned=1') { $errors += 'quit / autosave test failed' }
# Project settings: defaults, panel fields, edits, problems list, Save All writes only changed values
Remove-Item "$PWD/ci-project-settings.json" -ErrorAction SilentlyContinue
$log = Invoke-Editor 'Release' @{ BDG_SETTINGS_TEST = '1'; BDG_PROJECT_SETTINGS = "$PWD/ci-project-settings.json" } 9
if ($log -notmatch 'project test: defaults=1 name=1 problems=1 physics=1 saved=1') { $errors += 'project settings test failed' }

# UI choices: bool switch, enum combo / segmented pick, undo, tooltip on hover
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_CHOICE_TEST = '1' } 14
if ($log -notmatch 'choice test: toggle=1 pick=1 undo=1 tooltip=1') { $errors += 'Inspector choice test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# E-4a inspector and UI: field arithmetic, right-click menu (default / copy / paste), UI zoom saved
Remove-Item -Recurse -Force "$PWD/ci-uiedit" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$PWD/ci-uiedit" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_UIEDIT_TEST = '1'; BDG_PREFS = "$PWD/ci-uiedit/prefs.json" } 23
if ($log -notmatch 'ui edit test: expr=1 vector=1 menu=1 copy=1 paste\+default=1 close=1 zoom=1') { $errors += 'inspector / UI edit test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# E-4b inspector: label drag, vector axis drag and typing, colour picker, asset drop, Hierarchy arrows
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_INSPECT2_TEST = '1' } 35
if ($log -notmatch 'inspect2 test: scrub=1 axis=1 select=1 color=1 drop=1 keys=1') { $errors += 'inspector fields test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# E-5 FBX / OBJ import (ufbx): an OBJ with .mtl and texture, an ASCII FBX in centimetres
Remove-Item -Recurse -Force "$PWD/ci-fbx" -ErrorAction SilentlyContinue
$fbx = "$PWD/ci-fbx/Assets"
New-Item -ItemType Directory -Force "$fbx/tex" | Out-Null
[IO.File]::WriteAllText("$fbx/Quad.obj", "mtllib Quad.mtl`nv 0 0 0`nv 2 0 0`nv 2 2 0`nv 0 2 0`nvt 0 0`nvt 1 0`nvt 1 1`nvt 0 1`nvn 0 0 1`nusemtl Red`nf 1/1/1 2/2/1 3/3/1 4/4/1`n")
[IO.File]::WriteAllText("$fbx/Quad.mtl", "newmtl Red`nKd 1 0.2 0.2`nmap_Kd tex/red.png`n")
Add-Type -AssemblyName System.Drawing
$bmp = New-Object System.Drawing.Bitmap 8, 8
$gfx = [System.Drawing.Graphics]::FromImage($bmp); $gfx.Clear([System.Drawing.Color]::OrangeRed); $gfx.Dispose()
$bmp.Save("$fbx/tex/red.png", [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
$fbxText = @(
  '; FBX 7.4.0 project file', 'FBXHeaderExtension:  {', ' FBXHeaderVersion: 1003', ' FBXVersion: 7400', '}',
  'GlobalSettings:  {', ' Version: 1000', ' Properties70:  {',
  '  P: "UpAxis", "int", "Integer", "",1', '  P: "UpAxisSign", "int", "Integer", "",1',
  '  P: "FrontAxis", "int", "Integer", "",2', '  P: "FrontAxisSign", "int", "Integer", "",1',
  '  P: "CoordAxis", "int", "Integer", "",0', '  P: "CoordAxisSign", "int", "Integer", "",1',
  '  P: "UnitScaleFactor", "double", "Number", "",1', ' }', '}',
  'Objects:  {', ' Geometry: 1000, "Geometry::Tri", "Mesh" {', '  Vertices: *9 {', '   a: 0,0,0,100,0,0,0,100,0', '  }',
  '  PolygonVertexIndex: *3 {', '   a: 0,1,-3', '  }', ' }', ' Model: 2000, "Model::Tri", "Mesh" {', '  Version: 232', ' }',
  ' Material: 3000, "Material::Red", "" {', '  ShadingModel: "phong"', '  Properties70:  {',
  '   P: "DiffuseColor", "Color", "", "A",0.2,0.6,1', '  }', ' }', '}',
  'Connections:  {', ' C: "OO",2000,0', ' C: "OO",1000,2000', ' C: "OO",3000,2000', '}') -join "`n"
[IO.File]::WriteAllText("$fbx/Tri.fbx", $fbxText + "`n")
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_FBX_TEST = '1'; BDG_ASSETS = $fbx } 40
if ($log -notmatch 'fbx test: thumbs=1 pictures=1 placed=1 inspect=1') { $errors += 'FBX / OBJ import test failed' }
if ($log -match 'did not import') { $errors += 'a model did not import' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# E-6a post process volume: vignette, grain, chromatic aberration, exposure, auto exposure, bounded, removed
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_POSTFX_TEST = '1'; BDG_QUALITY = 'high' } 28
if ($log -notmatch 'postfx test: vignette=1 grain=1 aberration=1 exposure=1 auto=1 bounded=1 restore=1') { $errors += 'post process volume test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# E-6b depth of field and lens flare
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_POSTFX2_TEST = '1'; BDG_QUALITY = 'high' } 20
if ($log -notmatch 'postfx2 test: blur=1 focus=1 flare=1 restore=1') { $errors += 'depth of field / lens flare test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# E-7 light shafts (god rays): toward the sun, blocked by a wall, none facing away
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_SHAFTS_TEST = '1'; BDG_QUALITY = 'high' } 20
if ($log -notmatch 'shafts test: sun=1 rays=1 occluded=1 away=1') { $errors += 'light shafts test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# AI-2 the AI reference (Docs/llms.txt, Docs/api/*) matches the components, bdg commands and C# API in this commit
$llms = (python -X utf8 tools/gen_llms.py --check --bdg "$PWD/build/Release/bdg.exe" 2>&1) -join "`n"
if ($LASTEXITCODE -ne 0) { $errors += "AI reference out of date (python tools/gen_llms.py): $llms" }
# 2-7 `bdg` command line in a Korean-named folder: new, view, set (dry run and real), add, validate (exit codes)
$cli = Join-Path $PWD 'ci-cli'
Remove-Item -Recurse -Force $cli -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $cli | Out-Null
$bdg = Join-Path $PWD 'build/Release/bdg.exe'
[Console]::OutputEncoding = [Text.Encoding]::UTF8 # bdg prints UTF-8 (Korean messages)
Push-Location $cli
& $bdg new '게임' | Out-Null
if ($LASTEXITCODE -ne 0 -or -not (Test-Path (Join-Path $cli '게임/Scenes/Main.scene'))) { $errors += 'bdg new failed' }
Set-Location (Join-Path $cli '게임')
$view = (& $bdg view) -join "`n"
if ($view -notmatch 'sun\s+Light\s+#Sun\s+rot -45,-30,0 \| Light type=Directional intensity=3') { $errors += 'bdg view output unexpected' }
& $bdg set sun 'Light.intensity=5' | Out-Null
& $bdg add crate --pos 1,0.5,2 --comp MeshRenderer | Out-Null
& $bdg set crate MeshRenderer.mesh=Rock.glb | Out-Null
& $bdg validate | Out-Null
if ($LASTEXITCODE -ne 1) { $errors += 'bdg validate did not report the missing mesh' }
& $bdg set crate MeshRenderer.mesh=Cube | Out-Null
$val = (& $bdg validate) -join "`n"
if ($LASTEXITCODE -ne 0 -or $val -notmatch '통과') { $errors += 'bdg validate failed on a valid scene' }
if (Test-Path 'Bidulgi.log') { $errors += 'bdg wrote Bidulgi.log into the project' }
# 5-1b `bdg validate <file>.graph [--fix]`: a graph with a link to nothing and a repeated id is reported (exit 1), fixed with a .bak, then clean
$gf = Join-Path $cli 'broken.graph'
[IO.File]::WriteAllText($gf, "{`"v`":1}`n{`"id`":`"up`",`"op`":`"Event.Update`"}`n{`"id`":`"a`",`"op`":`"Log`",`"after`":`"ghost`",`"in`":{`"text`":`"'x'`"}}`n{`"id`":`"a`",`"op`":`"Log`",`"after`":`"up`"}`n")
& $bdg validate $gf | Out-Null
if ($LASTEXITCODE -ne 1) { $errors += 'bdg validate did not report a broken graph (5-1b)' }
& $bdg validate $gf --fix | Out-Null
if ($LASTEXITCODE -ne 0 -or -not (Test-Path "$gf.bak")) { $errors += 'bdg validate --fix did not repair the graph and keep a .bak (5-1b)' }
& $bdg validate $gf | Out-Null
if ($LASTEXITCODE -ne 0) { $errors += 'a repaired graph still has problems (5-1b)' }
# AI-1 `bdg shot`: the editor renders the scene, the picture path is printed; a camera; a missing scene fails
$shot = (& $bdg shot --camera '30,-20,8' --frames 12 2>&1) -join "`n"
if ($LASTEXITCODE -ne 0 -or $shot -notmatch 'Main\.png' -or -not (Test-Path (Join-Path $cli '게임/.cache/shots/Main.png'))) {
  $errors += "bdg shot failed (exit $LASTEXITCODE): $shot"
  if (Test-Path 'Bidulgi.log') { Write-Host '----- bdg shot: editor log'; Get-Content 'Bidulgi.log' -Encoding utf8 | Select-Object -Last 40 | Write-Host }
}
Remove-Item -Recurse -Force '.cache', 'Bidulgi.log' -ErrorAction SilentlyContinue
& $bdg shot Nope 2>$null | Out-Null
if ($LASTEXITCODE -ne 1) { $errors += 'bdg shot did not fail on a missing scene' }
# AI-4 `bdg mcp`: an MCP client's first messages on stdin (initialize, tools/list, scene_view, set with dry_run,
# shot) get one JSON-RPC reply line each; the dry run saves nothing; the picture comes back as a PNG image block
$mcpIn = Join-Path $env:RUNNER_TEMP 'mcp-in.txt'
$mcpOut = Join-Path $env:RUNNER_TEMP 'mcp-out.txt'
@(
  '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"ci","version":"1"}}}'
  '{"jsonrpc":"2.0","method":"notifications/initialized"}'
  '{"jsonrpc":"2.0","id":2,"method":"tools/list"}'
  '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"scene_view","arguments":{}}}'
  '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"set","arguments":{"target":"sun","values":{"Light.intensity":9},"dry_run":true}}}'
  '{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"shot","arguments":{"camera":"30,-20,8"}}}'
) -join "`n" | Set-Content -NoNewline -Encoding ascii $mcpIn
$p = Start-Process $bdg -ArgumentList 'mcp', '--project', '.' -NoNewWindow -PassThru -Wait -RedirectStandardInput $mcpIn -RedirectStandardOutput $mcpOut
$replies = @{}
foreach ($line in (Get-Content $mcpOut -Encoding utf8)) { $r = $line | ConvertFrom-Json; $replies[[int]$r.id] = $r }
$png = $replies[5].result.content | Where-Object { $_.type -eq 'image' } | Select-Object -First 1
$pngOk = $png -and $png.mimeType -eq 'image/png' -and [Convert]::FromBase64String($png.data)[1] -eq 0x50
if ($p.ExitCode -ne 0 -or $replies.Count -ne 5 -or $replies[1].result.protocolVersion -ne '2025-06-18' -or $replies[2].result.tools.Count -lt 15 -or
    $replies[3].result.isError -or ($replies[3].result.structuredContent.output -join "`n") -notmatch 'sun\s+Light' -or
    $replies[4].result.isError -or ($replies[4].result.structuredContent.output -join "`n") -notmatch '"intensity":9' -or -not $pngOk) {
  $errors += "bdg mcp failed (exit $($p.ExitCode)): $((Get-Content $mcpOut -Encoding utf8 -Raw) -replace '"data":"[^"]{200,}"', '"data":"..."')"
}
if (((& $bdg view) -join "`n") -notmatch 'intensity=5') { $errors += 'bdg mcp: set with dry_run changed the scene' }
Remove-Item -Recurse -Force '.cache', 'Bidulgi.log', $mcpIn, $mcpOut -ErrorAction SilentlyContinue
Pop-Location
# AI-4 live link: the editor listens (.cache/editor.json); a client renames an object through it (the open
# scene, one undo step), a dry run changes nothing, a view sees the new name; the file goes when the editor ends
$log = Invoke-Editor 'Release' @{ BDG_MCP_LIVE_TEST = '1' } 90
if ($log -notmatch 'mcp live test: file=1 set=1 dry=1 view=1 undo=1') { $errors += 'bdg mcp live editor link failed' }
if (Test-Path '.cache/editor.json') { $errors += 'the editor left .cache/editor.json behind' }

# 4-1 C# scripting: the editor hosts .NET; C# calls Health.Damage, reads Ratio, writes fields (undoable, source script)
$log = Invoke-Editor 'Release' @{ BDG_CSHARP_TEST = '1' } 8
if ($log -notmatch 'csharp test: started=1 self=1 values=1 steps=3 script=1 undo=1') { $errors += 'C# scripting test failed' }
# 4-5 debugging: BDG_CSHARP_DEBUG_WAIT holds scripting for a debugger, then goes on when none attaches
$log = Invoke-Editor 'Release' @{ BDG_CSHARP_TEST = '1'; BDG_CSHARP_DEBUG_WAIT = '0.3' } 8
if ($log -notmatch 'C#: no debugger attached; going on' -or $log -notmatch 'csharp test: started=1 self=1') { $errors += 'C# debugger wait failed' }

# 4-2 C# Behaviours: Spinner turns its object in play mode, lifecycle order, Stop restores the edited world (types: 16 or more, samples get added)
$env:BDG_SCRIPT_ASSEMBLIES = "$PWD/build/Release/Managed/Bidulgi.Samples.dll"
$log = Invoke-Editor 'Release' @{ BDG_BEHAVIOUR_TEST = '1' } 20
if ($log -notmatch 'behaviour test: types=(1[6-9]|[2-9]\d) instances=2 spun=1 order=1 restored=1 ended=1') { $errors += 'C# behaviour lifecycle test failed' }
# 4-3 [Edit] fields: C# defaults, Inspector slider / choice, saved value before Awake, edit while playing, live value back
$log = Invoke-Editor 'Release' @{ BDG_EDITFIELD_TEST = '1' } 17
if ($log -notmatch 'edit field test: defaults=1 inspector=1 saved=1 push=1 pull=1 restored=1') { $errors += 'C# [Edit] field test failed' }
# 4-4c easy API: [Auto], Get / Find / FindNearest, Spawn / Destroy, After / Every, await Wait / NextFrame, Tween, Random
$log = Invoke-Editor 'Release' @{ BDG_EASYAPI_TEST = '1' } 75
if ($log -notmatch 'easy probe: get=1 find=1 spawn=1 nearest=1 destroy=1 after=1 every=1 wait=1 tween=1 random=1') { $errors += 'C# easy API test failed' }
if ($log -notmatch 'easy api test: restored=1 instances=0') { $errors += 'C# easy API test: play mode did not clean up' }
# 6-5b game API: C# GameApiProbe saves (Vector3, list, Korean text) to the save folder, the second Play reads
# it back; event bus (name, value, type, Off, a destroyed listener), Raycast / OverlapSphere on static boxes,
# Vfx.Play (12 sparks spawn, then the one-shot is gone); the slot file is versioned JSON
$ga = Join-Path $env:RUNNER_TEMP 'bdg-gameapi'
Remove-Item -Recurse -Force $ga -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$ga/Assets", "$ga/Saves" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_GAMEAPI_TEST = '1'; BDG_ASSETS = "$ga/Assets"; BDG_SAVE_DIR = "$ga/Saves" } 200
if ($log -notmatch 'game api test: save=1 events=1 raycast=1 overlap=1 vfx=1 restored=1 file=1') { $errors += 'game API test (saves, events, raycast, vfx) failed' }
# Round 7 multiplayer: the editor plays as a Listen Server through the Play options (2 players, 10 % loss) and starts
# a client process, then a late second one: spawns, the owner's predicted moves on the server, [Replicated] +
# OnRep, [Server] / [Client] / [Multicast] calls, the late joiner gets the world, the first client leaving cleans
# up its player (the player processes log into the test project's .cache/net)
$nt = Join-Path $env:RUNNER_TEMP 'bdg-net'
Remove-Item -Recurse -Force $nt -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $nt | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_NET_TEST = '1'; BDG_NET_DIR = $nt; BDG_HIDDEN = '1' } 100000
if ($log -notmatch 'net test: spawn=1 sync=1 onrep=1 rpc=1 late=1 left=1') {
  $errors += 'multiplayer test failed'
  Get-ChildItem "$nt/.cache/net/*.log" -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "----- $($_.Name)"; Get-Content $_ -Raw -Encoding utf8 | Write-Host }
}
if ($log -match '(net test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# the editor ending while it plays (frames run out mid-test) takes its client windows with it (a Windows job)
$log = Invoke-Editor 'Release' @{ BDG_NET_TEST = '1'; BDG_NET_DIR = $nt; BDG_HIDDEN = '1' } 300
Start-Sleep -Seconds 2
$orphans = @(Get-Process BidulgiPlayer -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$PWD*" })
if ($orphans.Count -gt 0) { $errors += "the editor left $($orphans.Count) player process(es) running"; $orphans | Stop-Process -Force }
# 6-VFX P-1 particles: a ParticleSystem flame in front of the game camera: live count = rate x time, then rate x
# lifetime, particles die, the Game view is brighter with them (pixels); a 3000 burst is cut to 500 at potato,
# whole at ultra; Stop clears all
New-Item -ItemType Directory -Force "$ga/VfxAssets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_VFX_TEST = '1'; BDG_ASSETS = "$ga/VfxAssets" } 150
if ($log -notmatch 'vfx test: count=1 render=1 tiers=1 cleared=1') { $errors += 'particle (VFX) test failed' }
if ($log -match '(vfx test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# 6-VFX P-2: the VFX editor builds an effect from nothing with real clicks (modules, curve and gradient keys, undo),
# the live preview shows particles and the saved .vfx reads back unchanged
New-Item -ItemType Directory -Force "$ga/VfxEdit/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_VFX_EDITOR_TEST = '1'; BDG_ASSETS = "$ga/VfxEdit/Assets" } 110
if ($log -notmatch 'vfx editor test: new=1 emitter=1 modules=1 curve=1 gradient=1 toggle=1 undo=1 preview=1 pixels=1 roundtrip=1 fits=1') { $errors += 'VFX editor test failed' }
if ($log -match '(vfx editor test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# the Explosion example opened in the VFX editor: every stack and view control fits and the details toggle is there
New-Item -ItemType Directory -Force "$ga/VfxShot/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_VFX_SHOT = '1'; BDG_ASSETS = "$ga/VfxShot/Assets" } 60
if ($log -notmatch 'vfx shot: open=1 fits=1') { $errors += 'VFX editor layout with a real effect failed' }
# 6-VFX P-5: the graph screen of a Custom module: "그래프 편집" opens its nodes, only CPU-capable nodes are offered, edits
# reach the .vfx and undo, errors sit on their node, the effect is previewed (scale 1 and narrow)
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  Remove-Item -Recurse -Force "$ga/VfxGraph" -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$ga/VfxGraph/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_VFXGRAPH_TEST = '1'; BDG_ASSETS = "$ga/VfxGraph/Assets"; BDG_UI_SCALE = $ui.v } 90
  if ($log -notmatch 'vfxgraph test: opened=1 nodes=1 follow=1 undo=1 error=1 preview=1') { $errors += "Custom module graph screen test failed ($($ui.n))" }
}
# 5-4 Python editor tools with the installed Python (python=0: none installed, the check is skipped): the trust
# question, menu, undo step, validator, error line, time limit, stop, and the behaviour without Python
New-Item -ItemType Directory -Force "$ga/PyTools/Assets" | Out-Null
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  Remove-Item -Recurse -Force "$ga/PyTools" -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$ga/PyTools/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_PYTOOLS_TEST = '1'; BDG_ASSETS = "$ga/PyTools/Assets"; BDG_UI_SCALE = $ui.v } 40
  if ($log -notmatch 'pytools test: python=(0|1 ask=1 menu=1 undo=1 validator=1 error=1 limit=1 stop=1 missing=1 reload=1 open=1)') { $errors += "Python editor tools test failed ($($ui.n))" }
  if ($log -match '(pytools test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
}
# 6-VFX P-3: GPU particles: the same picture as the CPU path, depth collision, soft particles, 100,000 particles (ms per
# frame is reported, not judged: CI draws in software), and the CPU fallback when compute is switched off
New-Item -ItemType Directory -Force "$ga/VfxGpu/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_VFX_GPU_TEST = '1'; BDG_ASSETS = "$ga/VfxGpu/Assets" } 12
if ($log -notmatch 'vfx gpu test: compute=1 same=1 depth=1 soft=1 custom=1') { $errors += 'GPU particle test failed' }
if ($log -match '(vfx gpu test: compute=[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
$log = Invoke-Editor 'Release' @{ BDG_VFX_GPU_TEST = '1'; BDG_VFX_GPU = '0'; BDG_ASSETS = "$ga/VfxGpu/Assets" } 12
if ($log -notmatch 'vfx gpu test: compute=0 same=1 depth=0 soft=1 custom=1') { $errors += 'particle CPU fallback test failed' }
# 6-VFX P-4: the three example effects (bullet trail ribbon, mesh debris with dust from its hits, explosion flash light)
$log = Invoke-Editor 'Release' @{ BDG_VFX_P4_TEST = '1'; BDG_ASSETS = "$ga/VfxGpu/Assets" } 12
if ($log -notmatch 'vfx p4 test: bullet=1 debris=1 explosion=1') { $errors += 'particle renderer / event example test failed' }
if ($log -match '(vfx p4 test: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# GFX-2 water: no water = the same picture; waves, refraction, reflection, shore foam, underwater, the Low tier's sheet, floating
New-Item -ItemType Directory -Force "$ga/Water/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_WATER_TEST = '1'; BDG_ASSETS = "$ga/Water/Assets" } 400
if ($log -notmatch 'water test: off=1 waves=1 refract=1 reflect=1 foam=1 under=1 tiers=1 float=1') { $errors += 'water test failed' }
if ($log -match '(water test: off=[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# GFX-3 material kinds: each changes its object, no energy gain in a white furnace, a graph with every kind matches
New-Item -ItemType Directory -Force "$ga/MatKinds/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_MATKIND_TEST = '1'; BDG_ASSETS = "$ga/MatKinds/Assets" } 12
if ($log -notmatch 'matkind test: each=1 furnace=1 graph=1 ran=1') { $errors += 'material kinds test failed' }
if ($log -match '(matkind test: each=[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# GFX-4 area lights and contact shadows: the formulas against many-sample references; contact shadows only where asked
New-Item -ItemType Directory -Force "$ga/AreaLight/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_AREALIGHT_TEST = '1'; BDG_ASSETS = "$ga/AreaLight/Assets" } 12
if ($log -notmatch 'arealight test: rect=1 tube=1 wall=1 contact=1 off=1 ran=1') { $errors += 'area light test failed' }
if ($log -match '(arealight test: rect=[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# GFX-6 parallax surfaces: relief follows the camera, no layers at grazing angles, self shadow, gone far away, off = flat
New-Item -ItemType Directory -Force "$ga/Parallax/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_PARALLAX_TEST = '1'; BDG_ASSETS = "$ga/Parallax/Assets" } 12
if ($log -notmatch 'parallax test: relief=1 layers=1 shadow=1 far=1 off=1 ran=1') { $errors += 'parallax test failed' }
if ($log -match '(parallax test: relief=[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# GFX-5 motion blur: a still picture unchanged, camera / object / skinned motion smears, sharp things stay, off = same pixels
New-Item -ItemType Directory -Force "$ga/MotionBlur/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_MOTIONBLUR_TEST = '1'; BDG_ASSETS = "$ga/MotionBlur/Assets" } 12
if ($log -notmatch 'motionblur test: still=1 camera=1 object=1 skinned=1 sharp=1 off=1 ran=1') { $errors += 'motion blur test failed' }
if ($log -match '(motionblur test: still=[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
