# dev/: development diagnostics and commands, in development builds only (docs/ARCHITECTURE.md).
# The registry is portable, for the unit tests.
cvap_layer(
    dev
    SOURCES registry.cpp
    WINDOWS_SOURCES commands.cpp diagnostics.cpp game_tests.cpp
    USES cvap::build cvap::ue cvap::base gml::mod
)
if(WIN32)
    target_link_libraries(cvap_dev PUBLIC dbghelp)
endif()
