# cv/: the game layer, Code Vein's systems, one module each (docs/ARCHITECTURE.md).
cvap_layer(
  cv
  SOURCES
    arena_contact.cc
    arena_gate.cc
    bosses.cc
    chests.cc
    collected_triggers.cc
    connection_panel.cc
    cv.cc
    death.cc
    display_item.cc
    events.cc
    flag_copy.cc
    flag_journal.cc
    flow.cc
    grants.cc
    instance.cc
    inventory.cc
    items.cc
    names.cc
    partner.cc
    pickup_texture.cc
    pickups.cc
    player.cc
    progress.cc
    restorations.cc
    save_record.cc
    shops.cc
    title.cc
  USES cvap::ue cvap::base gml::mod
)

if(CODE_VEIN_AP_DEV)
  target_sources(
    cvap_cv
    PRIVATE approach.cc checkpoints.cc inventory_cursor.cc pointer_receiver.cc positioning.cc
  )
endif()
