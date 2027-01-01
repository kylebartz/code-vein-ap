# ue/: the engine layer, game-agnostic (docs/ARCHITECTURE.md).
cvap_layer(
  ue
  SOURCES ue.cc containers.cc declare.cc label.cc task_queue.cc
  WINDOWS_SOURCES game_thread.cc dump.cc
  USES cvap::base gml::mod
)

if(CODE_VEIN_AP_DEV)
  target_sources(cvap_ue PRIVATE text_read.cc)
endif()
