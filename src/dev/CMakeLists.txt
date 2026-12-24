# dev/: development diagnostics and commands, in development builds only (docs/ARCHITECTURE.md).
# The registry is portable, for the unit tests.
cvap_layer(
  dev
  SOURCES registry.cc
  WINDOWS_SOURCES commands.cc diagnostics.cc game_tests.cc
  USES cvap::build cvap::cv cvap::ue cvap::base gml::mod
)
if(WIN32)
  target_link_libraries(cvap_dev PUBLIC dbghelp)
endif()
