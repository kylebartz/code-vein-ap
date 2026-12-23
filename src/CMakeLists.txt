# The layers (docs/ARCHITECTURE.md), each a static library that links only the layers it may use,
# and the DLL that wires them together.
add_subdirectory(base)
add_subdirectory(build)
add_subdirectory(ue)
if(NOT WIN32)
    return() # the native build: the layers' portable parts
endif()
if(CODE_VEIN_AP_DEV)
    add_subdirectory(dev)
endif()

add_library(code-vein-ap SHARED mod.cpp)
target_link_libraries(
    code-vein-ap
    PRIVATE cvap_options cvap::base cvap::build cvap::ue gml::mod
)
target_compile_definitions(code-vein-ap PRIVATE CVAP_VERSION="${cvap_version}")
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
