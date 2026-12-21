cmake_minimum_required(VERSION 3.25)
project(code-vein-ap VERSION 0.1.0 LANGUAGES CXX)

if(NOT WIN32)
  message(FATAL_ERROR "code-vein-ap is a Windows DLL: use the msvc or cross preset")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# static CRT: the DLL depends on nothing the game folder doesn't already have
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# The game loads xinput1_3.dll by name (UE4's XInput support), so a DLL of that name in the
# game's binary folder is loaded into it. It forwards XInput to the real one and starts the mod.
add_library(code-vein-ap SHARED
  src/proxy_xinput1_3.cpp
  src/proxy_xinput1_3.def
  src/log.cpp
  src/mod.cpp
)
set_target_properties(code-vein-ap PROPERTIES OUTPUT_NAME xinput1_3)
target_compile_definitions(code-vein-ap PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE
  CVAP_VERSION="${PROJECT_VERSION}"
)
target_compile_options(code-vein-ap PRIVATE /W4 /utf-8)

# `cmake --install` lays files out as they go into the game folder (the stage).
set(bin_dir CodeVein/Binaries/Win64)
install(TARGETS code-vein-ap RUNTIME DESTINATION ${bin_dir})
install(FILES $<TARGET_PDB_FILE:code-vein-ap> DESTINATION ${bin_dir} OPTIONAL)
