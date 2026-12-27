cvap_layer(ap SOURCES config.cc USES cvap::base cvap::cv)
if(TARGET gml::archipelago)
  target_sources(
    cvap_ap
    PRIVATE
      save_binding.cc
      character.cc
      check_recovery.cc
      connection.cc
      delivery.cc
      delivery_policy.cc
  )
  target_include_directories(cvap_ap PRIVATE internal)
  # The slot data is JSON text; read it with the client's own pinned nlohmann/json headers.
  FetchContent_GetProperties(gml_archipelago_json SOURCE_DIR ap_json_source)
  target_include_directories(cvap_ap SYSTEM PRIVATE "${ap_json_source}/include")
  target_link_libraries(cvap_ap PUBLIC cvap::ue gml::mod gml::archipelago)
  target_compile_definitions(cvap_ap PRIVATE CVAP_VERSION="${cvap_version}")
endif()
