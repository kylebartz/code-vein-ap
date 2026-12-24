# cv/: the game layer, Code Vein's systems, one module each (docs/ARCHITECTURE.md).
cvap_layer(
  cv
  SOURCES
    cv.cc
    death.cc
    events.cc
    flag_copy.cc
    flag_journal.cc
    flow.cc
    instance.cc
    items.cc
    pickups.cc
    player.cc
    progress.cc
  USES cvap::ue cvap::base gml::mod
)
