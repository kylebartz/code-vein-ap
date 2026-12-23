# build/: build detection, signatures and the engine's entry points (docs/ARCHITECTURE.md).
cvap_layer(build SOURCES scan.cc WINDOWS_SOURCES build.cc USES cvap::base gml::mod)
