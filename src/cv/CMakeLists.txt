# cv/: the game layer, Code Vein's systems, one module each (docs/ARCHITECTURE.md).
cvap_layer(cv SOURCES cv.cc instance.cc player.cc progress.cc USES cvap::ue cvap::base gml::mod)
