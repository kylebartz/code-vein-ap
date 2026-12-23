# dev/: development diagnostics, in development builds only (docs/ARCHITECTURE.md).
cvap_layer(dev SOURCES diagnostics.cpp USES cvap::ue gml::mod dbghelp)
# Code outside dev/ that has a development-only part tests this; it comes with linking cvap::dev.
target_compile_definitions(cvap_dev PUBLIC CVAP_DEV)
