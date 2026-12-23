# cvap_options: the language level, warnings and definitions of our own targets, linked PRIVATE
# by each of them. Dependencies never see these (the global flags in CMakeLists.txt are only the
# reproducibility ones).
add_library(cvap_options INTERFACE)
target_compile_features(cvap_options INTERFACE cxx_std_20)
target_compile_definitions(cvap_options INTERFACE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
if(MSVC)
    target_compile_options(cvap_options INTERFACE /W4 /utf-8)
else()
    target_compile_options(cvap_options INTERFACE -Wall -Wextra -Wpedantic)
endif()

# cvap_layer(<name> SOURCES <portable sources> [WINDOWS_SOURCES <sources>] [USES <layers and
#            libraries>])
#   A layer's static library, cvap_<name> (alias cvap::<name>), from src/<name>/. Its public
#   headers are src/<name>/include/<name>/*.hpp, included as "<name>/file.hpp"; only layers that
#   link it can include them. USES are the layers and libraries it may use (docs/ARCHITECTURE.md),
#   linked PUBLIC since its headers may use theirs. WINDOWS_SOURCES are left out of the native
#   build.
function(cvap_layer name)
    cmake_parse_arguments(arg "" "" "SOURCES;WINDOWS_SOURCES;USES" ${ARGN})
    add_library(cvap_${name} STATIC ${arg_SOURCES})
    add_library(cvap::${name} ALIAS cvap_${name})
    if(WIN32)
        target_sources(cvap_${name} PRIVATE ${arg_WINDOWS_SOURCES})
    endif()
    target_include_directories(cvap_${name} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(cvap_${name} PUBLIC ${arg_USES} PRIVATE cvap_options)
endfunction()
