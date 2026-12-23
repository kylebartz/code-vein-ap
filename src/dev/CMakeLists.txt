# dev/: development diagnostics and commands, in development builds only (docs/ARCHITECTURE.md).
cvap_layer(
    dev
    SOURCES commands.cpp diagnostics.cpp
    USES cvap::build cvap::ue cvap::base gml::mod dbghelp
)
