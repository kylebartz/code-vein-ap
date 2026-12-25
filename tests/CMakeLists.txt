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
cvap_test(ue SOURCES ue/fake_engine.cc ue/ue_test.cc ue/containers_test.cc ue/declare_test.cc ue/hook_test.cc ue/task_queue_test.cc)
cvap_test(
  cv
  SOURCES ue/fake_engine.cc cv/fake_table.cc cv/fake_game_thread.cc cv/bosses_test.cc cv/death_test.cc cv/items_test.cc cv/pickups_test.cc cv/events_test.cc cv/flag_copy_test.cc cv/flag_journal_test.cc cv/flow_test.cc
)
if(TARGET cvap::dev)
  cvap_test(dev SOURCES dev/journal_test.cc dev/registry_test.cc)
endif()
