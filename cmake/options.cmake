# cvap_options: the language level, warnings and definitions of our own targets, linked PRIVATE
# by each of them. Dependencies never see these (the global flags in CMakeLists.txt are only the
# reproducibility ones).
add_library(cvap_options INTERFACE)
# C++23 for std::expected (research/libraries.md, #36).
target_compile_features(cvap_options INTERFACE cxx_std_23)
target_compile_definitions(cvap_options INTERFACE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
# CVAP_DEV: the development-only parts (the dev layer, the game-thread check: docs/ARCHITECTURE.md).
if(CODE_VEIN_AP_DEV)
  target_compile_definitions(cvap_options INTERFACE CVAP_DEV)
endif()

# Warnings. Each compiler gets its own list for the same intent: conversions that lose data,
# signedness, shadowing, missing override and virtual destructors, fallthrough, old-style casts,
# format strings.
set(
  cvap_clang_gcc_warnings
  -Wshadow
  -Wimplicit-fallthrough
  -Wold-style-cast
  -Wnon-virtual-dtor
  -Woverloaded-virtual
  -Wextra-semi
  -Wformat=2
  -Wnull-dereference
  -Wconversion
  -Wsign-conversion # gcc leaves it out of -Wconversion in C++
)
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  target_compile_options(
    cvap_options
    INTERFACE
      /W4
      /permissive-
      /Zc:__cplusplus
      /utf-8
      # headers included with <> (the SDK, dependencies) are not ours: no warnings from them
      /external:anglebrackets
      /external:W0
      /w14242 # conversion, possible loss of data
      /w14254 # larger bit field to smaller, possible loss of data
      /w14263 # member function doesn't override a base class virtual function
      /w14265 # class has virtual functions but a non-virtual destructor
      /w14287 # unsigned/negative constant mismatch
      /we4289 # loop variable used outside the loop
      /w14296 # expression is always true or false
      /w14311 # pointer truncation
      /w14545 # expression before comma evaluates to a function missing an argument list
      /w14546 # function call before comma missing an argument list
      /w14547 # operator before comma has no effect
      /w14549 # operator before comma has no effect
      /w14555 # expression has no effect
      /w14640 # thread-unsafe static member initialization
      /w14826 # sign-extending conversion
      /w14905 # wide string literal cast to LPSTR
      /w14906 # string literal cast to LPWSTR
      /w14928 # illegal copy-initialization
  )
elseif(MSVC) # clang-cl
  target_compile_options(cvap_options INTERFACE /W4 /permissive- /utf-8 ${cvap_clang_gcc_warnings})
else() # the native build: gcc or clang
  target_compile_options(cvap_options INTERFACE -Wall -Wextra -Wpedantic ${cvap_clang_gcc_warnings})
endif()

# The mod's own code (the layers and the DLL, not the tests, whose doctest registers each case with
# a global): Google's guide allows a global or static only when it is constant-initialized and
# trivially destructible. clang checks both; gcc and MSVC have no such warning.
set(cvap_mod_warnings)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  set(cvap_mod_warnings -Wexit-time-destructors -Wglobal-constructors)
endif()

# Sanitizers and coverage (CMakeLists.txt): on our targets only, compiled and linked.
if(CVAP_SANITIZE)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(cvap_options INTERFACE /fsanitize=address)
  else()
    list(JOIN CVAP_SANITIZE "," sanitizers)
    target_compile_options(
      cvap_options
      INTERFACE -fsanitize=${sanitizers} -fno-sanitize-recover=all -fno-omit-frame-pointer
    )
    target_link_options(cvap_options INTERFACE -fsanitize=${sanitizers})
    # Nix's strictoverflow hardening adds -fno-strict-overflow, which makes signed overflow defined
    # and so silently turns off UBSan's check for it; this turns it back on (checked: a test
    # program's INT_MAX + 1 passed under -fsanitize=undefined without it, and stops with it).
    if("undefined" IN_LIST CVAP_SANITIZE)
      target_compile_options(cvap_options INTERFACE -fstrict-overflow)
    endif()
  endif()
endif()
if(CVAP_COVERAGE)
  target_compile_options(cvap_options INTERFACE --coverage)
  target_link_options(cvap_options INTERFACE --coverage)
endif()

# cvap_layer(<name> SOURCES <portable sources> [WINDOWS_SOURCES <sources>] [USES <layers and
#            libraries>])
#   A layer's static library, cvap_<name> (alias cvap::<name>), from src/<name>/. Its public
#   headers are src/<name>/include/<name>/*.h, included as "<name>/file.h"; only layers that
#   link it can include them. Its private headers are src/<name>/internal/<name>/*.h, included
#   the same way ("<name>/file.h", as Google's guide names every header) but only by its own
#   sources. USES are the layers and libraries it may use (docs/ARCHITECTURE.md), linked PUBLIC
#   since its headers may use theirs. WINDOWS_SOURCES are left out of the native build.
function(cvap_layer name)
  cmake_parse_arguments(arg "" "" "SOURCES;WINDOWS_SOURCES;USES" ${ARGN})
  add_library(cvap_${name} STATIC ${arg_SOURCES})
  add_library(cvap::${name} ALIAS cvap_${name})
  if(WIN32)
    target_sources(cvap_${name} PRIVATE ${arg_WINDOWS_SOURCES})
  endif()
  target_include_directories(
    cvap_${name}
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/internal
  )
  target_link_libraries(cvap_${name} PUBLIC ${arg_USES} PRIVATE cvap_options)
  target_compile_options(cvap_${name} PRIVATE ${cvap_mod_warnings})
endfunction()

# cvap_generate_shared_data(<directory> [UNDERGROUND])
#   Writes the shared game data's consumer artifacts (data/README.md) into <directory> at configure
#   time, again whenever the catalog or the generator changes. UNDERGROUND writes the offline #124
#   tables instead, with underground_data.h in place of shared_data.h.
function(cvap_generate_shared_data directory)
  cmake_parse_arguments(PARSE_ARGV 1 arg "UNDERGROUND" "" "")
  find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
  set(
    sources
    "${PROJECT_SOURCE_DIR}/tools/shared_data.py"
    "${PROJECT_SOURCE_DIR}/data/catalog.json"
  )
  set(flags)
  if(arg_UNDERGROUND)
    list(APPEND sources "${PROJECT_SOURCE_DIR}/data/underground.json")
    set(flags --underground)
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${sources})
  execute_process(
    COMMAND
      "${Python3_EXECUTABLE}" -E -s "${PROJECT_SOURCE_DIR}/tools/shared_data.py" ${flags} --output
      "${directory}"
    COMMAND_ERROR_IS_FATAL ANY
  )
endfunction()
