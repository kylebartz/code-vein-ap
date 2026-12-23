# build/: build detection, signatures and the engine's entry points (docs/ARCHITECTURE.md).
cvap_layer(build SOURCES scan.cpp WINDOWS_SOURCES build.cpp USES cvap::base gml::mod)
