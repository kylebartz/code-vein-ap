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
set(scripts_dir CodeVein/Binaries/Win64/scripts)
install(FILES $<TARGET_FILE:code-vein-ap> DESTINATION ${scripts_dir})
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
install(FILES "${pickup_texture_dir}/THIRD-PARTY-NOTICES.txt" DESTINATION ${scripts_dir})
