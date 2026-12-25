cvap_layer(
  ap
  SOURCES save_binding.cc
  USES cvap::base cvap::cv cvap::ue gml::mod gml::archipelago
)
target_compile_definitions(cvap_ap PRIVATE CVAP_VERSION="${cvap_version}")
