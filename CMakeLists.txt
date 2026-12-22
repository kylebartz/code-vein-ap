cmake_minimum_required(VERSION 3.25)
project(code-vein-ap VERSION 0.1.0 LANGUAGES C CXX)

if(NOT WIN32)
  message(FATAL_ERROR "code-vein-ap is a Windows DLL: use the msvc or cross preset")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# static CRT: the DLLs depend on nothing the game folder doesn't already have
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# game-mod-libs: its hot-reload library (the contract the mod exports, gml::mod, and the host that
# loads the mod and reloads it while the game runs, for development installs) and its Archipelago
# client (gml::archipelago). To work on both projects at once, configure with
# -DFETCHCONTENT_SOURCE_DIR_GAME-MOD-LIBS=<your checkout>.
include(FetchContent)
FetchContent_Declare(game-mod-libs
  GIT_REPOSITORY https://github.com/kylebartz/game-mod-libs.git
  GIT_TAG 5bfc8e3a2946a99c7098ee058889134eb94b6219)
set(GML_HOT_RELOAD ON)
set(GML_ARCHIPELAGO ON)
FetchContent_MakeAvailable(game-mod-libs)

add_library(code-vein-ap SHARED src/mod.cpp src/build/build.cpp src/build/scan.cpp)
target_include_directories(code-vein-ap PRIVATE src)
target_link_libraries(code-vein-ap PRIVATE gml::mod)
target_compile_definitions(code-vein-ap PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE
  CVAP_VERSION="${PROJECT_VERSION}"
)
target_compile_options(code-vein-ap PRIVATE /W4 /utf-8)

# `cmake --install` lays files out as they go into the game folder (the stage). For development,
# Ultimate ASI Loader (installed separately, e.g. as winmm.dll) loads scripts/hot-reload-host.asi,
# which loads code-vein-ap.dll. The loader only loads .asi files, so it never loads the mod
# directly. Release builds (the *-release presets) leave the host out: it is a development tool,
# with a command port any local program can use.
option(CODE_VEIN_AP_DEV "Install the hot-reload host and debug symbols (development builds)" ON)
set(scripts_dir CodeVein/Binaries/Win64/scripts)
install(FILES $<TARGET_FILE:code-vein-ap> DESTINATION ${scripts_dir})
if(CODE_VEIN_AP_DEV)
  install(FILES $<TARGET_PDB_FILE:code-vein-ap> DESTINATION ${scripts_dir} OPTIONAL)
  gml_install_hot_reload_host(DESTINATION ${scripts_dir} NAME hot-reload-host.asi
                              MOD code-vein-ap.dll PORT 27050)
endif()
