cmake_minimum_required(VERSION 3.25)
project(code-vein-ap VERSION 0.1.0 LANGUAGES C CXX)

if(NOT WIN32)
  message(FATAL_ERROR "code-vein-ap is a Windows DLL: use the msvc or cross preset")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# static CRT: the DLLs depend on nothing the game folder doesn't already have
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# mod-hot-reload: the contract the mod exports (mhr::sdk), and the host that loads the mod and
# reloads it while the game runs (development installs). To work on both projects at once,
# configure with -DFETCHCONTENT_SOURCE_DIR_MOD-HOT-RELOAD=<your mod-hot-reload checkout>.
include(FetchContent)
FetchContent_Declare(mod-hot-reload
  GIT_REPOSITORY https://github.com/kylebartz/mod-hot-reload.git
  GIT_TAG a86513f415de8e8c4341573fc4b21cbecf8909a9)
FetchContent_MakeAvailable(mod-hot-reload)

add_library(code-vein-ap SHARED src/mod.cpp)
target_link_libraries(code-vein-ap PRIVATE mhr::sdk)
target_compile_definitions(code-vein-ap PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE
  CVAP_VERSION="${PROJECT_VERSION}"
)
target_compile_options(code-vein-ap PRIVATE /W4 /utf-8)

# `cmake --install` lays files out as they go into the game folder (the stage). For development,
# Ultimate ASI Loader (installed separately, e.g. as winmm.dll) loads scripts/mhr-host.asi, which
# loads code-vein-ap.dll. The loader only loads .asi files, so it never loads the mod directly.
set(scripts_dir CodeVein/Binaries/Win64/scripts)
install(FILES $<TARGET_FILE:code-vein-ap> DESTINATION ${scripts_dir})
install(FILES $<TARGET_PDB_FILE:code-vein-ap> DESTINATION ${scripts_dir} OPTIONAL)
mhr_install_host(DESTINATION ${scripts_dir} NAME mhr-host.asi MOD code-vein-ap.dll)
