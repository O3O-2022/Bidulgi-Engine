# CI smoke group "ui": UI review screens, drawer and project panel, AI panel, play-mode panels, game basics, greybox, terrain and foliage.
# Run through tools/ci/run.ps1 (dot-sourced after common.ps1, from the repository root); it adds to $errors.
# Queue 7-3: the UI widget designer: "화면 > 새 화면", Text and Button dragged from the palette, a text bound to
# Hero.Health.current, onClick as a component call and as an event for a Lua behaviour, saved as a .ui file; then a
# UIScreen opens it in Play: the bound text, a real click in the Game view (Revive), the event, keyboard navigation
$ui = Join-Path $env:RUNNER_TEMP 'bdg-uimenu'
Remove-Item -Recurse -Force $ui -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$ui/Assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_UIMENU_TEST = '1'; BDG_ASSETS = "$ui/Assets" } 70
if ($log -notmatch 'uimenu test: designer=1 palette=1 saved=1 bound=1 click=1 event=1 nav=1 restored=1') { $errors += 'UI designer / menu test (7-3) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# UI review B8: search boxes with real clicks and typing: Hierarchy (name, t:Light), Inspector (the Korean field name),
# Project (every folder, t:texture; the ⋯ view menu), Project Settings (중력 opens the physics card)
$sa = Join-Path $PWD 'ci-search'
Remove-Item -Recurse -Force $sa -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$sa/Icons" | Out-Null
Copy-Item Assets/Icons/*.png "$sa/Icons/"
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_SEARCH_TEST = '1'; BDG_ASSETS = $sa } 60
if ($log -notmatch 'search test: hierarchy=1 types=1 back=1 inspector=1 project=1 kind=1 more=1 settings=1') { $errors += 'search boxes test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force $sa -ErrorAction SilentlyContinue

# 17) Project panel (queue 2-5): real asset folder, C++ .h/.cpp shown as one class item, renamed together
$proj = "$PWD/ci-project/Assets"
Remove-Item -Recurse -Force "$PWD/ci-project" -ErrorAction SilentlyContinue
foreach ($f in 'Characters/Knight.glb', 'Scripts/Weapon.h', 'Scripts/Weapon.cpp', 'Scripts/PlayerMove.cs', 'Textures/grass.png') {
  New-Item -ItemType File -Force "$proj/$f" | Out-Null; Set-Content "$proj/$f" "data $f" -NoNewline }
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_ASSETS = $proj; BDG_PROJECT_TEST = '1' } 10
if ($log -notmatch 'project test: rows=Weapon:C\+\+ class,Weapon.h:Header,Weapon.cpp:Source,PlayerMove.cs:C# script selected=Scripts/Weapon renamed=Sword.h,Sword.cpp guids_kept=1') { $errors += 'project panel test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 18) Rendering reference board (queue 3-0): gamma, ColorChecker round trip, axes, winding, depth, light, UV
$log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-ref'; BDG_RENDER_TEST = '1' } 5
if ($log -notmatch 'render test: \d+x\d+ grey=118 .* result=pass') { $errors += 'render reference board failed' }

# 19) Scene view in 3D (queue 3-2): sample scene drawn, click picking, outline, orbit/zoom/frame/pan/fly, icons
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_SCENEVIEW_TEST = '1' } 26
if ($log -notmatch 'sceneview test: drawn=1 pick=g8 outline=1 orbit=1 zoom=1 frame=1 pan=1 fly=1 deselect=1 icon=g9') { $errors += 'scene view test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 20) Gizmos (queue 3-3): move axis + plane, one undo step per drag, Esc cancel, rotate ring, scale, snap, local axes
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_GIZMO_TEST = '1' } 32
if ($log -notmatch 'gizmo test: move=1 undo=1 plane=1 cancel=1 rotate=1 scale=1 snap=1 local=1') { $errors += 'gizmo test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 21) Materials and cooked textures (queue 3-1b): .material + .matinst + BC7/BC5 DDS, cooked once then reused
Remove-Item -Recurse -Force "$PWD/ci-mat" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$PWD/ci-mat/Assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_ASSETS = "$PWD/ci-mat/Assets"; BDG_MATERIAL_TEST = '1' } 8
if ($log -notmatch 'material test: red=1 blue=1 texture=1 presets=default,normal cooked=2 reused=2 formats=BC7_SRGBx7,BC5x7 undo=3') { $errors += 'material test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 22) Standard Khronos test models (queue 3-1b): fetched by tools/testassets.py (licences in Tests/testassets.lock.json)
python tools/testassets.py fetch
if ($LASTEXITCODE -ne 0) { $errors += 'test assets could not be fetched' }
else {
  $log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-assets'; BDG_RENDER_TEST = '1' } 5
  if ($log -notmatch 'render test: .*AlphaBlendModeTest:mats=6,base=6,mr=1,normal=1,tangents=9,opaque=2,mask=3,blend=1 drawn=1 result=pass') { $errors += 'standard test models failed' }
}

# 23) Quality tiers (queue 3-5): unlit potato, vertex-lit low, shadows from medium, FXAA, bloom, the tier badge
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_QUALITY_TEST = '1' } 27
if ($log -notmatch 'quality test: potato=flat,noshadow low=lit,noshadow medium=lit,shadow high=lit,shadow,msaa4 fxaa=1 bloom=1 badge=1') { $errors += 'quality tier test failed' }
# Round 6 TAA: thin bars against the sky; edge error against a 4x4 supersampled picture: no AA, FXAA, TAA (after 24
# still frames, must be under 0.6 x no AA); jitter and history, the sharpen pass, a camera cut resets, a small move keeps
$log = Invoke-Editor 'Release' @{ BDG_TAA_TEST = '1' } 50
if ($log -notmatch 'taa test: .* better=1 history=1 sharpen=1 cut=1 move=1') { $errors += 'TAA test failed' }
# Round 6 volumetric fog: froxels lit by the sun through its shadow map (a roof shades half the air), a red point
# light glowing in the fog, height falloff (thinner high up), off on medium
$log = Invoke-Editor 'Release' @{ BDG_FOG_TEST = '1' } 20
if ($log -notmatch 'fog test: ran=1 shafts=1 glow=1 height=1 tiers=1') { $errors += 'volumetric fog test failed' }
# Round 6 realtime GI (Halo Tier 1): a closed room of thin walls in a traced probe volume; visibility keeps the
# sunlit probes outside from lighting the inside, a lamp's bounce light arrives within a few sweeps, off on low
$log = Invoke-Editor 'Release' @{ BDG_GI1_TEST = '1' } 66
if ($log -notmatch 'gi1 test: ran=1 leak=1 react=1 tiers=1') { $errors += 'realtime GI (Tier 1) test failed' }
# Round 8 Tier 1, the rest: ultra fits a volume to a scene without one (2 m cells), traces a scene's own volume twice as dense,
# follows the camera in a big scene (probes that stay keep their value), medium traces only a volume the scene has
$log = Invoke-Editor 'Release' @{ BDG_GI2_TEST = '1' } 50
if ($log -notmatch 'gi2 test: ran=1 auto=1 dark=1 dense=1 follow=1 scroll=1 medium=1') { $errors += 'realtime GI (Tier 1 rest) test failed' }
# The viewport's GI tier chip (none / baked Tier 0 / traced Tier 1), real clicks: in the bar when wide, behind » when narrow
$log = Invoke-Editor 'Release' @{ BDG_GITIER_TEST = '1'; BDG_UI_SCALE = $wideScale } 42
if ($log -notmatch 'gitier test: start=1 chip=1 baked=1 traced=1 label=1 none=1 via=chip') { $errors += 'GI tier chip test failed (wide)' }
$log = Invoke-Editor 'Release' @{ BDG_GITIER_TEST = '1'; BDG_UI_SCALE = $narrowScale } 42
if ($log -notmatch 'gitier test: start=1 chip=1 baked=1 traced=1 label=1 none=1 via=more') { $errors += 'GI tier chip test failed (narrow, »)' }
# The indoor GI scene (round 8): a room with a hole in the roof, three tiers (none / baked / traced) on one picture, a cube moved
# from the shade into the patch, a wall taken away and baked again; GPU and frame times are logged
$log = Invoke-Editor 'Release' @{ BDG_GIROOM_TEST = '1' } 186
if ($log -notmatch 'giroom test: ran=1 tiers=1 baked=1 lightmap=1 traced=1 blotch=1 moving=1 rebake=1 fine=1') { $errors += 'indoor GI test failed' }
# Upscaling (GFX-8): the scene drawn at 67 % and 50 % and enlarged stays close to native, thin lines do not shimmer, scale 1 is native
$log = Invoke-Editor 'Release' @{ BDG_UPSCALE_TEST = '1' } 134
if ($log -notmatch 'upscale test: ran=1 size=1 quality=1 steady=1 off=1') { $errors += 'upscale test failed' }
# the rebuilt picture itself: nearer native than a stretched one at 67 % and 50 %, thin lines steady, glass leaves no trail
$log = Invoke-Editor 'Release' @{ BDG_TAAU_TEST = '1' } 12
if ($log -notmatch 'upscale test: close=1 half=1 steady=1 glass=1 dynamic=1 off=1 ghost=1 ran=1') { $errors += 'temporal upscale test failed' }
if ($log -match '(upscale test: mean difference[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# Levels of detail (GFX-7): spheres watched while the camera backs away and returns; coarser levels used, no visible pop, the level does not flicker
$log = Invoke-Editor 'Release' @{ BDG_LOD_TEST = '1' } 330
if ($log -notmatch 'lod test: ran=1 used=1 nopop=1 steady=1') { $errors += 'level of detail test failed' }
# Occlusion culling (GFX-7): a wall hides pillars while the camera slides past its end; the same path with culling on and off must look the same
$log = Invoke-Editor 'Release' @{ BDG_OCCLUSION_TEST = '1' } 250
if ($log -notmatch 'occlusion test: ran=1 culled=1 nopop=1') { $errors += 'occlusion culling test failed' }
# GI scene rebuild off the game thread: a big scene with a cube that moves every frame must not stop for the rebuild
$log = Invoke-Editor 'Release' @{ BDG_GIMOVE_TEST = '1' } 150
if ($log -notmatch 'gimove test: ran=1 smooth=1') { $errors += 'GI rebuild stalls the frame (moving cube in a big scene)' }
# GFX-10 reflections of what is off screen: mirror floor and wall show boxes SSR cannot see, as the path trace has them; a rough panel and the setting off stay as they were
$log = Invoke-Editor 'Release' @{ BDG_RTREFLECT_TEST = '1' } 12
if ($log -notmatch 'rtreflect test: ran=1 floor=1 wall=1 rough=1 off=1 edge=1 gpu=(1|unsupported)') { $errors += 'RT reflections differ from the path trace' }
# GFX-12, on a ray tracing GPU only: rough surfaces against the lobe traced, a skinned mesh in a mirror, no trails behind what moves
if ($log -match 'gpu=1' -and ($log -notmatch 'skinned mesh: skinned=1;' -or $log -notmatch 'rough surfaces: rough=1 ghost=1 camera=1;')) { $errors += 'rough, skinned or moving RT reflections failed' }
# GFX-13 sun shadows by ray against 128 rays a pixel; without ray tracing the setting leaves the picture alone
$log = Invoke-Editor 'Release' @{ BDG_RTSHADOW_TEST = '1' } 12
if ($log -notmatch 'rtshadow test: (ran=1 sharp=1 soft=1 skinned=1 leaf=1 ghost=1 width=1 fence=1|unsupported same=1 ran=1)') { $errors += 'ray traced sun shadows test failed' }
# GFX-11 fine indirect light (rays, off by default): the picture agrees with the mean ray sample, differs without rays, settles after the sun dims, leaves no ghost where a box was
$log = Invoke-Editor 'Release' @{ BDG_RTGI_TEST = '1' } 12
if ($log -notmatch 'rtgi test: ran=1 pipeline=1 teeth=1 blotch=1 ghost=1 gpu=(1|unsupported)') { $errors += 'fine indirect light test failed' }
# GFX-14 decals: paint, nothing outside, no stretch at a wall, order, normal map, off = the picture of the start
$log = Invoke-Editor 'Release' @{ BDG_DECAL_TEST = '1' } 12
if ($log -notmatch 'decal test: ran=1 paint=1 outside=1 edge=1 order=1 normal=1 off=1 speed=1 rough=1') { $errors += 'decal test failed' }
# GFX-15 GPU culling and indirect draws: 50 000 objects, the picture of the CPU path, at least twice as fast on the CPU
$log = Invoke-Editor 'Release' @{ BDG_GPUCULL_TEST = '1' } 12
if ($log -notmatch 'gpucull test: ran=1 used=1 same=1 moving=1 fast=1 counts=1 recolor=1 sets=1 auto=1') { $errors += 'GPU culling test failed' }
# The cached shadow map (GFX-7): moving, turning the sun and scaling a caster must each refresh the shadow in the same frame
$log = Invoke-Editor 'Release' @{ BDG_SHADOWCACHE_TEST = '1' } 74
if ($log -notmatch 'shadowcache test: ran=1 cube=1 sun=1 scale=1 changed=1') { $errors += 'shadow cache test failed' }
# Sky and clouds from the hour (GFX-1): noon brighter than evening and night, clouds change the sky and shade the ground, a sunrise and a sunset run without flicker
$log = Invoke-Editor 'Release' @{ BDG_SKYDAY_TEST = '1' } 270
if ($log -notmatch 'skyday test: ran=1 order=1 cloud=1 smooth=1') { $errors += 'sky and cloud test failed' }
# How fast the traced light follows a sudden change of the sun (within 10 % in a second)
$log = Invoke-Editor 'Release' @{ BDG_GIREACT_TEST = '1' } 234
if ($log -notmatch 'gireact test: ran=1 down=1 up=1') { $errors += 'GI reaction test failed' }
# DDS textures (Bistro): BC1 / BC3 / BC5 / BC7 files uploaded as blocks where the driver has them, and with
# BDG_NO_BLOCK_TEXTURES=1 decoded on the CPU first; each keeps its colour on the GPU
$log = Invoke-Editor 'Release' @{ BDG_DDS_TEST = '1' } 5
if ($log -notmatch 'dds test: .* all=1') { $errors += 'DDS texture test failed' }
$log = Invoke-Editor 'Release' @{ BDG_DDS_TEST = '1'; BDG_NO_BLOCK_TEXTURES = '1' } 5
if ($log -notmatch 'dds test: uploaded=0 decoded=4 .* all=1') { $errors += 'DDS texture test (decoded) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 24) Render reference scene (queue 3-8): bookmarks, Albedo/Normal/Depth/Shadow views, wireframe, stored bookmark, GPU timers
python tools/make_render_reference.py
git diff --exit-code -- Tests/RenderReference
if ($LASTEXITCODE -ne 0) { $errors += 'Tests/RenderReference is out of date: run tools/make_render_reference.py' }
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_ASSETS = "$PWD/Tests/RenderReference/Assets"; BDG_SCENE_FILE = "$PWD/Tests/RenderReference/Assets/Scenes/RenderReference.scene"; BDG_REFSCENE_TEST = '1'; BDG_RENDER_STATS = '1' } 24
if ($log -notmatch 'refscene test: objects=290 jump=1 albedo=1 normal=1 depth=1 shadow=1 wire=1 store=1 undo=1 tier=potato timers=1') { $errors += 'render reference scene test failed' }
if ($log -notmatch 'render passes: .*scene \d') { $errors += 'no GPU pass timings' }
# Round 6 SSR on the reference scene: a mirror floor and a red box at bookmark 1; the box's mirror image with SSR,
# the probe / sky where rays leave the picture, nothing on a rough floor
$log = Invoke-Editor 'Release' @{ BDG_ASSETS = "$PWD/Tests/RenderReference/Assets"; BDG_SCENE_FILE = "$PWD/Tests/RenderReference/Assets/Scenes/RenderReference.scene"; BDG_SSR_TEST = '1' } 24
if ($log -notmatch 'ssr test: ran=1 mirror=1 fallback=1 rough=1') { $errors += 'SSR test failed' }
# View modes (UE-like): each of 20 modes renders the reference scene's bookmark 1 and differs from Lit the way it
# should; Alt + 3 / 8 / 4, the grouped view menu (a click), the heat map legend
$log = Invoke-Editor 'Release' @{ BDG_ASSETS = "$PWD/Tests/RenderReference/Assets"; BDG_SCENE_FILE = "$PWD/Tests/RenderReference/Assets/Scenes/RenderReference.scene"; BDG_VIEWMODE_TEST = '1' } 80
if ($log -notmatch 'viewmode test: .* all=1') { $errors += 'view mode test failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 25) Stress (queue 3-9): 10,000 instanced cubes + 16 4K BC7 textures; the same picture without instancing
$log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-stress'; BDG_STRESS_TEST = '1'; BDG_QUALITY_SET = 'gpucull=0' } 22 # the CPU's culling and its counters; on the GPU: the gpucull test above
if ($log -notmatch 'stress test: draws_instanced=\d{1,2} draws_single=100\d\d same_picture=1') { $errors += 'stress / instancing test failed' }
if ($log -notmatch 'stress: objects=\d+ .*textures=16x4096 vram_mb=') { $errors += 'stress numbers missing' }
# culling (queue 3-10): close-up camera, most cubes culled, the same picture as drawing everything
if ($log -notmatch 'culling test: drawn=\d{1,4} drawn_without=10017 culled=[1-9]\d{3,} shadow_culled=\d+ same_picture=1') { $errors += 'culling test failed' }

# 26) Image compare per bookmark (queue 3-9): baselines made, the same build matches them, a change is caught
Remove-Item -Recurse -Force "$PWD/ci-compare" -ErrorAction SilentlyContinue
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$cmp = @{ BDG_ASSETS = "$PWD/Tests/RenderReference/Assets"; BDG_SCENE_FILE = "$PWD/Tests/RenderReference/Assets/Scenes/RenderReference.scene"; BDG_RENDER_COMPARE = "$PWD/ci-compare/base"; BDG_COMPARE_OUT = "$PWD/ci-compare/out" }
$log = Invoke-Editor 'Release' $cmp 42
if ($log -notmatch 'compare summary: compared=0 created=9 failed=0') { $errors += 'compare: baselines not created' }
$log = Invoke-Editor 'Release' $cmp 42
if ($log -notmatch 'compare summary: compared=9 created=0 failed=0 worst=0\.00') { $errors += 'compare: the same build differs from its baselines' }
$cmp['BDG_QUALITY_SET'] = 'exposure=1.8'
$log = Invoke-Editor 'Release' $cmp 42
if ($log -notmatch 'compare summary: compared=9 created=0 failed=[1-9]') { $errors += 'compare: a brighter picture was not caught' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 27) GI Tier 0 (reflection probes, IBL): Cornell box probe faces, mirror reflections of the walls, colour bleeding
Remove-Item .cache/gi -Recurse -Force -ErrorAction SilentlyContinue
$log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-gi'; BDG_RENDER_TEST = '1' } 5
if ($log -notmatch 'gi test: .*faces=ok mirror=ok .* bleed=ok stripes=ok .*volume=ok .* lightmaps=ok .* probes_baked=1 volume_probes=48 result=pass') { $errors += 'GI Tier 0 probe test failed' }
if ($log -notmatch 'gi: saved .*render-gi-[0-9a-f]{16}\.bdggi') { $errors += 'GI bake was not saved to .cache/gi' }
if ($log -match '(gi: lightmaps: [^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# 27b) the indirect-light debug view of the same box (GI Tier 0-B) renders and still finds the volume
$log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-gi'; BDG_RENDER_TEST = '1'; BDG_RENDER_VIEW = '7' } 5
if ($log -notmatch 'gi test: .* volume=ok ') { $errors += 'GI indirect view failed' }
# 27c) GI Tier 0-D: read-only like a runtime build -> the saved bake is loaded, same checks pass; text diagnosis
$log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-gi'; BDG_RENDER_TEST = '1'; BDG_GI_READONLY = '1'; BDG_GI_DIAGNOSE = '1' } 5
if ($log -notmatch 'gi: loaded .*render-gi-') { $errors += 'GI cache was not loaded' }
if ($log -match 'gi: lightmaps: ') { $errors += 'GI read-only run baked lightmaps' }
if ($log -notmatch 'gi test: .*faces=ok mirror=ok .* bleed=ok stripes=ok .*volume=ok .* lightmaps=ok .* probes_baked=1 volume_probes=48 result=pass') { $errors += 'GI checks failed after loading the cache' }
if ($log -notmatch 'gi diagnose: volume 4x3x4 = 48 probes .* inside objects [1-9]') { $errors += 'GI diagnose: volume line missing' }
if ($log -notmatch 'gi diagnose: leaks \d+ suspected') { $errors += 'GI diagnose: leak line missing' }
if ($log -notmatch 'gi diagnose: bake .* cache loaded ') { $errors += 'GI diagnose: cache line missing' }
if ($log -match '(gi diagnose: volume[^\r\n]*)') { Write-Host "::notice::$($Matches[1])" }
# 27d) read-only without a saved bake: nothing is baked
Remove-Item .cache/gi -Recurse -Force -ErrorAction SilentlyContinue
$log = Invoke-Editor 'Release' @{ BDG_SCREEN = 'render-gi'; BDG_RENDER_TEST = '1'; BDG_GI_READONLY = '1' } 5
if ($log -notmatch 'gi: no baked GI at .*read-only') { $errors += 'GI read-only without cache: warning missing' }
if ($log -notmatch 'gi test: .* probes_baked=0 volume_probes=0 ') { $errors += 'GI read-only without cache baked something' }

$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_GI_TEST = '1' } 12
if ($log -notmatch 'gi editor test: added=1 baked=1 rebaked=1 after_undo=0 volume=32 volume_after_undo=0 lightmapped=[1-9]\d* lightmapped_after_undo=0') { $errors += 'GI probe editor test failed' }
if ($log -notmatch 'gi: lightmaps: [1-9]\d* objects, atlas \d+x\d+') { $errors += 'GI lightmap bake from the chip missing' }
if ($log -notmatch 'gi: saved .*scene-[0-9a-f]{16}\.bdggi') { $errors += 'GI editor bake was not saved' }
if ($log -notmatch 'gi: baked 1 probe\(s\), one more bounce') { $errors += 'GI re-bake from the chip missing' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue

# 3-3b snapping: grid (chip), vertex (V), surface (Ctrl+Shift), align / distribute chips, ruler (M)
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_SNAP_TEST = '1' } 26
if ($log -notmatch 'snap test: grid=1 vertex=1 surface=1 align=1 distribute=1 measure=1') { $errors += 'snap / align / measure test failed' }
if ($log -notmatch 'measure: 3\.0\d\d m') { $errors += 'ruler result not logged' }
# Scene view toolbar (Unreal-like): Move / Rotate / Scale icons, grid value -> gizmo step, Ctrl frees a drag,
# rotation snap 30, wheel while flying and the speed popup, values kept in the file, tooltips, one row at zoom 1 / 1.5 / 2
$log = Invoke-Editor 'Release' @{ BDG_TOOLBAR_TEST = '1'; BDG_TOOLBAR = "$env:RUNNER_TEMP/bdg-toolbar.json" } 46
if ($log -notmatch 'toolbar test: modes=1 grid=1 ctrl=1 rotate=1 wheel=1 popup=1 persist=1 tips=1 rows=1,1,1') { $errors += 'scene view toolbar test failed' }
# UI designer (7-3): the UI Designer tab shows the canvas on a device screen; real drags move, resize, snap (guide);
# the anchor picker keeps the on-screen rect, Ctrl+Z undoes it in one step, phone portrait keeps anchored layout
# ... and the palette (a dragged Slider, a clicked Toggle; one undo step) and Preview (a click flips the toggle, put back after)
$log = Invoke-Editor 'Release' @{ BDG_UIDESIGNER_TEST = '1' } 48
if ($log -notmatch 'uidesigner test: tab=1 select=1 move=1 resize=1 snap=1 anchor=1 undo=1 resolution=1 palette=1 preview=1 groups=1') { $errors += 'UI designer test failed' }
# GUI-1 game UI looks (UILook): each property drawn off and on into a render target and compared pixel by pixel; a UILook
# of defaults is the same picture as none
$log = Invoke-Editor 'Release' @{ BDG_UILOOK_TEST = '1' } 6
if ($log -notmatch 'uilook test: plain=1 gradient=1 angle=1 outline=1 shadow=1 shadowCut=1 corners=1 font=1 textOutline=1 textShadow=1 textGradient=1 fill=1 fillLeft=1 fillUp=1 fillGradient=1 fillImage=1 radial=1 radialBack=1 pie=1 arcStart=1 radialImage=1') { $errors += 'UI look test failed' }
# GUI-2 game UI motion (UIMotion), fixed time steps: fade / slide / pop / going away, the same picture at 30 and 240 fps,
# menus moving while the game is stopped, state colours and sizes, smooth values and the ghost bar
$log = Invoke-Editor 'Release' @{ BDG_UIMOTION_TEST = '1' } 6
if ($log -notmatch 'uimotion test: fade=1 framerate=1 slide=1 pop=1 disappear=1 paused=1 hover=1 pressed=1 selected=1 disabled=1 value=1 ghost=1') { $errors += 'UI motion test failed' }
# GUI-3 .uistyle: one file for many elements (inherited from the parent), kind / class sections, own values win, hot reload
$log = Invoke-Editor 'Release' @{ BDG_UISTYLE_TEST = '1' } 6
if ($log -notmatch 'uistyle test: kind=1 class=1 own=1 builtin=1 reload=1 three=1') { $errors += 'UI style test failed' }
# GUI-6 widgets (layout and display), worked by the pointer and the arrows
$log = Invoke-Editor 'Release' @{ BDG_UIWIDGETS_TEST = '1' } 6
if ($log -notmatch 'uiwidgets test: separator=1 wrap=1 overlay=1 loading=1 switcher=1 tabs=1 expander=1 split=1 scrollbar=1 dragscroll=1 sizebox=1 scalebox=1 safezone=1 mask=1 richtext=1') { $errors += 'UI widgets test failed' }
# GUI-6 input widgets, by the pointer and by keys / pad
$log = Invoke-Editor 'Release' @{ BDG_UIINPUT_TEST = '1' } 6
if ($log -notmatch 'uiinput test: spinbox=1 range=1 textarea=1 radio=1 selector=1 repeat=1 hold=1 keybind=1 joystick=1') { $errors += 'UI input widgets test failed' }
# GUI-6 lists (10,000 lines, only the visible ones), menu, dialog, tooltip, hint bar, Back on a menu screen, blurred backdrop
$log = Invoke-Editor 'Release' @{ BDG_UILISTS_TEST = '1' } 6
if ($log -notmatch 'uilists test: list=1 listdrag=1 fast=1 tiles=1 tree=1 menu=1 dialog=1 tooltip=1 hints=1 back=1 blur=1 ongui=1') { $errors += 'UI lists test failed' }
# GUI-6 View3D: the scene from a named camera inside the UI
$log = Invoke-Editor 'Release' @{ BDG_UIVIEW3D_TEST = '1' } 6
if ($log -notmatch 'uiview3d test: views=1 picture=1') { $errors += 'UI View3D test failed' }
# GUI-4 finished parts dropped from the palette and worked to the end by the pointer and the pad; nothing cut at three sizes
$log = Invoke-Editor 'Release' @{ BDG_UIPARTS_TEST = '1' } 6
if ($log -notmatch 'uiparts test: hud=1 title=1 pause=1 settings=1 inventory=1 dialogue=1 result=1 uncut=1') { $errors += 'UI finished parts test failed' }
# GUI-4 a pausing canvas stops physics, C# and Lua; hidden again they go on
$up = Join-Path $env:RUNNER_TEMP 'bdg-uipause'; New-Item -ItemType Directory -Force "$up/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_UIPAUSE_TEST = '1'; BDG_ASSETS = "$up/Assets"; BDG_SCRIPT_ASSEMBLIES = "$PWD/build/Release/Managed/Bidulgi.Samples.dll" } 92
if ($log -notmatch 'uipause test: still=1 physics=1 csharp=1 lua=1') { $errors += 'UI pause test failed' }
# C# UI controls: UI.Toggle / Slider / Input / Dropdown / ScrollView read, set, OnChanged once per change, missing = stand-in
$log = Invoke-Editor 'Release' @{ BDG_UICSHARP_TEST = '1'; BDG_SCRIPT_ASSEMBLIES = "$PWD/build/Release/Managed/Bidulgi.Samples.dll" } 24
if ($log -notmatch 'uicsharp test: ui probe: read=1 set=1 changed=1 missing=1') { $errors += 'C# UI controls test failed' }
# Settings.Set / Apply / IsSupported from C#: the ray tracing answer is the renderer's own
$log = Invoke-Editor 'Release' @{ BDG_SETTINGSAPI_TEST = '1'; BDG_SCRIPT_ASSEMBLIES = "$PWD/build/Release/Managed/Bidulgi.Samples.dll" } 24
if ($log -notmatch 'settingsapi test: settings probe: set=1 rays=(\d) other=1 unknown=0 renderer=\1') { $errors += 'C# player settings test failed' }
# UI review B2: the menu bar with real clicks - eight menus open, Save shows its shortcut, GameObject > 3D > Cube
# (one undo step) and Edit > Undo, Window > Open panel > Console, Component > Add (searched) > AudioSource
$log = Invoke-Editor 'Release' @{ BDG_MENUBAR_TEST = '1' } 57
if ($log -notmatch 'menubar test: open=1 keys=1 create=1 undo=1 panel=1 component=1') { $errors += 'menu bar test failed' }
# UI review B4: no project -> the Project panel's empty state; Scripting says "not ready" in the Scene panel (Graph
# and Animation have editors) and its button goes back to Level (real clicks); New project (a real click, the folder picker answered
# by BDG_DIALOG_ANSWER) makes Assets / Scenes in an empty folder and opens it
$newproj = "$env:RUNNER_TEMP/bdg-newproj"; Remove-Item -Recurse -Force $newproj -ErrorAction SilentlyContinue; New-Item -ItemType Directory $newproj | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_EMPTYWS_TEST = '1'; BDG_DIALOG_ANSWER = $newproj } 22
if ($log -notmatch 'emptyws test: empty=1 tabs=1 back=1 project=1') { $errors += 'empty workspace test failed' }
# UI review B10: top toolbar - icon buttons 28x24 with tooltips naming their keys, badges 24 high, the speed list
# (a real click sets 2x), pause lights / unlights on real clicks, Korean texts
$log = Invoke-Editor 'Release' @{ BDG_TOPBAR_TEST = '1' } 14
if ($log -notmatch 'topbar test: tips=1 size=1 badge=1 korean=1 speed=1 pause=1') { $errors += 'top toolbar test failed' }
# UI review B14: UI Designer toolbar and palette - tooltips, 24-high chips, the "UI 화면" tab, align by real clicks,
# hover, right-click menu (맨 뒤로); wide (112 palette), narrow (36 icon palette that scrolls)
# The layouts are 1920 and 768 UI units wide. The runner's window is 1280 px (display scale 1; a PC at 1.5 has
# 1920 px, where these are scales 1 and 2.5), so the scales are 1280 / 1920 and 1280 / 768
$wideScale = '0.6667'; $narrowScale = '1.6667'
$log = Invoke-Editor 'Release' @{ BDG_UDPOLISH_TEST = '1'; BDG_UI_SCALE = $wideScale } 22
if ($log -notmatch 'udpolish test: tips=1 chips=1 title=1 align=1 hover=1 context=1 narrow=wide') { $errors += 'UI Designer polish test (wide) failed' }
$log = Invoke-Editor 'Release' @{ BDG_UDPOLISH_TEST = '1'; BDG_UI_SCALE = $narrowScale } 22
if ($log -notmatch 'udpolish test: tips=1 chips=1 title=1 align=1 hover=1 context=1 narrow=1') { $errors += 'UI Designer polish test (narrow) failed' }
# UI review B11: lane A's screens (Scene view, toolbar, gizmo, UI Designer, empty workspace, menus) ask the theme only
# for token names tokens.json has (a mistyped size or radius would fall back silently)
$log = Invoke-Editor 'Release' @{ BDG_TOKENS_TEST = '1' } 19
if ($log -notmatch 'tokens test: missing=0 screens=5') { $errors += 'design token names test failed' }
# UI review B3: Console / Build Log show the real log - probe lines (no sample lines), level toggle, live search,
# double-click on file:line opens it, right-click copy, wheel stops following, Build > check fills the Build Log
$log = Invoke-Editor 'Release' @{ BDG_CONSOLE_TEST = '1' } 30
if ($log -notmatch 'console test: lines=1 filter=1 search=1 open=1 copy=1 scroll=1 build=1') { $errors += 'Console / Build Log test failed' }
# UI review B9: narrow windows - at scale 1 the splits pushed to their ends keep the minimum widths (Hierarchy rows
# drop the type column, vectors stack, button rows wrap); narrow (768 units) the Hierarchy stacks with the Inspector,
# the toolbar fits with "»" (its list has 빌드, a real click), the title fits
$log = Invoke-Editor 'Release' @{ BDG_NARROW_TEST = '1'; BDG_UI_SCALE = '1' } 10
if ($log -notmatch 'narrow test: mode=wide rows=1 vector=1 wrap=1') { $errors += 'narrow panels test failed' }
$log = Invoke-Editor 'Release' @{ BDG_NARROW_TEST = '1'; BDG_UI_SCALE = $narrowScale } 10
if ($log -notmatch 'narrow test: mode=narrow stacked=1 toolbar=1 title=1 vector=1 more=1') { $errors += 'narrow window test failed' }
# design A: the same token gives the same pixels in every workspace (the Details panel in Level and in Graph)
$log = Invoke-Editor 'Release' @{ BDG_PIXELS_TEST = '1'; BDG_UI_SCALE = '1' } 14
if ($log -notmatch 'pixels test: same=1') { $errors += 'workspace pixel parity test failed' }
# design A: one right-click menu order (만들기, 편집, 보기) with the search popup
$log = Invoke-Editor 'Release' @{ BDG_MENUS_TEST = '1'; BDG_UI_SCALE = '1' } 8
if ($log -notmatch 'menus test: hierarchy=1 builder=1 dock=1') { $errors += 'right-click menu order test failed' }
# UX-3: the asset drawer (Ctrl+Space, kind chips, newest first, big previews) over 10,000+ assets without a hitch,
# and the Details views (자주 쓰는 값 / 바꾼 값 / 전체) with exact reverts for defaults and prefabs, at both scales
$dr = Join-Path $env:RUNNER_TEMP 'bdg-drawer'
Remove-Item -Recurse -Force $dr -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$dr/Assets/Tex" | Out-Null
$png = [Convert]::FromBase64String('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==')
for ($i = 0; $i -lt 10500; $i++) { [IO.File]::WriteAllBytes("$dr/Assets/Tex/Img$($i.ToString('00000')).png", $png) }
for ($i = 0; $i -lt 5; $i++) {
  $f = "$dr/Assets/Snd$i.wav"; [IO.File]::WriteAllBytes($f, [byte[]]@())
  (Get-Item $f).LastWriteTime = (Get-Date).AddMinutes($i - 10) # Snd4 is the newest
}
foreach ($scale in @($wideScale, $narrowScale)) {
  $log = Invoke-Editor 'Release' @{ BDG_DRAWER_TEST = '1'; BDG_ASSETS = "$dr/Assets"; BDG_UI_SCALE = $scale } 50
  if ($log -notmatch 'drawer test: window=1 scroll=1 fold=1 kind=1 recent=1 big=1') { $errors += "asset drawer test failed at scale $scale" }
  # Unity-like Project panel: breadcrumb, favourites (saved and read back), the size slider (0 = a virtual list), the pinned footer
  $log = Invoke-Editor 'Release' @{ BDG_PROJECTPANEL_TEST = '1'; BDG_ASSETS = "$dr/Assets"; BDG_UI_SCALE = $scale } 70
  if ($log -notmatch 'project panel test: crumbs=1 favs=1 saved=1 list=1 scroll=1 footer=1 size=1 slider=1') { $errors += "project panel test failed at scale $scale" }
  $dt = Join-Path $env:RUNNER_TEMP 'bdg-details'
  Remove-Item -Recurse -Force $dt -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$dt/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_DETAILS_TEST = '1'; BDG_ASSETS = "$dt/Assets"; BDG_UI_SCALE = $scale } 36
  if ($log -notmatch 'details test: count=1 revert=1 undo=1 all=1 undoall=1 views=1 prefab=1 prefabundo=1 rounded=1') { $errors += "details views test failed at scale $scale" }
}
# convenience tools: git state in the Project panel (modified, new, a folder shows what is inside)
$gt = Join-Path $env:RUNNER_TEMP 'bdg-gitstate'
Remove-Item -Recurse -Force $gt -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$gt/Assets/Tex" | Out-Null
git -C $gt init -q
'a' | Set-Content "$gt/Assets/Mod.lua"; 'a' | Set-Content "$gt/Assets/Same.lua"
git -C $gt add -A
git -C $gt -c user.email=ci@example.com -c user.name=ci commit -q -m init
'b' | Set-Content "$gt/Assets/Mod.lua"; 'n' | Set-Content "$gt/Assets/New.lua"; 'n' | Set-Content "$gt/Assets/Tex/Inner.lua"
$log = Invoke-Editor 'Release' @{ BDG_GIT_TEST = '1'; BDG_ASSETS = "$gt/Assets"; BDG_UI_SCALE = '1' } 12
if ($log -notmatch 'git test: codes=1 folder=1 tile=1') { $errors += 'git state test failed' }
# convenience tools: Ctrl+Alt+S saves the screen as Captures/Capture-<time>.png beside Assets
$cp = Join-Path $env:RUNNER_TEMP 'bdg-capture'
Remove-Item -Recurse -Force $cp -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$cp/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_CAPTURE_TEST = '1'; BDG_ASSETS = "$cp/Assets"; BDG_UI_SCALE = '1' } 14
if ($log -notmatch 'capture test: saved=1') { $errors += 'screen capture test failed' }
# convenience tools: Ctrl+Alt+Shift+S saves only the Game view's picture at its own size
$cg = Join-Path $env:RUNNER_TEMP 'bdg-capgame'
Remove-Item -Recurse -Force $cg -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$cg/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_CAPTURE_GAME_TEST = '1'; BDG_ASSETS = "$cg/Assets"; BDG_UI_SCALE = '1' } 36
if ($log -notmatch 'capture game test: saved=1') { $errors += 'Game view capture test failed' }
# convenience tools: "?" at the end of a wide panel's tab bar opens that panel's docs page (not started in the test), both scales
foreach ($scale in @($wideScale, $narrowScale)) {
  $hp = Join-Path $env:RUNNER_TEMP 'bdg-help'
  Remove-Item -Recurse -Force $hp -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$hp/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_HELP_TEST = '1'; BDG_ASSETS = "$hp/Assets"; BDG_UI_SCALE = $scale } 12
  if ($log -notmatch 'help test: shown=1(\(menu\))? opened=1') { $errors += "panel help button test failed at scale $scale" }
}
# convenience tools: Ctrl+Alt+R records the screen (an MP4 through Windows' encoder; image files where it is missing)
$rc = Join-Path $env:RUNNER_TEMP 'bdg-record'
Remove-Item -Recurse -Force $rc -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$rc/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_RECORD_TEST = '1'; BDG_ASSETS = "$rc/Assets"; BDG_UI_SCALE = '1' } 30
if ($log -notmatch 'record test: ok=1') { $errors += 'screen recording test failed' }
# convenience tools: the Game view as a phone (iPhone 15 portrait / landscape): picture shape, safe area, camera aspect; both scales
foreach ($scale in @($wideScale, $narrowScale)) {
  $dp = Join-Path $env:RUNNER_TEMP 'bdg-device'
  Remove-Item -Recurse -Force $dp -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$dp/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_DEVICE_TEST = '1'; BDG_ASSETS = "$dp/Assets"; BDG_UI_SCALE = $scale } 16
  if ($log -notmatch 'device test: portrait=1 landscape=1 render=1') { $errors += "game device preview test failed at scale $scale" }
}
# convenience tools: Problems tab > 프로젝트 전체 검사 (bdg doctor in the background): lists a stray .meta, 고치기 deletes it, both scales
foreach ($scale in @($wideScale, $narrowScale)) {
  $sp = Join-Path $env:RUNNER_TEMP 'bdg-scan'
  Remove-Item -Recurse -Force $sp -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$sp/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_SCAN_TEST = '1'; BDG_ASSETS = "$sp/Assets"; BDG_UI_SCALE = $scale } 200
  if ($log -notmatch 'scan test: button=1 listed=1 fixed=1 clean=1') { $errors += "project scan test failed at scale $scale" }
}
# 6-6: the AI panel with a FAKE agent program (never the real one: a real call spends the user's quota): off by default,
# consent first, the proposal listed as object / property / before -> after and nothing changed yet, outside-project paths
# and other commands refused, 적용 = one undo step, 버리기 changes nothing, usage log, "AI에게 설명" prompt; both scales
foreach ($scale in @($wideScale, $narrowScale)) {
  $ap = Join-Path $env:RUNNER_TEMP 'bdg-ai'
  Remove-Item -Recurse -Force $ap -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$ap/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_AI_TEST = '1'; BDG_ASSETS = "$ap/Assets"; BDG_UI_SCALE = $scale } 900
  if ($log -notmatch 'ai test: off=1 panel=1 proposed=1 refused=1 applied=1 undo=1 dropped=1 explain=1 log=1 conflict=1 stop=1 timeout=1') { $errors += "ai panel test failed at scale $scale" }
}
# UX-3: a prefab tile dragged over the Scene view shows the ring, "<name> 놓기" and the distance to the nearest copy;
# R turns it, Shift at the drop keeps placing (one copy per click), Esc ends, each copy is one undo step; both scales
foreach ($scale in @($wideScale, $narrowScale)) {
  $dg = Join-Path $env:RUNNER_TEMP 'bdg-dropguide'
  Remove-Item -Recurse -Force $dg -ErrorAction SilentlyContinue
  New-Item -ItemType Directory -Force "$dg/Assets" | Out-Null
  $log = Invoke-Editor 'Release' @{ BDG_DROPGUIDE_TEST = '1'; BDG_ASSETS = "$dg/Assets"; BDG_UI_SCALE = $scale } 36
  if ($log -notmatch 'dropguide test: title=1 hint=1 turn=1 multi=1 ends=1 undo=1') { $errors += "prefab drop guide test failed at scale $scale" }
}
# 4-4b console: identical errors collapse into one row with a count (the 묶기 button shows all), a click on a Lua error
# opens its file at the line, a click on an error naming a Graph node opens the Graph editor on that node
$cj = Join-Path $env:RUNNER_TEMP 'bdg-consolejump'
Remove-Item -Recurse -Force $cj -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$cj/Assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_CONSOLEJUMP_TEST = '1'; BDG_ASSETS = "$cj/Assets"; BDG_UI_SCALE = $narrowScale } 40
if ($log -notmatch 'consolejump test: collapse=1 toggle=1 lua=1 graph=1') { $errors += 'console collapse / jump test (4-4b) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# 5-1b: a broken graph (cut off, circle, unknown op, binary, last open crashed) opens with red nodes, keeps every line on save
$gs = Join-Path $env:RUNNER_TEMP 'bdg-graphsafe'
Remove-Item -Recurse -Force $gs -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$gs/Assets" | Out-Null
$log = Invoke-Editor 'Release' @{ BDG_GRAPHSAFE_TEST = '1'; BDG_ASSETS = "$gs/Assets" } 30
if ($log -notmatch 'graphsafe test: opened=1 saved=1 binary=1 safe=1') { $errors += 'broken graph test (5-1b) failed' }
# 7-3b: the runtime state panel in Play (component values and the Lua behaviour's variables live, a pinned value, a typed break
# condition that pauses the game, the Lua counter stops) and the Profiler tab (memory per category, allocations per frame,
# the biggest asset, 캡처 저장 writes a file, 마지막 캡처와 비교 shows the differences)
$rt = Join-Path $env:RUNNER_TEMP 'bdg-rtdebug'
Remove-Item -Recurse -Force $rt -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$rt/Assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
$log = Invoke-Editor 'Release' @{ BDG_RTDEBUG_TEST = '1'; BDG_ASSETS = "$rt/Assets"; BDG_UI_SCALE = $narrowScale } 64
if ($log -notmatch 'rtdebug test: rows=1 lua=1 watch=1 break=1 frozen=1 mem=1 allocs=1 top=1 capture=1 compare=1') { $errors += 'runtime state / profiler test (7-3b) failed' }
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# UX-2: the Problems tab ("문제 N" beside Project): a missing material, a second camera and a player with no collider made through
# the command bus show up; the row's fix and one undo; "모두 고치기" fixes only the sure two (the cameras stay), both scales
$pb = Join-Path $env:RUNNER_TEMP 'bdg-problems'
Remove-Item -Recurse -Force $pb -ErrorAction SilentlyContinue
& build/Release/bdg.exe new $pb --name 'Problems' | Out-Null
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $env:BDG_PROBLEMS_TEST = '1'; $env:BDG_UI_SCALE = $ui.v
  $p = Start-Process "build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 240 -WorkingDirectory $pb -PassThru -Wait
  Remove-Item Env:BDG_PROBLEMS_TEST, Env:BDG_UI_SCALE
  $plog = Get-Content "$pb/Bidulgi.log" -Raw -Encoding utf8
  Write-Host "----- problems ($($ui.n), exit $($p.ExitCode))"; Write-Host $plog
  if ($p.ExitCode -ne 0 -or $plog -notmatch 'problems test: found=1 tab=1 fixed=1 undone=1 fixall=1') { $errors += "Problems tab test (UX-2) failed ($($ui.n))" }
}
# UX-2: the guide tab (the first-run tutorial became it): opens by itself as the first left tab, 위치 보기 outlines the
# GameObject menu with a bubble, 대신 해 줘 x5 ticks five steps, one undo takes one back, 가이드 닫기 / Help > 가이드
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $gd = Join-Path $env:RUNNER_TEMP "bdg-guide-$($ui.v)"
  Remove-Item -Recurse -Force $gd -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $gd --name 'Guide' | Out-Null
  $env:BDG_GUIDE_TEST = '1'; $env:BDG_TUTORIAL = '1'; $env:BDG_UI_SCALE = $ui.v
  $p = Start-Process "build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 200 -WorkingDirectory $gd -PassThru -Wait
  Remove-Item Env:BDG_GUIDE_TEST, Env:BDG_TUTORIAL, Env:BDG_UI_SCALE
  $glog = Get-Content "$gd/Bidulgi.log" -Raw -Encoding utf8
  Write-Host "----- guide ($($ui.n), exit $($p.ExitCode))"; Write-Host $glog
  if ($p.ExitCode -ne 0 -or $glog -notmatch 'guide test: opened=1 point=1 doit=1 undo=1 closed=1 reopen=1 fit=1') { $errors += "guide tab test (UX-2) failed ($($ui.n))" }
}
# GX-1: the 실행 기록 tab: a Bot graph plays with a breakpoint, the tab watches it, the game pauses there with
# where and why, a click on an older frame shows its values, 한 노드 (F10) runs one node, 계속 (F5) goes on
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $gh = Join-Path $env:RUNNER_TEMP "bdg-graphhistory-$($ui.v)"
  Remove-Item -Recurse -Force $gh -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $gh --name 'GH' | Out-Null
  $env:BDG_GRAPH_HISTORY_TEST = '1'; $env:BDG_UI_SCALE = $ui.v
  $p = Start-Process "build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 240 -WorkingDirectory $gh -PassThru -Wait
  Remove-Item Env:BDG_GRAPH_HISTORY_TEST, Env:BDG_UI_SCALE
  $hlog = Get-Content "$gh/Bidulgi.log" -Raw -Encoding utf8
  Write-Host "----- graph history ($($ui.n), exit $($p.ExitCode))"; Write-Host $hlog
  if ($p.ExitCode -ne 0 -or $hlog -notmatch 'graph history test: watch=1 hit=1 why=1 replay=1 step=1 cont=1 fit=1') { $errors += "graph history tab test (GX-1) failed ($($ui.n))" }
}
# GX-1b: the graph editor while the game plays: F9 / a corner click set breakpoints, a note (C) around two nodes
# drags them along in one undo step and is renamed and resized, 보는 중 picks the second object, the exec lines
# it ran are thick, data wires carry values, wire colours follow the type, a breakpoint stops with a "여기서 멈춤"
# note saying why, 계속 goes on, the toolbar fits
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $gd = Join-Path $env:RUNNER_TEMP "bdg-graphdraw-$($ui.v)"
  Remove-Item -Recurse -Force $gd -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $gd --name 'GD' | Out-Null
  $env:BDG_GRAPH_DRAW_TEST = '1'; $env:BDG_UI_SCALE = $ui.v
  $p = Start-Process "build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 260 -WorkingDirectory $gd -PassThru -Wait
  Remove-Item Env:BDG_GRAPH_DRAW_TEST, Env:BDG_UI_SCALE
  $dlog = Get-Content "$gd/Bidulgi.log" -Raw -Encoding utf8
  Write-Host "----- graph draw ($($ui.n), exit $($p.ExitCode))"; Write-Host $dlog
  if ($p.ExitCode -ne 0 -or $dlog -notmatch 'graph draw test: bp=1 corner=1 note=1 carry=1 undo=1 rename=1 resize=1 watch=1 live=1 chips=1 colors=1 why=1 cont=1 fit=1 clash=0') { $errors += "graph editor live drawing test (GX-1b) failed ($($ui.n))" }
}
# GX-2: a wire let go on the empty canvas lists only the nodes that can join that pin (a dashed ghost shows the hot one),
# "값 직접 쓰기" / "새 변수로 만들기" are in it (the variable is one undo step), Korean words find nodes, the node list
# on the left takes a favourite, a click and a drag (the unit test checks that every offered node really connects)
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $gb = Join-Path $env:RUNNER_TEMP "bdg-graphbuild-$($ui.v)"
  Remove-Item -Recurse -Force $gb -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $gb --name 'GB' | Out-Null
  $env:BDG_GRAPH_BUILD_TEST = '1'; $env:BDG_UI_SCALE = $ui.v
  $p = Start-Process "build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 260 -WorkingDirectory $gb -PassThru -Wait
  Remove-Item Env:BDG_GRAPH_BUILD_TEST, Env:BDG_UI_SCALE
  $glog = Get-Content "$gb/Bidulgi.log" -Raw -Encoding utf8
  Write-Host "----- graph build ($($ui.n), exit $($p.ExitCode))"; Write-Host $glog
  if ($p.ExitCode -ne 0 -or $glog -notmatch 'graph build test: menu=1 hint=1 ghost=1 joined=1 var=1 varundo=1 execout=1 execin=1 korean=1 direct=1 list=1 fav=1 dragrow=1 click=1') { $errors += "graph build test (GX-2) failed ($($ui.n))" }
}
# graph functions: two nodes folded into a function (one undo step) run in Play, inputs / outputs / rename / delete, the
# function's view and Details without overlaps
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $gf = Join-Path $env:RUNNER_TEMP "bdg-graphfn-$($ui.v)"
  Remove-Item -Recurse -Force $gf -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $gf --name 'GF' | Out-Null
  $env:BDG_GRAPH_FN_TEST = '1'; $env:BDG_UI_SCALE = $ui.v
  $p = Start-Process "build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 112 -WorkingDirectory $gf -PassThru -Wait
  Remove-Item Env:BDG_GRAPH_FN_TEST, Env:BDG_UI_SCALE
  $flog = Get-Content "$gf/Bidulgi.log" -Raw -Encoding utf8
  if ($p.ExitCode -ne 0 -or $flog -notmatch 'graph fn test: collapse=1 undo=1 run=1 params=1 rename=1 delete=1 warning=1 view=true clash=0' -or $flog -notmatch 'graph fn test: history stop=1 path=1') { Write-Host $flog; $errors += "graph functions test failed ($($ui.n))" }
}
# freeze watchdog: the main thread stands still for 7 s; the log must name where it was (a PDB sits next to the exe)
$fz = Join-Path $env:RUNNER_TEMP 'bdg-freeze'
Remove-Item -Recurse -Force $fz -ErrorAction SilentlyContinue
& build/Release/bdg.exe new $fz --name 'Freeze' | Out-Null
$env:BDG_FREEZE_TEST = '1'
$p = Start-Process "build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 30 -WorkingDirectory $fz -PassThru -Wait
Remove-Item Env:BDG_FREEZE_TEST
$zlog = Get-Content "$fz/Bidulgi.log" -Raw -Encoding utf8
if ($p.ExitCode -ne 0 -or $zlog -notmatch 'freeze test: reports=1 stack=1' -or $zlog -notmatch 'InjectFreezeTest') { Write-Host $zlog; $errors += 'freeze watchdog test failed' }
# GX-3: the graph as sentences (bottom tab), chips edited in place (a value, a comparison kind; one undo step each, nothing
# else moves), a link for what the words cannot say, the overview tab, and the small map
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $gs = Join-Path $env:RUNNER_TEMP "bdg-graphsentence-$($ui.v)"
  Remove-Item -Recurse -Force $gs -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $gs --name 'GS' | Out-Null
  $env:BDG_GRAPH_SENTENCE_TEST = '1'; $env:BDG_UI_SCALE = $ui.v
  $p = Start-Process "build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 260 -WorkingDirectory $gs -PassThru -Wait
  Remove-Item Env:BDG_GRAPH_SENTENCE_TEST, Env:BDG_UI_SCALE
  $slog = Get-Content "$gs/Bidulgi.log" -Raw -Encoding utf8
  Write-Host "----- graph sentences ($($ui.n), exit $($p.ExitCode))"; Write-Host $slog
  if ($p.ExitCode -ne 0 -or $slog -notmatch 'graph sentence test: shown=1 links=1 value=1 kind=1 kept=1 undo=1 link=1 overview=1 varsel=1 map=1 mapclick=1') { $errors += "graph sentence test (GX-3) failed ($($ui.n))" }
}
# UX-1: quick actions over the pick in the Scene view: clear of the gizmo, 바닥에 rests a box on a mesh without a
# collider (one undo step), Shift+End lays one on a slope, never cut off at the view's corners or with two picked,
# hidden while flying, and the palette lists the pick's actions first
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $qb = Join-Path $env:RUNNER_TEMP "bdg-quickbar-$($ui.v)"
  Remove-Item -Recurse -Force $qb -ErrorAction SilentlyContinue
  & build/Release/bdg.exe new $qb --name 'QB' | Out-Null
  $env:BDG_QUICKBAR_TEST = '1'; $env:BDG_UI_SCALE = $ui.v
  $p = Start-Process "build/Release/BidulgiEditor.exe" -ArgumentList '--frames', 200 -WorkingDirectory $qb -PassThru -Wait
  Remove-Item Env:BDG_QUICKBAR_TEST, Env:BDG_UI_SCALE
  $qlog = Get-Content "$qb/Bidulgi.log" -Raw -Encoding utf8
  Write-Host "----- quick actions ($($ui.n), exit $($p.ExitCode))"; Write-Host $qlog
  if ($p.ExitCode -ne 0 -or $qlog -notmatch 'quick bar test: shown=1 clear=1 ground=1 undo=1 slope=1 edge=1 multi=1 hide=1 palette=1 light=1') { $errors += "quick actions test (UX-1) failed ($($ui.n))" }
}
# UI polish: the command palette (Ctrl+K: commands, menu items, GameObject kinds, scene objects, assets; words narrow it, Enter runs),
# the shortcut list (?), undo / redo say what they did in the status bar, an empty Inspector offers buttons
$pal = Join-Path $env:RUNNER_TEMP 'bdg-palette'
Remove-Item -Recurse -Force $pal -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force "$pal/Assets" | Out-Null
$env:BDG_LAYOUT = "$PWD/ci-layout-none.jsonl"
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $log = Invoke-Editor 'Release' @{ BDG_PALETTE_TEST = '1'; BDG_ASSETS = "$pal/Assets"; BDG_UI_SCALE = $ui.v } 76
  if ($log -notmatch 'palette test: opened=1 filtered=1 ran=1 cube=1 asset=1 object=1 closed=1 sheet=1 tab=1 undo=1 hint=1 empty=1 lua=1 hempty=1 tabs=1 cs=1') { $errors += "command palette test failed ($($ui.n))" }
}
Remove-Item Env:BDG_LAYOUT -ErrorAction SilentlyContinue
# UI polish: an error logged while playing shows a red toast over the Game view; a click opens the Console; the toast goes with Play
foreach ($ui in @(@{ n = 'scale 1'; v = '1' }, @{ n = 'narrow'; v = "$narrowScale" })) {
  $log = Invoke-Editor 'Release' @{ BDG_TOAST_TEST = '1'; BDG_UI_SCALE = $ui.v } 20
  if ($log -notmatch 'toast test: shown=1 count=1 clicked=1 gone=1') { $errors += "error toast test failed ($($ui.n))" }
}
# GFX-9: Vulkan beside OpenGL (shared texture and semaphores). The checked-in SPIR-V matches its sources; a machine
# without a ray tracing GPU reports "unsupported" and passes.
python tools/make_spirv.py --check
if ($LASTEXITCODE -ne 0) { $errors += 'Engine/RT SPIR-V headers are out of date: run tools/make_spirv.py' }
$log = Invoke-Editor 'Release' @{ BDG_RTX_TEST = '1' } 8
if ($log -notmatch 'rtx test: (unsupported \(.*\) ran=1|share=1 unsynced=1 resize=1 lost=1 again=1 messages=0 ran=1)' -or $log -notmatch 'rtx test: (unsupported|same=1 moved=1 surface=1 holes=1)') { $errors += 'Vulkan ray tracing test (GFX-9) failed' }
