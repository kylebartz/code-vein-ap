cvap_layer(ap SOURCES config.cc USES cvap::base cvap::cv)
if(TARGET gml::archipelago)
  target_sources(
    cvap_ap
    PRIVATE
      save_binding.cc
      bind_prompt.cc
      character.cc
      check_recovery.cc
      collected_triggers.cc
      connection.cc
      connection_menu.cc
      delivery.cc
      delivery_policy.cc
      outbound_row.cc
      generated.cc
      inventory_menu.cc
      new_game.cc
      oliver_gate.cc
      partner.cc
  )
  if(CODE_VEIN_AP_DEV)
    target_sources(cvap_ap PRIVATE connection_panel.cc)
  endif()
  target_include_directories(cvap_ap PRIVATE internal)
  # The generated room's items, locations and slot data contract, from the shared catalog. The
  # folder is outside the binary tree's src/, which .clang-tidy's HeaderFilterRegex would lint.
  set(ap_generated_dir "${PROJECT_BINARY_DIR}/ap-generated")
  cvap_generate_shared_data("${ap_generated_dir}/shared-data")
  target_include_directories(cvap_ap PRIVATE "${ap_generated_dir}")
  # The slot data is JSON text; read it with the client's own pinned nlohmann/json headers.
  FetchContent_GetProperties(gml_archipelago_json SOURCE_DIR ap_json_source)
  target_include_directories(cvap_ap SYSTEM PRIVATE "${ap_json_source}/include")
  target_link_libraries(cvap_ap PUBLIC cvap::ue gml::mod gml::archipelago)
  target_compile_definitions(cvap_ap PRIVATE CVAP_VERSION="${cvap_version}")
endif()
