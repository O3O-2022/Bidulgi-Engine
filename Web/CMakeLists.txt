# The web player (Emscripten / WebGL2). A separate CMake project on purpose: libraries are built once into their own folder and kept
# (tools/web/build.ps1 -Target ...), the engine sources join step by step (docs: Docs/architecture/web-export.md).
cmake_minimum_required(VERSION 3.24)
project(BidulgiWeb CXX C)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT EMSCRIPTEN)
  message(FATAL_ERROR "Web/ is built with Emscripten: tools/web/build.ps1")
endif()

include(FetchContent)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
  URL https://github.com/libsdl-org/SDL/releases/download/release-3.2.10/SDL3-3.2.10.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(SDL3)

# The engine's own sources, compiled for ES 3.0: RHI_GL.cpp switches on BDG_GLES (direct state access emulated in RHI/GlEsCompat.h).
set(ENG ${CMAKE_CURRENT_SOURCE_DIR}/../Engine)
add_executable(bidulgi_web main_web.cpp ${ENG}/RHI/RHI_GL.cpp ${ENG}/RHI/GlslEs.cpp ${ENG}/Core/Log.cpp)
target_include_directories(bidulgi_web PRIVATE ${ENG})
target_compile_definitions(bidulgi_web PRIVATE BDG_GLES=1)
target_link_libraries(bidulgi_web PRIVATE SDL3::SDL3)
target_link_options(bidulgi_web PRIVATE
  -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=64MB -sEXIT_RUNTIME=0 -sASSERTIONS=1)
set_target_properties(bidulgi_web PROPERTIES SUFFIX ".html")
