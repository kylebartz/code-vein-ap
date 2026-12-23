# ue/: the engine layer, game-agnostic (docs/ARCHITECTURE.md).
cvap_layer(
    ue
    SOURCES ue.cpp task_queue.cpp
    WINDOWS_SOURCES game_thread.cpp dump.cpp
    USES cvap::base gml::mod
)
