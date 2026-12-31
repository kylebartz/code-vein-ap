# dev/: development diagnostics and commands, in development builds only (docs/ARCHITECTURE.md).
# The registry and the journal are portable, for the unit tests.
cvap_layer(
  dev
  SOURCES journal.cc pickup_preview.cc registry.cc
  WINDOWS_SOURCES commands.cc diagnostics.cc game_tests.cc
  USES cvap::build cvap::cv cvap::ue cvap::base gml::mod
)
if(WIN32)
  target_link_libraries(cvap_dev PUBLIC dbghelp)
endif()
