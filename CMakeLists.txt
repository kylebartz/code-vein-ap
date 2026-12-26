cmake_minimum_required(VERSION 3.25)
project(code-vein-ap VERSION 0.1.0 LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
  message(
    FATAL_ERROR
    "Build in a folder of its own: cmake --preset <name> (README, \"Development\")"
  )
endif()

# On Windows (the msvc and cross presets) this builds the mod. Elsewhere (the native preset) it
# builds only the portable parts of the layers, for their tests.

# CMake 4.5 discourages directory-wide options (CMD_NON_TARGET_DIRECTIVE, an error in the strict
# presets). The reproducibility options below are directory-wide on purpose, here and in
# game-mod-libs; our own options are on targets (cvap_options).
if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.5)
  cmake_diagnostic(SET CMD_NON_TARGET_DIRECTIVE IGNORE)
endif()

# static CRT: the DLLs depend on nothing the game folder doesn't already have
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_CXX_EXTENSIONS OFF)

# Reproducible builds: the same commit gives the same bytes in any folder, so a release can be
# checked by rebuilding it, and a host built in another checkout can be deployed into a running
# game. Global, and set before FetchContent, so that game-mod-libs' targets (the hot-reload host)
# get them too: the only flags that reach dependencies (our own are in cvap_options).
# - /Brepro: no timestamps in objects; the link derives the PE timestamp and PDB GUID from a hash
#   of the output (lld-link: of the PDB too). /PDBALTPATH records only the PDB's file name instead
#   of its absolute path; debuggers find it next to the DLL. clang-cl and lld-link set MSVC too.
# - clang-cl: keep the build's absolute paths out of the debug info (that hash includes it). The
#   linker needs an absolute base for relative paths; /pdbsourcepath gives a fixed one.
# Types in anonymous namespaces still differ by folder: both compilers name them after a hash of the
# source file's absolute path. Code that must be reproducible keeps its types in named namespaces.
if(MSVC)
  add_compile_options(/Brepro)
  add_link_options(/Brepro "/PDBALTPATH:%_PDB%")
  if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    add_compile_options(
      "/clang:-ffile-prefix-map=${CMAKE_SOURCE_DIR}=."
      "/clang:-ffile-prefix-map=${CMAKE_BINARY_DIR}=build"
      "/clang:-fdebug-compilation-dir=."
      # only where there is debug info: elsewhere clang warns it's unused
      "$<$<CONFIG:Debug,RelWithDebInfo>:/clang:-gno-codeview-command-line>"
    )
    add_link_options("/pdbsourcepath:C:/src")
  endif()
endif()

# game-mod-libs: its hot-reload library (the contract the mod exports, gml::mod, and the host that
# loads the mod and reloads it while the game runs, for development installs) and its Archipelago
# client (gml::archipelago). Pinned, like every download, by a URL
# with its version (here a commit's archive) and the archive's hash (.renovate/customManagers.json5
# says why). SYSTEM: our warnings don't fire on its headers. To work on both projects at once,
# configure with -DFETCHCONTENT_SOURCE_DIR_GAME-MOD-LIBS=<your checkout>.
include(FetchContent)
FetchContent_Declare(
  game-mod-libs
  URL
    https://github.com/kylebartz/game-mod-libs/archive/790510d1488802693b1a7c84edba8110841fa442.tar.gz
  URL_HASH SHA256=d0dfee0e54ba6ba1cc90114377f39154f4794a2982c30be14e2512045675275d
  SYSTEM
)
set(GML_HOT_RELOAD ON)
option(
  CODE_VEIN_AP_DEV
  "Development build: the dev layer, the hot-reload host and debug symbols"
  ON
)
# The DLL needs Windows; without it (the native and the test presets) only the layers and their
# tests are built.
if(WIN32)
  option(CODE_VEIN_AP_DLL "Build the mod's DLL (Windows only)" ON)
else()
  set(CODE_VEIN_AP_DLL OFF)
endif()
# Sanitizers for the layers and the unit tests (the native and msvc-test presets): a list of
# -fsanitize= values (address, undefined, thread), or address alone with MSVC.
set(CVAP_SANITIZE "" CACHE STRING "Sanitizers for the layers and tests, e.g. address;undefined")
option(CVAP_COVERAGE "gcc coverage for the layers and tests (the native-coverage preset)" OFF)

include(CTest)
if(CODE_VEIN_AP_DLL OR BUILD_TESTING)
  set(GML_ARCHIPELAGO ON)
else()
  set(GML_ARCHIPELAGO OFF)
endif()
# MSVC's STL requires matching ASan annotations in every object linked into the tests.
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC" AND CVAP_SANITIZE)
  set(GML_SANITIZE address)
endif()
FetchContent_MakeAvailable(game-mod-libs)

# The version the mod reports (its log's first line). Release builds take it from the tag (README,
# "Releases"); empty: the project's version.
set(CODE_VEIN_AP_VERSION "" CACHE STRING "Version the mod reports; empty for the project's")
if(CODE_VEIN_AP_VERSION)
  set(cvap_version "${CODE_VEIN_AP_VERSION}")
else()
  set(cvap_version "${PROJECT_VERSION}")
endif()

include(cmake/options.cmake)
add_subdirectory(src)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()
