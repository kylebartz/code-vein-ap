# base/: the boundaries every layer goes through: game memory, the entry functions, the error type
# (docs/ARCHITECTURE.md).
cvap_layer(base SOURCES entry.cc memory.cc USES gml::mod)
