# The layers (docs/ARCHITECTURE.md), each a static library that links only the layers it may use,
# and the DLL that wires them together.
add_subdirectory(base)
add_subdirectory(build)
add_subdirectory(ue)
add_subdirectory(cv)
if(CODE_VEIN_AP_DEV)
  add_subdirectory(dev)
endif()
add_subdirectory(ap)
add_subdirectory(loader) # the release candidate's start policy; its DLL only with CODE_VEIN_AP_WINMM
if(NOT CODE_VEIN_AP_DLL)
  return() # the layers alone, for the tests
endif()

add_library(code-vein-ap SHARED code_vein_ap.cc)
target_link_libraries(
  code-vein-ap
  PRIVATE cvap_options cvap::base cvap::build cvap::ue cvap::cv cvap::ap gml::mod
)
target_compile_definitions(code-vein-ap PRIVATE CVAP_VERSION="${cvap_version}")
target_compile_options(code-vein-ap PRIVATE ${cvap_mod_warnings})
if(CODE_VEIN_AP_DEV)
  target_link_libraries(code-vein-ap PRIVATE cvap::dev)
endif()

# `cmake --install` lays files out as they go into the game folder (the stage). For development,
# Ultimate ASI Loader (installed separately, e.g. as winmm.dll) loads scripts/hot-reload-host.asi,
# which loads code-vein-ap.dll. The loader only loads .asi files, so it never loads the mod
# directly. Release builds (the *-release presets) leave the host out: it is a development tool,
# with a command port any local program can use.
#
# The release candidate (CODE_VEIN_AP_WINMM, loader/) installs winmm.dll instead, with the notices
# in Win64/code-vein-ap/, where its log goes too.
set(scripts_dir CodeVein/Binaries/Win64/scripts)
set(notices_dir ${scripts_dir})
set(notices_dll code-vein-ap.dll)
if(CODE_VEIN_AP_WINMM)
  set(notices_dir CodeVein/Binaries/Win64/code-vein-ap)
  set(notices_dll winmm.dll)
else()
  install(FILES $<TARGET_FILE:code-vein-ap> DESTINATION ${scripts_dir})
endif()
if(CODE_VEIN_AP_DEV)
  install(FILES $<TARGET_PDB_FILE:code-vein-ap> DESTINATION ${scripts_dir} OPTIONAL)
  gml_install_hot_reload_host(
        DESTINATION ${scripts_dir}
        NAME hot-reload-host.asi
        MOD code-vein-ap.dll
        PORT 27050
  )
endif()

# The Archipelago icon's texture pak, which the mod requires to start, and the notices that go
# with it (research/native-ui.md, "Label rows"), written at configure time from assets/archipelago
# as the shared data is, and again whenever those inputs change.
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
set(pickup_texture_dir "${CMAKE_CURRENT_BINARY_DIR}/pickup-texture")
set(
  pickup_texture_inputs
  "${PROJECT_SOURCE_DIR}/tools/pickup_texture.py"
  "${PROJECT_SOURCE_DIR}/tools/pickup_icon.py"
  "${PROJECT_SOURCE_DIR}/assets/archipelago/icon.png"
  "${PROJECT_SOURCE_DIR}/assets/archipelago/import.json"
  "${PROJECT_SOURCE_DIR}/assets/archipelago/LICENSE"
)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${pickup_texture_inputs})
execute_process(
  COMMAND
    "${Python3_EXECUTABLE}" -E -s "${PROJECT_SOURCE_DIR}/tools/pickup_texture.py" --assets
    "${PROJECT_SOURCE_DIR}/assets/archipelago" --output "${pickup_texture_dir}"
  OUTPUT_QUIET
  COMMAND_ERROR_IS_FATAL ANY
)
install(
  FILES "${pickup_texture_dir}/CodeVeinAP-WindowsNoEditor.pak"
  DESTINATION CodeVein/Content/Paks
)

# THIRD-PARTY-NOTICES.txt: the icon's notice that tool wrote, then each library code-vein-ap.dll
# links, with its license file as fetched (pinned by URL_HASH), so the texts are the ones built.
# tools/release.py lists the same libraries. Not linked: valijson (game-mod-libs compiles
# apclientpp with AP_NO_SCHEMA) and the hook libraries (only in the development host). The static
# MSVC runtime needs no notice.
include(FetchContent)
file(READ "${pickup_texture_dir}/THIRD-PARTY-NOTICES.txt" notices)
string(
  APPEND notices
  "\n${notices_dll} contains the libraries below, each under the license that follows its name.\n"
)
foreach(
  library
  "game-mod-libs|https://github.com/kylebartz/game-mod-libs|game-mod-libs|LICENSE"
  "apclientpp|https://github.com/black-sliver/apclientpp|gml_archipelago_apclientpp|LICENSE"
  "JSON for Modern C++|https://github.com/nlohmann/json|gml_archipelago_json|LICENSE.MIT"
  "IXWebSocket|https://github.com/machinezone/IXWebSocket|gml_archipelago_ixwebsocket|LICENSE.txt"
  "Mbed TLS|https://github.com/Mbed-TLS/mbedtls|gml_archipelago_mbedtls|LICENSE"
  "zlib|https://github.com/madler/zlib|gml_archipelago_zlib|LICENSE"
)
  string(REPLACE "|" ";" library "${library}")
  list(GET library 0 name)
  list(GET library 1 url)
  list(GET library 2 content)
  list(GET library 3 license)
  FetchContent_GetProperties(${content} SOURCE_DIR source)
  if(NOT EXISTS "${source}/${license}")
    message(FATAL_ERROR "No license for ${name} at ${source}/${license}")
  endif()
  file(READ "${source}/${license}" text)
  string(APPEND notices "\n${name} (${url})\n\n${text}")
  if(content STREQUAL "gml_archipelago_json")
    # json.hpp holds code of other authors under the same MIT license, each named in it.
    file(
      STRINGS "${source}/single_include/nlohmann/json.hpp"
      holders
      REGEX "SPDX-FileCopyrightText:"
      ENCODING UTF-8
    )
    list(TRANSFORM holders REPLACE "^.*SPDX-FileCopyrightText: *" "Copyright (c) ")
    list(REMOVE_DUPLICATES holders)
    list(JOIN holders "\n" holders)
    string(APPEND notices "\nIts json.hpp also names, under the same license:\n${holders}\n")
  endif()
endforeach()
# The candidate also links safetyhook and its amalgamated Zydis and Zycore-C. Both MIT
# notices come from the pinned header. See research/release-loader.md for the missing
# upstream copyright lines.
if(CODE_VEIN_AP_WINMM)
  FetchContent_GetProperties(safetyhook SOURCE_DIR safetyhook_source)
  file(READ "${safetyhook_source}/Zydis.h" header LIMIT 8192)
  string(
    APPEND notices
    "\nsafetyhook (https://github.com/cursey/safetyhook)\n\n"
    "Boost Software License 1.0 (BSL-1.0); it requires no notice in object code.\n"
  )
  foreach(
    library
    "Zydis|zydis|Zyan Disassembler Library (Zydis)"
    "Zycore-C|zycore-c|Zyan Core Library (Zycore-C)"
  )
    string(REPLACE "|" ";" library "${library}")
    list(GET library 0 name)
    list(GET library 1 repo)
    list(GET library 2 heading)
    string(FIND "${header}" "${heading}" start)
    if(start EQUAL -1)
      message(FATAL_ERROR "No ${name} header in ${safetyhook_source}/Zydis.h")
    endif()
    string(SUBSTRING "${header}" ${start} -1 block)
    # Stop at this comment, so a later license cannot complete a truncated one.
    string(FIND "${block}" "*/" end)
    string(FIND "${block}" "SOFTWARE.\n" last)
    if(last EQUAL -1 OR last GREATER end)
      message(FATAL_ERROR "Incomplete ${name} license in ${safetyhook_source}/Zydis.h")
    endif()
    math(EXPR length "${last} + 10")
    string(SUBSTRING "${block}" 0 ${length} text)
    string(REGEX REPLACE "\n \\* ?" "\n" text "${text}")
    string(APPEND notices "\n${name} (https://github.com/zyantific/${repo})\n\n${text}")
  endforeach()
endif()
# The release check compares the entire file byte for byte on Linux and Windows.
# file(CONFIGURE) terminates the substituted line itself.
string(REGEX REPLACE "\n$" "" notices "${notices}")
file(
  CONFIGURE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/THIRD-PARTY-NOTICES.txt"
  CONTENT "@notices@"
  @ONLY
  NEWLINE_STYLE LF
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/THIRD-PARTY-NOTICES.txt" DESTINATION ${notices_dir})
