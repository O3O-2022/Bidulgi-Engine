cmake_minimum_required(VERSION 3.24)
project(BidulgiEngine VERSION 0.0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# Emscripten's libc++ includes less transitively than MSVC's: third-party C++ (Luau, Jolt, xatlas ...) relies on these (docs: Docs/architecture/web-export.md)
if(EMSCRIPTEN)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cstdlib>" "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cstring>"
                      "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include type_traits>" "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cmath>")
endif()

# ---- External: SDL3 (zlib) ----
include(FetchContent)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON  CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
  URL https://github.com/libsdl-org/SDL/releases/download/release-3.2.10/SDL3-3.2.10.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(SDL3)

# ---- External: FreeType (FreeType License, BSD-style) ??SDF glyph rendering ----
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
FetchContent_Declare(freetype
  URL https://github.com/freetype/freetype/archive/refs/tags/VER-2-13-3.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(freetype)
if(MSVC)
  target_compile_options(freetype PRIVATE /utf-8) # its sources contain UTF-8 comments
endif()

# ---- External: yyjson (MIT) ??JSON / JSONL reading and writing ----
set(YYJSON_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(yyjson
  URL https://github.com/ibireme/yyjson/archive/refs/tags/0.10.0.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(yyjson)

# ---- External: GLM (MIT) ??vector / matrix math, header-only (queue 2-0) ----
set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_LIBRARY OFF CACHE BOOL "" FORCE)
set(GLM_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glm
  URL https://github.com/g-truc/glm/archive/refs/tags/1.0.1.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(glm)

# ---- External: zstd (BSD) ---- compression of the packed game assets (.bpak, queue 7-4)
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "" FORCE)
set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zstd
  URL https://github.com/facebook/zstd/releases/download/v1.5.6/zstd-1.5.6.tar.gz
  SOURCE_SUBDIR build/cmake
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(zstd)

# ---- External: Luau (MIT) ??Lua scripts, sandboxed (queue 5-3) ----
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_WEB OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(luau
  URL https://github.com/luau-lang/luau/archive/refs/tags/0.680.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(luau)
if(MSVC) # third-party code: read as UTF-8, its own warnings are not ours
  foreach(t Luau.VM Luau.Compiler Luau.Ast Luau.Analysis Luau.EqSat Luau.CodeGen Luau.Config Luau.VM.Internals isocline)
    if(TARGET ${t})
      get_target_property(_ty ${t} TYPE)
      if(NOT _ty STREQUAL "INTERFACE_LIBRARY")
        target_compile_options(${t} PRIVATE /utf-8)
        if(BDG_ASAN) # Luau uses the STL: its containers must match the engine's ASan annotations (LNK2038)
          target_compile_options(${t} PRIVATE /fsanitize=address)
        endif()
      endif()
    endif()
  endforeach()
  foreach(t Luau.Analysis Luau.EqSat Luau.CodeGen Luau.Config isocline) # not used: kept out of the default build
    if(TARGET ${t})
      set_target_properties(${t} PROPERTIES EXCLUDE_FROM_ALL ON)
    endif()
  endforeach()
endif()

if(NOT EMSCRIPTEN) # the web build uses the browser's WebGL2 through Emscripten's GLES3 (BDG_GLES, RHI/GlEsCompat.h)
  find_package(OpenGL REQUIRED)
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# ---- AddressSanitizer build (CI job "asan"; queue 1-4c): cmake -B build-asan -DBDG_ASAN=ON ----
# Applies to the engine, editor and tests defined below (third-party code above is not instrumented).
option(BDG_ASAN "Build engine code with AddressSanitizer (MSVC /fsanitize=address)" OFF)
if(BDG_ASAN AND MSVC)
  foreach(flags CMAKE_C_FLAGS_DEBUG CMAKE_CXX_FLAGS_DEBUG)
    string(REGEX REPLACE "/RTC[1csu]+" "" ${flags} "${${flags}}") # run-time checks do not mix with ASan
  endforeach()
  add_compile_options(/fsanitize=address /Zi)
  add_link_options(/INCREMENTAL:NO /DEBUG)
  add_compile_definitions(BDG_ASAN=1)
endif()

# A PDB next to the Release executables: the freeze watchdog (Core/FreezeWatchdog) names functions from it, and a crash dump opens
# with symbols. The code is the same (the PDB is a separate file; /OPT:REF is the linker's default for Release anyway).
if(MSVC AND NOT BDG_ASAN)
  add_compile_options($<$<CONFIG:Release>:/Zi> $<$<CONFIG:Release>:/FS>)
  add_link_options($<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF>)
endif()

# ---- Reflection: Bidulgi Header Tool (queue 1-2) ----
# bdg_reflect(<target> <header>...): runs tools/bht/bht.py on each header (only when it or the tool changed)
# and adds <stem>.gen.cpp plus <target>_reflect.cpp, which defines bdg_reflect_register_<target>().
function(bdg_reflect target)
  set(decls "")
  set(calls "")
  foreach(header ${ARGN})
    get_filename_component(stem ${header} NAME_WE)
    string(MAKE_C_IDENTIFIER ${stem} id)
    set(out ${CMAKE_BINARY_DIR}/gen/${target}/${stem}.gen.cpp)
    add_custom_command(OUTPUT ${out}
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/bht/bht.py ${CMAKE_SOURCE_DIR}/${header} ${out} ${header}
      DEPENDS ${CMAKE_SOURCE_DIR}/${header} ${CMAKE_SOURCE_DIR}/tools/bht/bht.py
      COMMENT "bht ${header}" VERBATIM)
    target_sources(${target} PRIVATE ${out})
    string(APPEND decls "void bdg_reflect_register_${id}();\n")
    string(APPEND calls "  bdg_reflect_register_${id}();\n")
  endforeach()
  set(reg ${CMAKE_BINARY_DIR}/gen/${target}/${target}_reflect.cpp)
  file(CONFIGURE OUTPUT ${reg} CONTENT "// Generated by bdg_reflect() in CMakeLists.txt. Do not edit.\n${decls}void bdg_reflect_register_${target}() {\n${calls}}\n")
  target_sources(${target} PRIVATE ${reg})
endfunction()

# ---- External: glad (generated GL 4.5 core loader, vendored) ----
add_library(glad STATIC ThirdParty/glad/src/gl.c)
target_include_directories(glad PUBLIC ThirdParty/glad/include)
set_target_properties(glad PROPERTIES FOLDER ThirdParty)

# ---- External: stb_image_write (MIT / public domain, vendored single header) ??PNG compression ----
# miniaudio 0.11.26 (public domain / MIT-0): audio output, decoding, 3D sound, mixing (queue 6-3)
add_library(miniaudio STATIC ThirdParty/miniaudio/miniaudio.c)
target_include_directories(miniaudio SYSTEM PUBLIC ThirdParty/miniaudio)
target_compile_definitions(miniaudio PUBLIC MA_NO_ENCODING MA_NO_GENERATION)
if(MSVC)
  target_compile_options(miniaudio PRIVATE /W0)
endif()
add_library(stb INTERFACE)
target_include_directories(stb SYSTEM INTERFACE ThirdParty/stb)

# ---- External: cgltf (MIT, single header) and meshoptimizer (MIT) ----
add_library(cgltf INTERFACE)
target_include_directories(cgltf SYSTEM INTERFACE ThirdParty/cgltf)
file(GLOB MESHOPT_SOURCES ThirdParty/meshoptimizer/src/*.cpp)
add_library(meshoptimizer STATIC ${MESHOPT_SOURCES})
target_include_directories(meshoptimizer SYSTEM PUBLIC ThirdParty/meshoptimizer/src)
set_target_properties(meshoptimizer PROPERTIES FOLDER ThirdParty)
# ---- External: bc7enc + rgbcx (MIT / public domain): BC7, BC4, BC5 texture compression ----
add_library(bc7enc STATIC ThirdParty/bc7enc/bc7enc.cpp ThirdParty/bc7enc/rgbcx.cpp ThirdParty/bc7enc/bc7decomp.cpp)
target_include_directories(bc7enc SYSTEM PUBLIC ThirdParty/bc7enc)
if(MSVC)
  target_compile_options(bc7enc PRIVATE /W0)
endif()
set_target_properties(bc7enc PROPERTIES FOLDER ThirdParty)
# ---- External: xatlas (MIT): lightmap UV charts and packing (GI Tier 0-C) ----
add_library(xatlas STATIC ThirdParty/xatlas/xatlas.cpp)
target_include_directories(xatlas SYSTEM PUBLIC ThirdParty/xatlas)
if(MSVC)
  target_compile_options(xatlas PRIVATE /W0)
endif()
set_target_properties(xatlas PROPERTIES FOLDER ThirdParty)

# ---- External: ufbx (MIT / public domain): FBX and OBJ loading (queue E-5) ----
add_library(ufbx STATIC ThirdParty/ufbx/ufbx.c)
target_include_directories(ufbx SYSTEM PUBLIC ThirdParty/ufbx)
if(MSVC)
  target_compile_options(ufbx PRIVATE /W0)
endif()
set_target_properties(ufbx PROPERTIES FOLDER ThirdParty)

# ---- External: Jolt Physics 5.2.0 (MIT): 3D rigid bodies (queue 6-2, user approved 2026-11-25) ----
# Built with the engine's runtime (/MD) and flags; cross-platform determinism on (replays, rollback, tests).
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(CROSS_PLATFORM_DETERMINISTIC ON CACHE BOOL "" FORCE)
set(DOUBLE_PRECISION OFF CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)  # else Jolt exports _HAS_EXCEPTIONS=0 to the engine
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
FetchContent_Declare(JoltPhysics
  URL https://github.com/jrouwe/JoltPhysics/archive/refs/tags/v5.2.0.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR Build)
FetchContent_MakeAvailable(JoltPhysics)
set_target_properties(Jolt PROPERTIES FOLDER ThirdParty)

# ---- External: Box2D 3.1.0 (MIT): 2D rigid bodies (queue 6-2, user approved 2026-11-25) ----
set(BOX2D_SAMPLES OFF CACHE BOOL "" FORCE)
set(BOX2D_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(BOX2D_DOCS OFF CACHE BOOL "" FORCE)
set(BOX2D_PROFILE OFF CACHE BOOL "" FORCE)
set(BOX2D_VALIDATE OFF CACHE BOOL "" FORCE)
set(BOX2D_UNIT_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(box2d
  URL https://github.com/erincatto/box2d/archive/refs/tags/v3.1.0.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
if(EMSCRIPTEN) # Box2D's own CMakeLists has a syntax slip in its Emscripten branch: build the library from its sources here
  FetchContent_GetProperties(box2d)
  if(NOT box2d_POPULATED)
    FetchContent_Populate(box2d)
  endif()
  file(GLOB BOX2D_SOURCES ${box2d_SOURCE_DIR}/src/*.c)
  add_library(box2d STATIC ${BOX2D_SOURCES})
  target_include_directories(box2d PUBLIC ${box2d_SOURCE_DIR}/include PRIVATE ${box2d_SOURCE_DIR}/src)
  target_compile_definitions(box2d PRIVATE BOX2D_DISABLE_SIMD)
  target_compile_options(box2d PRIVATE -w)
  set_target_properties(box2d PROPERTIES C_STANDARD 17)
else()
FetchContent_MakeAvailable(box2d)
set_target_properties(box2d PROPERTIES FOLDER ThirdParty
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL") # Box2D asks for the static CRT; the engine uses the DLL one
endif()

# ENet 1.3.18 (MIT): reliable / unreliable UDP for multiplayer (round 7, Engine/Net). Built here from its sources
# (its own CMakeLists asks for an old CMake), warnings off: third-party C.
FetchContent_Declare(enet
  URL https://github.com/lsalzman/enet/archive/refs/tags/v1.3.18.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR _not_a_cmake_project)
FetchContent_MakeAvailable(enet)
add_library(enet STATIC ${enet_SOURCE_DIR}/callbacks.c ${enet_SOURCE_DIR}/compress.c ${enet_SOURCE_DIR}/host.c ${enet_SOURCE_DIR}/list.c
  ${enet_SOURCE_DIR}/packet.c ${enet_SOURCE_DIR}/peer.c ${enet_SOURCE_DIR}/protocol.c ${enet_SOURCE_DIR}/unix.c ${enet_SOURCE_DIR}/win32.c)
target_include_directories(enet PUBLIC ${enet_SOURCE_DIR}/include)
if(EMSCRIPTEN)
  target_compile_definitions(enet PRIVATE HAS_SOCKLEN_T=1)
endif()
target_compile_options(enet PRIVATE $<$<C_COMPILER_ID:MSVC>:/W0> $<$<NOT:$<C_COMPILER_ID:MSVC>>:-w>)
target_compile_definitions(enet PRIVATE $<$<C_COMPILER_ID:MSVC>:_WINSOCK_DEPRECATED_NO_WARNINGS _CRT_SECURE_NO_WARNINGS>)
if(WIN32)
  target_link_libraries(enet PUBLIC ws2_32 winmm)
endif()
set_target_properties(enet PROPERTIES FOLDER ThirdParty)

# ---- Engine (static lib; public boundary is the C API) ----
add_library(BidulgiEngine STATIC
  Engine/include/bdg/bdg_api.h
  Engine/Core/Log.h        Engine/Core/Log.cpp
  Engine/Core/Math.h       Engine/Core/Handle.h
  Engine/Core/Space.h      Engine/Core/Space.cpp
  Engine/Core/Crash.h      Engine/Core/Crash.cpp Engine/Core/FreezeWatchdog.h Engine/Core/FreezeWatchdog.cpp
  Engine/Core/Guard.h      Engine/Core/Guard.cpp
  Engine/Core/Reflection.h Engine/Core/Reflection.cpp
  Engine/Core/Command.h    Engine/Core/Command.cpp
  Engine/Scene/Scene.h     Engine/Scene/Scene.cpp
  Engine/Scene/SceneFile.h Engine/Scene/SceneFile.cpp Engine/Scene/Prefab.h Engine/Scene/Prefab.cpp Engine/Render3D/PostVolume.h Engine/Render3D/PostVolume.cpp Engine/Render3D/Water.h Engine/Render3D/Water.cpp Engine/Tools/Cli.h Engine/Tools/Cli.cpp Engine/Tools/WebServe.h Engine/Tools/WebServe.cpp Engine/Tools/Mcp.h Engine/Tools/Mcp.cpp Engine/Tools/LiveLink.h Engine/Tools/LiveLink.cpp Engine/Core/Expr.h Engine/Core/Expr.cpp Engine/Core/Utf8Path.h Engine/Core/Utf8Path.cpp Engine/Scene/DefaultScene.h Engine/Scene/DefaultScene.cpp Engine/Scene/LightingPresets.h Engine/Scene/LightingPresets.cpp Engine/Scene/GraphLibrary.h Engine/Scene/GraphLibrary.cpp Engine/Scene/CameraShake.h Engine/Scene/CameraShake.cpp Engine/Scene/SpriteAnimation.h Engine/Scene/SpriteAnimation.cpp Engine/Anim/Morph.h Engine/Anim/Morph.cpp Engine/Anim/CpuSkin.h Engine/Anim/CpuSkin.cpp Engine/Tilemap/TilemapData.h Engine/Tilemap/TilemapData.cpp Engine/Tilemap/TileTool.h Engine/Tilemap/TileTool.cpp
  Engine/Scripting/DotNetHost.h Engine/Scripting/DotNetHost.cpp Engine/Scripting/ScriptApi.h Engine/Scripting/ScriptApi.cpp Engine/Scripting/CSharpBindings.h Engine/Scripting/CSharpBindings.cpp Engine/Scripting/BehaviourRunner.h Engine/Scripting/BehaviourRunner.cpp Engine/Scripting/DataTable.h Engine/Scripting/DataTable.cpp Engine/Scripting/SaveGame.h Engine/Scripting/SaveGame.cpp
  Engine/Audio/Audio.h Engine/Audio/Audio.cpp Engine/Audio/AudioDsp.h Engine/Audio/AudioDsp.cpp Engine/Audio/AudioComponents.h Engine/Audio/AudioRunner.h Engine/Audio/AudioRunner.cpp
  Engine/GameUI/GameUI.h Engine/GameUI/GameUI.cpp Engine/GameUI/GameUIComponents.h Engine/GameUI/UIRuntime.h Engine/GameUI/UIRuntime.cpp Engine/GameUI/UIStyle.h Engine/GameUI/UIStyle.cpp Engine/GameUI/UIPaint.h Engine/GameUI/UIPaint.cpp Engine/GameUI/UIWidgets.cpp Engine/GameUI/UIMenus.cpp Engine/GameUI/UIParts.h Engine/GameUI/UIParts.cpp
  Engine/Graph/Graph.h Engine/Graph/Graph.cpp Engine/Graph/GraphRunner.h Engine/Graph/GraphRunner.cpp Engine/Graph/GraphTrace.h Engine/Graph/GraphTrace.cpp Engine/Graph/GraphText.h Engine/Graph/GraphText.cpp Engine/Debug/DebugDraw.h Engine/Debug/DebugDraw.cpp Engine/Runtime/RuntimeDebug.h Engine/Runtime/RuntimeDebug.cpp Engine/Runtime/RuntimeStatePanel.h Engine/Runtime/PackagesPanel.h Engine/Runtime/PackagesPanel.cpp Engine/Runtime/RuntimeStatePanel.cpp Engine/Runtime/ProfilerStats.h Engine/Runtime/ProfilerStats.cpp Engine/Scripting/GameSettings.h Engine/Scripting/GameSettings.cpp Engine/Scripting/LuaRunner.h Engine/Scripting/LuaRunner.cpp Engine/Scripting/LuaPrelude.cpp Engine/Scripting/LuaComponents.h Engine/Scripting/NativeModule.h Engine/Scripting/NativeModule.cpp Engine/Scripting/NativeBuild.h Engine/Scripting/NativeBuild.cpp Engine/include/bdg/bdg_module.h Engine/include/bdg/game.h
  Engine/Graph/GraphComponents.h Engine/Graph/GraphDoc.h Engine/Graph/GraphDoc.cpp Engine/Graph/GraphRoute.h Engine/Graph/GraphRoute.cpp
  Engine/Net/Transport.h Engine/Net/Transport.cpp Engine/Net/NetCodec.h Engine/Net/NetCodec.cpp Engine/Net/NetWorld.h Engine/Net/NetWorld.cpp Engine/Net/NetComponents.h Engine/Net/PlaySession.h Engine/Net/PlaySession.cpp
  Engine/Packages/Semver.h Engine/Packages/Semver.cpp Engine/Packages/ContentHash.h Engine/Packages/ContentHash.cpp Engine/Packages/LayeredFs.h Engine/Packages/LayeredFs.cpp Engine/Packages/Packages.h Engine/Packages/Packages.cpp
  Engine/Tasks/GameTasks.h Engine/Tasks/GameTasks.cpp Engine/Tasks/Jobs.h Engine/Tasks/Jobs.cpp Engine/Tasks/BTask.h
  Engine/Spline/SplineComponents.h Engine/Spline/SplineCurve.h Engine/Spline/SplineCurve.cpp Engine/Spline/SplineTool.h Engine/Spline/SplineTool.cpp
  Engine/Terrain/TerrainData.h Engine/Terrain/TerrainData.cpp Engine/Terrain/TerrainComponents.h Engine/Terrain/TerrainView.h Engine/Terrain/TerrainView.cpp Engine/Terrain/TerrainTool.h Engine/Terrain/TerrainTool.cpp Engine/Terrain/TerrainPhysics.cpp
  Engine/VFX/VfxAsset.h Engine/VFX/VfxAsset.cpp Engine/VFX/VfxWorld.h Engine/VFX/VfxWorld.cpp Engine/VFX/VfxRender.h Engine/VFX/VfxRender.cpp Engine/VFX/VfxComponents.h Engine/VFX/VfxGpu.h Engine/VFX/VfxGraph.h Engine/VFX/VfxGraph.cpp Engine/VFX/VfxGraphDoc.h Engine/VFX/VfxGraphDoc.cpp
  Engine/Build/Pak.h Engine/Build/Pak.cpp Engine/Build/Templates.h Engine/Build/Templates.cpp Engine/Project/EngineVersions.h Engine/Project/EngineVersions.cpp Engine/Project/Projects.h Engine/Project/Projects.cpp Engine/Build/Build.h Engine/Build/Build.cpp Engine/Build/Player.cpp
  Engine/Project/ProjectSettings.h Engine/Project/ProjectSettings.cpp Engine/Runtime/ProjectSettingsPanel.h Engine/Runtime/ProjectSettingsPanel.cpp
  Engine/Assets/AssetDatabase.h Engine/Assets/AssetDatabase.cpp
  Engine/Assets/Thumbnails.h Engine/Assets/Thumbnails.cpp
  Engine/Assets/GltfImport.h Engine/Assets/GltfImport.cpp Engine/Assets/ModelImport.h Engine/Assets/ModelImport.cpp
  Engine/Anim/Skeleton.h Engine/Anim/Skeleton.cpp Engine/Anim/AnimGraph.h Engine/Anim/AnimGraph.cpp Engine/Anim/AnimationSystem.h Engine/Anim/AnimationSystem.cpp Engine/Anim/TestRig.h Engine/Anim/TestRig.cpp Engine/Anim/IK.h Engine/Anim/IK.cpp Engine/Anim/RagdollSetup.h Engine/Anim/RagdollSetup.cpp Engine/Anim/SpringBones.h Engine/Anim/SpringBones.cpp Engine/Anim/AnimEdit.h Engine/Anim/AnimEdit.cpp Engine/Anim/Montage.h Engine/Anim/Montage.cpp Engine/Anim/AnimAssets.h Engine/Anim/AnimAssets.cpp Engine/Anim/NotifyRunner.h Engine/Anim/NotifyRunner.cpp Engine/Sequencer/Sequence.h Engine/Sequencer/Sequence.cpp Engine/Sequencer/SequencePlayback.h Engine/Sequencer/SequencePlayback.cpp Engine/Sequencer/SequenceComponents.h
  Engine/Assets/TextureCooker.h Engine/Assets/TextureCooker.cpp
  Engine/Assets/AssetRefs.h Engine/Assets/AssetRefs.cpp Engine/Assets/AssetImport.h Engine/Assets/AssetImport.cpp Engine/Runtime/AssetPreviews.h Engine/Runtime/AssetPreviews.cpp Engine/Assets/MaterialFile.h Engine/Assets/MaterialFile.cpp
  Engine/Scene/Components.h Engine/Scene/SampleComponents.h
  Engine/Platform/Window.h Engine/Platform/Window.cpp
  Engine/Platform/Accessibility.h Engine/Platform/Accessibility_Win.cpp
  Engine/RHI/RHI.h         Engine/RHI/RHI_GL.cpp Engine/RHI/RHI_GL_Interop.cpp Engine/RHI/GlslEs.cpp Engine/RHI/GlslEs.h
  Engine/RT/VulkanRT.h     Engine/RT/VulkanRT.cpp Engine/RT/VulkanRTImpl.h Engine/RT/VulkanRTScene.cpp Engine/RT/VulkanRTReflect.cpp
  Engine/Render2D/Batch2D.h Engine/Render2D/Batch2D.cpp
  Engine/Render2D/SpriteRenderer.h Engine/Render2D/SpriteRenderer.cpp
  Engine/Render3D/MeshGen.h Engine/Render3D/MeshGen.cpp
  Engine/Render3D/MaterialGraph.h Engine/Render3D/MaterialGraph.cpp Engine/Render3D/MaterialGraphDoc.h Engine/Render3D/MaterialGraphDoc.cpp Engine/Render3D/Renderer3D.h Engine/Render3D/Renderer3D.cpp
  Engine/Render3D/Quality.h Engine/Render3D/Quality.cpp
  Engine/Render3D/Culling.h Engine/Render3D/Culling.cpp
  Engine/Render3D/Benchmark.h Engine/Render3D/Benchmark.cpp
  Engine/Render3D/ReferenceBoard.h Engine/Render3D/ReferenceBoard.cpp
  Engine/Render3D/RayScene.h Engine/Render3D/RayScene.cpp Engine/Render3D/DynamicGI.h Engine/Render3D/DynamicGI.cpp Engine/Render3D/RtReflect.h Engine/Render3D/RtReflect.cpp Engine/Render3D/GpuShadowCull.h Engine/Render3D/GpuShadowCull.cpp Engine/Render3D/RtDenoise.h Engine/Render3D/RtDenoise.cpp
  Engine/Render3D/ColorGrading.h Engine/Render3D/ColorGrading.cpp
  Engine/Render3D/Lightmap.h Engine/Render3D/Lightmap.cpp Engine/Render3D/GICache.cpp
  Engine/Text/Font.h       Engine/Text/Font.cpp
  Engine/Core/Image.h      Engine/Core/Image.cpp
  Engine/Core/DDS.h        Engine/Core/DDS.cpp
  Engine/Core/ImageCompare.h Engine/Core/ImageCompare.cpp
  Engine/UI/Theme.h        Engine/UI/Theme.cpp
  Engine/UI/EditorNames.h  Engine/UI/EditorNames.cpp
  Engine/UI/UI.h           Engine/UI/UI.cpp
  Engine/UI/IconAtlas.h    Engine/UI/IconAtlas.cpp
  Engine/UI/Dock.h         Engine/UI/Dock.cpp
  Engine/UI/Shortcuts.h    Engine/UI/Shortcuts.cpp
  Engine/Runtime/Screens.h Engine/Runtime/Screens.cpp
  Engine/Runtime/EditorModel.h Engine/Runtime/EditorModel.cpp Engine/Runtime/ProjectPanel.cpp
  Engine/Runtime/SceneView.h Engine/Runtime/SceneView.cpp Engine/Runtime/SceneViewToolbar.cpp Engine/Runtime/SceneViewQuickBar.cpp Engine/Runtime/DropGuide.h Engine/Runtime/DropGuide.cpp Engine/Runtime/GitStatus.h Engine/Runtime/GitStatus.cpp Engine/Runtime/VideoWriter.h Engine/Runtime/VideoWriter.cpp
  Engine/Runtime/UIDesigner.h Engine/Runtime/UIDesigner.cpp Engine/Runtime/UIViews.h Engine/Runtime/UIViews.cpp Engine/Runtime/NodeStyle.h Engine/Runtime/NodeStyle.cpp Engine/Runtime/GraphEditor.h Engine/Runtime/GraphEditor.cpp Engine/Runtime/GraphEditorLive.cpp Engine/Runtime/GraphEditorBuild.cpp Engine/Runtime/GraphEditorPreview.cpp Engine/Runtime/GraphEditorDetails.cpp Engine/Runtime/GraphEditorFunctions.cpp Engine/Runtime/GraphSentencePanel.h Engine/Runtime/GraphSentencePanel.cpp Engine/Runtime/AnimEditor.h Engine/Runtime/AnimEditor.cpp Engine/Runtime/SequencerEditor.h Engine/Runtime/SequencerEditor.cpp Engine/Runtime/VfxEditor.h Engine/Runtime/VfxEditor.cpp Engine/Runtime/AnimGraphEditor.h Engine/Runtime/AnimGraphEditor.cpp
  Engine/Runtime/ConsoleView.h Engine/Runtime/ConsoleView.cpp
  Engine/Runtime/Gizmo.h Engine/Runtime/Gizmo.cpp Engine/Runtime/Snapping.h Engine/Runtime/Snapping.cpp Engine/Runtime/PlayMode.h Engine/Runtime/PlayMode.cpp Engine/Runtime/Budget.h Engine/Runtime/Budget.cpp
  Engine/Runtime/MaterialLibrary.h Engine/Runtime/MaterialLibrary.cpp
  Engine/Input/InputActions.h Engine/Input/InputActions.cpp Engine/Input/GameInput.h Engine/Input/GameInput.cpp Engine/Platform/Gamepad.h Engine/Platform/Gamepad.cpp
  Engine/Physics/Physics.h Engine/Physics/PhysicsJolt.cpp Engine/Physics/PhysicsBox2D.cpp Engine/Physics/PhysicsWorld.h Engine/Physics/PhysicsWorld.cpp
  Engine/Runtime/HubScreen.h Engine/Runtime/HubScreen.cpp Engine/Runtime/Tutorial.h Engine/Runtime/Tutorial.cpp Engine/Runtime/Problems.h Engine/Runtime/Problems.cpp Engine/Runtime/AiPanel.h Engine/Runtime/AiPanel.cpp Engine/Runtime/ProblemsPanel.h Engine/Runtime/ProblemsPanel.cpp Engine/Runtime/PyTools.h Engine/Runtime/PyTools.cpp Engine/Runtime/GuidePanel.h Engine/Runtime/GuidePanel.cpp Engine/Runtime/GraphHistoryPanel.h Engine/Runtime/GraphHistoryPanel.cpp
  Engine/AI/NavMesh.h Engine/AI/NavMesh.cpp Engine/AI/NavCrowd.h Engine/AI/NavCrowd.cpp Engine/AI/NavComponents.h Engine/AI/NavWorld.h Engine/AI/NavWorld.cpp Engine/AI/NavView.h Engine/AI/NavView.cpp
  Engine/AI/BehaviorTree.h Engine/AI/BehaviorTree.cpp Engine/AI/BtComponents.h Engine/AI/BtWorld.h Engine/AI/BtWorld.cpp Engine/AI/BtGraphDoc.h Engine/AI/BtGraphDoc.cpp
  Engine/AI/Perception.h Engine/AI/Perception.cpp Engine/AI/AiComponents.h Engine/AI/SenseWorld.h Engine/AI/SenseWorld.cpp
  Engine/GameUI/OnGui.h Engine/GameUI/OnGui.cpp
  Engine/Render3D/LodBuilder.h Engine/Render3D/LodBuilder.cpp Engine/Runtime/ModelLoader.h Engine/Runtime/ModelLoader.cpp
  Engine/Runtime/Engine.cpp)
if(EMSCRIPTEN)
  # Web player: what is Windows-only or editor-only stays out; the stand-ins are in Platform/WebStubs.cpp (docs: Docs/architecture/web-export.md)
  get_target_property(_srcs BidulgiEngine SOURCES)
  set(_web_skip Core/Guard.cpp Core/Crash.cpp Core/FreezeWatchdog.cpp Tools/Cli.cpp Tools/WebServe.cpp Tools/LiveLink.cpp Runtime/PackagesPanel.cpp
      Scripting/NativeModule.cpp Scripting/NativeBuild.cpp Platform/Accessibility_Win.cpp Runtime/ProjectPanel.cpp Runtime/Engine.cpp
      Assets/Thumbnails.cpp Project/EngineVersions.cpp Build/Build.cpp RT/VulkanRT.cpp RT/VulkanRTScene.cpp RT/VulkanRTReflect.cpp) # no Vulkan on the web
  list(TRANSFORM _web_skip PREPEND "Engine/")
  foreach(f ${_web_skip})
    list(REMOVE_ITEM _srcs ${f})
  endforeach()
  set_property(TARGET BidulgiEngine PROPERTY SOURCES ${_srcs} Engine/Platform/WebStubs.cpp)
  target_compile_options(BidulgiEngine PRIVATE "SHELL:-include ${CMAKE_SOURCE_DIR}/Engine/Platform/WebCompat.h")
endif()
target_include_directories(BidulgiEngine PUBLIC Engine/include PRIVATE Engine ${CMAKE_SOURCE_DIR})
if(NOT EMSCRIPTEN) # ray tracing (GFX-9): Vulkan's headers only, from SDL's sources; vulkan-1.dll is loaded at run time
  target_include_directories(BidulgiEngine SYSTEM PRIVATE ${sdl3_SOURCE_DIR}/src/video/khronos)
endif()
bdg_reflect(BidulgiEngine Engine/Scene/Components.h Engine/Scene/SampleComponents.h Engine/Project/ProjectSettings.h Engine/Audio/AudioComponents.h Engine/GameUI/GameUIComponents.h Engine/VFX/VfxComponents.h Engine/Terrain/TerrainComponents.h Engine/Net/NetComponents.h Engine/Graph/GraphComponents.h Engine/Sequencer/SequenceComponents.h Engine/Scripting/LuaComponents.h Engine/Spline/SplineComponents.h Engine/AI/NavComponents.h Engine/AI/BtComponents.h Engine/AI/AiComponents.h)
target_link_libraries(BidulgiEngine PRIVATE libzstd_static miniaudio SDL3::SDL3-static glad stb cgltf meshoptimizer bc7enc xatlas ufbx Jolt box2d enet glm::glm freetype yyjson Luau.VM Luau.Compiler $<$<NOT:$<BOOL:${EMSCRIPTEN}>>:OpenGL::GL> $<$<PLATFORM_ID:Windows>:psapi> $<$<PLATFORM_ID:Windows>:dbghelp> $<$<PLATFORM_ID:Windows>:uiautomationcore> $<$<PLATFORM_ID:Windows>:comctl32> $<$<PLATFORM_ID:Windows>:mfplat> $<$<PLATFORM_ID:Windows>:mfreadwrite> $<$<PLATFORM_ID:Windows>:mfuuid>)
target_compile_definitions(BidulgiEngine PRIVATE $<$<CONFIG:Debug>:BDG_DEBUG=1> $<$<C_COMPILER_ID:MSVC>:_CRT_SECURE_NO_WARNINGS>)

# ---- Web player (Emscripten, docs: Docs/architecture/web-export.md): the engine runtime + Player/main.cpp; nothing else is built ----
if(EMSCRIPTEN)
  target_compile_definitions(BidulgiEngine PUBLIC BDG_GLES=1 BDG_WEB=1)
  add_executable(bidulgi_player Player/main.cpp)
  target_link_libraries(bidulgi_player PRIVATE BidulgiEngine)
  target_link_options(bidulgi_player PRIVATE -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sFULL_ES3=1 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=128MB
    -lidbfs.js -sEXIT_RUNTIME=0 -sASSERTIONS=1 -sFORCE_FILESYSTEM=1 -sSTACK_SIZE=1MB -sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=262144)
  # the game UI font, where Player.cpp looks for it (Fonts/ next to the exe; the browser's exe dir is /)
  target_link_options(bidulgi_player PRIVATE "SHELL:--preload-file ${CMAKE_CURRENT_SOURCE_DIR}/Assets/Fonts/Pretendard-Regular.otf@/Fonts/Pretendard-Regular.otf")
  target_link_options(bidulgi_player PRIVATE "SHELL:--shell-file ${CMAKE_CURRENT_SOURCE_DIR}/tools/web/shell.html")
  set_property(TARGET bidulgi_player APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/web/shell.html) # a page change relinks
  if(BDG_WEB_PAK) # the packed game (bdg build, Content/game.bpak) goes into the page's virtual file system
    target_link_options(bidulgi_player PRIVATE "SHELL:--preload-file ${BDG_WEB_PAK}@/Content/game.bpak")
  endif()
  set_target_properties(bidulgi_player PROPERTIES SUFFIX ".html")
  return()
endif()

# ---- Editor executable (empty window for now) ----
configure_file(Editor/app.rc.in ${CMAKE_BINARY_DIR}/app.rc @ONLY)
add_executable(BidulgiEditor Editor/main.cpp Editor/alloc_hook.cpp ${CMAKE_BINARY_DIR}/app.rc $<$<PLATFORM_ID:Windows>:${CMAKE_SOURCE_DIR}/Editor/utf8.manifest>)
target_link_libraries(BidulgiEditor PRIVATE BidulgiEngine)
# `bdg` command line (queue 2-7): console tool over the same engine library
add_executable(bdg tools/bdg/main.cpp $<$<PLATFORM_ID:Windows>:${CMAKE_SOURCE_DIR}/Editor/utf8.manifest>)
target_link_libraries(bdg PRIVATE BidulgiEngine)
# Game player (queue 7-4): runs a built game (no editor UI); `bdg build` copies it into the build folder
add_executable(BidulgiPlayer Player/main.cpp Editor/alloc_hook.cpp ${CMAKE_BINARY_DIR}/app.rc $<$<PLATFORM_ID:Windows>:${CMAKE_SOURCE_DIR}/Editor/utf8.manifest>)
target_link_libraries(BidulgiPlayer PRIVATE BidulgiEngine)
add_dependencies(bdg BidulgiPlayer)

if(MSVC)
  target_compile_options(BidulgiEngine PRIVATE /W4 /utf-8 /bigobj) # Engine.cpp with ASan has more sections than a normal .obj holds (C1128)
  target_compile_options(BidulgiEditor PRIVATE /W4 /utf-8)
  target_compile_options(bdg PRIVATE /W4 /utf-8)
  target_compile_options(BidulgiPlayer PRIVATE /W4 /utf-8)
  target_link_options(BidulgiPlayer PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
  # Double-click opens a window only (no console). main() stays the entry point.
  target_link_options(BidulgiEditor PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
endif()

# Python editor tools (5-4): the module projects import, beside the editor
add_custom_command(TARGET BidulgiEditor POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:BidulgiEditor>/python ${CMAKE_SOURCE_DIR}/Bin/python
  COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/Engine/Python/bdg.py $<TARGET_FILE_DIR:BidulgiEditor>/python/
  COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/Engine/Python/bdg.py ${CMAKE_SOURCE_DIR}/Bin/python/)

# Copy the built editor to Bin/ so it can be opened directly.
add_custom_command(TARGET BidulgiEditor POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_SOURCE_DIR}/Bin
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:BidulgiEditor> ${CMAKE_SOURCE_DIR}/Bin/)
add_custom_command(TARGET bdg POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_SOURCE_DIR}/Bin
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:bdg> ${CMAKE_SOURCE_DIR}/Bin/)
add_custom_command(TARGET BidulgiPlayer POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_SOURCE_DIR}/Bin
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:BidulgiPlayer> ${CMAKE_SOURCE_DIR}/Bin/)
# game templates (bdg new --template fps): next to bdg.exe in the build folder and in Bin/
add_custom_command(TARGET bdg POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/Templates $<TARGET_FILE_DIR:bdg>/Templates
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/Templates ${CMAKE_SOURCE_DIR}/Bin/Templates
  # the game UI font (7-3): bdg build ships it with the game
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/Assets/Fonts $<TARGET_FILE_DIR:bdg>/Fonts)

# ---- C# scripting (queue 4-1): Bidulgi.Scripting.dll into <exe folder>/Managed ----
# The component classes come from reflection: bdg writes Bindings.g.cs, then `dotnet build` compiles the assembly.
# Without the .NET SDK the engine still builds; C# scripting then reports that the assembly is missing.
find_program(BDG_DOTNET dotnet)
if(BDG_DOTNET)
  set(BDG_BINDINGS ${CMAKE_BINARY_DIR}/Generated/Bindings.g.cs)
  file(GLOB BDG_SCRIPTING_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/Scripting/Bidulgi.Scripting/*.cs ${CMAKE_SOURCE_DIR}/Scripting/Bidulgi.Scripting/*.csproj)
  # bdg rewrites Bindings.g.cs only when the text changed, so the C# build reruns only for real API changes
  add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/Generated/Bindings.stamp BYPRODUCTS ${BDG_BINDINGS}
    COMMAND $<TARGET_FILE:bdg> csharp-bindings ${BDG_BINDINGS}
    COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_BINARY_DIR}/Generated/Bindings.stamp
    DEPENDS bdg
    COMMENT "C# bindings from reflection")
  set(BDG_MANAGED_DLL ${CMAKE_BINARY_DIR}/$<CONFIG>/Managed/Bidulgi.Scripting.dll)
  add_custom_command(OUTPUT ${BDG_MANAGED_DLL}
    COMMAND ${BDG_DOTNET} build ${CMAKE_SOURCE_DIR}/Scripting/Bidulgi.Scripting/Bidulgi.Scripting.csproj -c $<CONFIG> --nologo -v:q
            -o ${CMAKE_BINARY_DIR}/$<CONFIG>/Managed -p:BdgBindings=${BDG_BINDINGS}
    COMMAND ${CMAKE_COMMAND} -E touch ${BDG_MANAGED_DLL}
    # the stamp (a real OUTPUT) orders this after bdg in a clean build; Visual Studio does not order rules by BYPRODUCTS
    DEPENDS ${CMAKE_BINARY_DIR}/Generated/Bindings.stamp ${BDG_BINDINGS} ${BDG_SCRIPTING_SOURCES}
    COMMENT "Bidulgi.Scripting.dll (dotnet build)")
  # Sample Behaviours (4-2): a game-style script assembly built against the one above (also the lifecycle tests)
  set(BDG_SAMPLES_DLL ${CMAKE_BINARY_DIR}/$<CONFIG>/Managed/Bidulgi.Samples.dll)
  file(GLOB BDG_SAMPLES_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/Scripting/Bidulgi.Samples/*.cs ${CMAKE_SOURCE_DIR}/Scripting/Bidulgi.Samples/*.csproj)
  add_custom_command(OUTPUT ${BDG_SAMPLES_DLL}
    COMMAND ${BDG_DOTNET} build ${CMAKE_SOURCE_DIR}/Scripting/Bidulgi.Samples/Bidulgi.Samples.csproj -c $<CONFIG> --nologo -v:q
            -o ${CMAKE_BINARY_DIR}/$<CONFIG>/Managed -p:BdgManaged=${CMAKE_BINARY_DIR}/$<CONFIG>/Managed
    COMMAND ${CMAKE_COMMAND} -E touch ${BDG_SAMPLES_DLL}
    DEPENDS ${BDG_MANAGED_DLL} ${BDG_SAMPLES_SOURCES}
    COMMENT "Bidulgi.Samples.dll (dotnet build)")
  # The same samples built with HOTRELOAD_V2 (a changed Spinner): the hot reload test swaps it in while playing (4-4)
  set(BDG_SAMPLES_V2_DLL ${CMAKE_BINARY_DIR}/$<CONFIG>/Managed/HotReloadV2/Bidulgi.Samples.dll)
  add_custom_command(OUTPUT ${BDG_SAMPLES_V2_DLL}
    COMMAND ${BDG_DOTNET} build ${CMAKE_SOURCE_DIR}/Scripting/Bidulgi.Samples/Bidulgi.Samples.csproj -c $<CONFIG> --nologo -v:q
            -o ${CMAKE_BINARY_DIR}/$<CONFIG>/Managed/HotReloadV2 -p:BdgManaged=${CMAKE_BINARY_DIR}/$<CONFIG>/Managed
            -p:DefineConstants=HOTRELOAD_V2 -p:IntermediateOutputPath=obj/v2/$<CONFIG>/
    COMMAND ${CMAKE_COMMAND} -E touch ${BDG_SAMPLES_V2_DLL}
    DEPENDS ${BDG_SAMPLES_DLL} ${BDG_SAMPLES_SOURCES}
    COMMENT "Bidulgi.Samples.dll, hot reload variant (dotnet build)")
  add_custom_target(BidulgiScripting ALL DEPENDS ${CMAKE_BINARY_DIR}/Generated/Bindings.stamp ${BDG_MANAGED_DLL} ${BDG_SAMPLES_DLL} ${BDG_SAMPLES_V2_DLL})
  add_dependencies(BidulgiEditor BidulgiScripting)
  add_custom_command(TARGET BidulgiEditor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_BINARY_DIR}/$<CONFIG>/Managed ${CMAKE_SOURCE_DIR}/Bin/Managed)
else()
  message(WARNING "dotnet not found: C# scripting (Bidulgi.Scripting.dll) is not built")
endif()

# ---- Unit tests (console): build/<Config>/BidulgiTests.exe, also `ctest -C Release` ----
enable_testing()
add_executable(BidulgiTests # one file per line: branches that add tests then merge without a conflict
  Tests/TestMain.cpp
  Tests/ProjectHubTests.cpp
  Tests/SplineTests.cpp
  Tests/NavTests.cpp
  Tests/BehaviorTreeTests.cpp
  Tests/PerceptionTests.cpp
  Tests/OnGuiTests.cpp
  Tests/LodBuilderTests.cpp
  Tests/ModelLoaderTests.cpp
  Tests/TaskTests.cpp
  Tests/PackageTests.cpp
  Tests/ReflectionTests.cpp
  Tests/CommandTests.cpp
  Tests/HandleTests.cpp
  Tests/FaultTests.cpp
  Tests/FuzzTests.cpp
  Tests/ShortcutTests.cpp
  Tests/DeterminismTests.cpp
  Tests/SpaceTests.cpp
  Tests/SceneTests.cpp
  Tests/SceneFileTests.cpp
  Tests/AssetTests.cpp
  Tests/IconTests.cpp
  Tests/InspectorTests.cpp
  Tests/RenderTests.cpp
  Tests/MaterialTests.cpp
  Tests/ThemeTests.cpp
  Tests/ExprTests.cpp
  Tests/PostVolumeTests.cpp
  Tests/WaterTests.cpp
  Tests/CliTests.cpp
  Tests/GraphLibraryTests.cpp
  Tests/GraphTests.cpp
  Tests/UIRuntimeTests.cpp
  Tests/SettingsTests.cpp
  Tests/DebugDrawTests.cpp
  Tests/RuntimeDebugTests.cpp
  Tests/LuaTests.cpp
  Tests/AnimEditTests.cpp
  Tests/SequencerTests.cpp
  Tests/AnimGraphTests.cpp
  Tests/CameraShakeTests.cpp
  Tests/ScriptingTests.cpp
  Tests/PhysicsTests.cpp
  Tests/TilemapTests.cpp
  Tests/MorphTests.cpp
  Tests/InputTests.cpp
  Tests/BuildTests.cpp
  Tests/LightingTests.cpp
  Tests/AudioTests.cpp
  Tests/PrefabTests.cpp
  Tests/GameUITests.cpp
  Tests/AnimationTests.cpp
  Tests/IKTests.cpp
  Tests/PhysAnimTests.cpp
  Tests/GameApiTests.cpp
  Tests/GITier1Tests.cpp
  Tests/DDSTests.cpp
  Tests/VfxTests.cpp
  Tests/TerrainTests.cpp
  Tests/NetTests.cpp
  Tests/NetWorldTests.cpp
  Tests/McpTests.cpp
  Tests/ThemeContrastTests.cpp
  Tests/NativeModuleTests.cpp
  Tests/ProblemTests.cpp
  Tests/GuideTests.cpp
  Tests/GraphTraceTests.cpp
  Tests/GraphRunnerOld.cpp
  Tests/GraphPerfTests.cpp
  Tests/GraphBuildTests.cpp
  Tests/GraphTextTests.cpp
  Tests/EngineVersionTests.cpp
  Tests/MaterialGraphTests.cpp
  Tests/MaterialGraphDocTests.cpp
  Tests/GlslEsTests.cpp
  Tests/WebBuildTests.cpp
  Tests/bdg_test.h
  Tests/BTestComponent.h
  $<$<PLATFORM_ID:Windows>:${CMAKE_SOURCE_DIR}/Editor/utf8.manifest>
  Tests/MaterialBodyTests.cpp)
# 4-6: game C++ modules the tests load (only the SDK headers, no engine library), one DLL per test version
foreach(v 1 2 3 4 5)
  add_library(BdgTestModule${v} SHARED Tests/NativeTestModule.cpp)
  target_include_directories(BdgTestModule${v} PRIVATE Engine/include)
  target_compile_definitions(BdgTestModule${v} PRIVATE BDG_TEST_VERSION=${v})
  if(MSVC)
    target_compile_options(BdgTestModule${v} PRIVATE /W4 /utf-8)
  endif()
  set_target_properties(BdgTestModule${v} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/TestModules")
  add_dependencies(BidulgiTests BdgTestModule${v})
endforeach()
target_compile_definitions(BidulgiTests PRIVATE BDG_TEST_MODULE_DIR="${CMAKE_BINARY_DIR}/TestModules/$<CONFIG>")
add_dependencies(BidulgiTests BidulgiPlayer) # the 7-4 build test packs the player exe found next to the tests
bdg_reflect(BidulgiTests Tests/BTestComponent.h)
target_include_directories(BidulgiTests PRIVATE ${CMAKE_SOURCE_DIR} Engine)
target_link_libraries(BidulgiTests PRIVATE BidulgiEngine glm::glm yyjson) # yyjson: GX-P reference runner (Tests/GraphRunnerOld.cpp)
if(MSVC)
  target_compile_options(BidulgiTests PRIVATE /W4 /utf-8)
  target_compile_definitions(BidulgiTests PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
# Test data in the source tree (render reference scene, queue 3-8).
target_compile_definitions(BidulgiTests PRIVATE BDG_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(BDG_DOTNET AND NOT BDG_ASAN) # CoreCLR is not loaded into an AddressSanitizer process
  add_dependencies(BidulgiTests BidulgiScripting)
  target_compile_definitions(BidulgiTests PRIVATE BDG_HAS_DOTNET=1)
endif()
add_test(NAME unit COMMAND BidulgiTests)
