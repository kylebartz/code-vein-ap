# The unit tests (docs/standards/testing.md): one program per layer, run by ctest (`task test`).
# doctest's implementation is compiled once, in cvap_test_main.
include(FetchContent)
FetchContent_Declare(
  doctest
  URL https://github.com/doctest/doctest/archive/refs/tags/v2.5.3.tar.gz
  URL_HASH SHA256=174ebc4e769928959614789c5b4e9c3d0a0f81a62bb608756b127bfebfb21331
  SYSTEM
)
set(DOCTEST_NO_INSTALL ON)
FetchContent_MakeAvailable(doctest)

add_library(cvap_test_main OBJECT support/main.cc support/fake_host.cc support/fake_memory.cc)
target_include_directories(cvap_test_main PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# doctest prints std::string_view through <ostream>, which the MSVC STL's <string_view> lacks.
target_compile_definitions(cvap_test_main PUBLIC DOCTEST_CONFIG_USE_STD_HEADERS)
target_link_libraries(
  cvap_test_main
  PUBLIC doctest::doctest cvap::base gml::mod
  PRIVATE cvap_options
)

# cvap_test(<layer> SOURCES <sources> [USES <libraries>]): the test program for one layer.
function(cvap_test layer)
  cmake_parse_arguments(arg "" "" "SOURCES;USES" ${ARGN})
  add_executable(test_${layer} ${arg_SOURCES})
  target_link_libraries(
    test_${layer}
    PRIVATE cvap_test_main cvap::${layer} ${arg_USES} cvap_options
  )
  add_test(NAME ${layer} COMMAND test_${layer})
endfunction()

cvap_test(base SOURCES base/memory_test.cc base/entry_test.cc base/timing_test.cc)
cvap_test(build SOURCES build/scan_test.cc)
cvap_test(ap SOURCES ap/config_test.cc)
cvap_test(ue SOURCES ue/fake_engine.cc ue/ue_test.cc ue/containers_test.cc ue/declare_test.cc ue/hook_test.cc ue/task_queue_test.cc)
if(CODE_VEIN_AP_DEV)
  target_sources(test_ue PRIVATE ue/text_read_test.cc)
endif()
cvap_test(
  cv
  SOURCES ue/fake_engine.cc cv/fake_table.cc cv/fake_game_thread.cc cv/arena_contact_test.cc cv/bosses_test.cc cv/death_test.cc cv/items_test.cc cv/pickups_test.cc cv/events_test.cc cv/flag_copy_test.cc cv/flag_journal_test.cc cv/flow_test.cc cv/session_test.cc cv/save_record_test.cc cv/title_test.cc cv/connection_panel_test.cc cv/partner_test.cc
)
if(CODE_VEIN_AP_DEV)
  target_sources(
    test_cv
    PRIVATE
      cv/approach_test.cc
      cv/display_item_test.cc
      cv/display_label_test.cc
      cv/inventory_cursor_test.cc
      cv/pickup_texture_test.cc
      cv/pointer_receiver_test.cc
      cv/button_events_test.cc
      cv/title_probe_test.cc
  )
  # The development cursor helper's header is internal to cv/; only its test reads it here.
  target_include_directories(test_cv PRIVATE ${PROJECT_SOURCE_DIR}/src/cv/internal)
endif()
if(TARGET cvap::dev)
  cvap_test(dev SOURCES dev/journal_test.cc dev/pickup_preview_test.cc dev/registry_test.cc)
endif()

# The release candidate's start policy and its Windows smoke test's portable parts (tests/loader/:
# the log reader and the scratch folder; the smoke test itself runs only on Windows).
add_executable(
  test_loader
  loader/start_policy_test.cc
  loader/smoke_log_test.cc
  loader/scratch_test.cc
)
target_link_libraries(test_loader PRIVATE cvap_test_main cvap_loader_policy cvap_options)
add_test(NAME loader COMMAND test_loader)

# Compile a consumer of the generated header, including in clang-tidy's configure-only build.
set(shared_data_dir "${CMAKE_CURRENT_BINARY_DIR}/shared-data")
cvap_generate_shared_data("${shared_data_dir}")
add_library(cvap_shared_data_test OBJECT shared_data_test.cc)
target_include_directories(cvap_shared_data_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(cvap_shared_data_test PRIVATE cvap_options)
# The five-check preview fixture beside them; nothing in src/ includes it.
cvap_generate_shared_data("${CMAKE_CURRENT_BINARY_DIR}/preview-data" PREVIEW)
target_sources(cvap_shared_data_test PRIVATE preview_data_test.cc)

if(TARGET gml::archipelago)
  FetchContent_GetProperties(game-mod-libs SOURCE_DIR ap_library_source)
  FetchContent_GetProperties(gml_archipelago_json SOURCE_DIR ap_json_source)
  add_library(cvap_ap_test_server STATIC "${ap_library_source}/archipelago/tests/fake_server.cc")
  target_include_directories(
    cvap_ap_test_server
    SYSTEM
    PUBLIC "${ap_library_source}" "${ap_json_source}/include"
  )
  target_link_libraries(
    cvap_ap_test_server
    PUBLIC gml::archipelago
    PRIVATE gml_archipelago_ixwebsocket gml_instrumentation
  )
  target_link_libraries(test_ap PRIVATE cvap_ap_test_server)
  if(CODE_VEIN_AP_DEV)
    target_sources(
      test_ap
      PRIVATE ue/fake_engine.cc cv/settings_editor_test.cc cv/settings_editor_game_test.cc
    )
    # The editor's declarations group is internal to cv/; only the game natives' test reads it.
    target_include_directories(test_ap PRIVATE ${PROJECT_SOURCE_DIR}/src/cv/internal)
  endif()
  target_sources(
    test_ap
    PRIVATE
      cv/fake_game_thread.cc
      ap/fake_runtime.cc
      ap/binding_budget_test.cc
      ap/bind_prompt_test.cc
      ap/consent_options_test.cc
      ap/connection_menu_test.cc
      ap/inventory_menu_test.cc
      ap/delivery_test.cc
      ap/generated_test.cc
      ap/new_game_test.cc
      ap/outbound_row_test.cc
      ap/resume_test.cc
      ap/consent_rules_test.cc
      ap/consent_flow_test.cc
      ap/runtime_test.cc
  )
  # With MSVC ASan this fixture exceeds the standard COFF section count (C1128).
  if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set_property(SOURCE ap/delivery_test.cc APPEND PROPERTY COMPILE_OPTIONS /bigobj)
  endif()
  # The generated catalog's shared_data.h, for slot data fixtures that follow its data version.
  target_include_directories(test_ap PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endif()
