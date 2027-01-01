# The release candidate's winmm.dll (#139, research/release-loader.md): the mod linked with a
# loader into one DLL that forwards winmm's exports to the system's. Only with CODE_VEIN_AP_WINMM
# (the *-release-winmm presets); the default release and development builds are unchanged.

# Whether the loader may start the mod (loader/start_policy.h): portable, built everywhere so
# the native tests check its refusals (tests/loader/). Nothing links it outside the candidate.
add_library(cvap_loader_policy STATIC start_policy.cc)
target_include_directories(cvap_loader_policy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(cvap_loader_policy PRIVATE cvap_options)
target_compile_options(cvap_loader_policy PRIVATE ${cvap_mod_warnings})
if(NOT CODE_VEIN_AP_WINMM)
  return()
endif()

# game-mod-libs' HookSet, the hooks its hot-reload host gives a mod. It is private to the host
# (hot-reload/internal, host/hooks.cc), so this compiles it from the fetched source, which is
# pinned; game-mod-libs has no public target for it yet (research/release-loader.md, "Open").
# Its own code, so not held to our warnings.
add_library(cvap_gml_hooks STATIC "${game-mod-libs_SOURCE_DIR}/hot-reload/host/hooks.cc")
target_include_directories(cvap_gml_hooks PUBLIC "${game-mod-libs_SOURCE_DIR}/hot-reload/internal")
target_link_libraries(cvap_gml_hooks PUBLIC gml_safetyhook)
target_compile_definitions(cvap_gml_hooks PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(cvap_gml_hooks PRIVATE /W0)

add_library(code-vein-ap-winmm SHARED ../code_vein_ap.cc loader.cc winmm.def)
set_target_properties(code-vein-ap-winmm PROPERTIES OUTPUT_NAME winmm)
# MSVC link.exe rejects the path in each forwarder after the device prefix's dot
# (research/release-loader.md). Use the cross build's linker for this DLL only.
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
  if(CMAKE_VERSION VERSION_LESS 3.29)
    message(FATAL_ERROR "The MSVC winmm candidate needs CMake 3.29 or newer for LINKER_TYPE")
  endif()
  if(NOT CMAKE_CXX_USING_LINKER_LLD)
    message(FATAL_ERROR "Put LLVM lld-link on PATH before configuring the MSVC winmm candidate")
  endif()
  set_property(TARGET code-vein-ap-winmm PROPERTY LINKER_TYPE LLD)
endif()
target_link_libraries(
  code-vein-ap-winmm
  PRIVATE
    cvap_options
    cvap::base
    cvap::build
    cvap::ue
    cvap::cv
    cvap::ap
    gml::mod
    cvap_gml_hooks
    cvap_loader_policy
)
target_compile_definitions(code-vein-ap-winmm PRIVATE CVAP_VERSION="${cvap_version}")
target_compile_options(code-vein-ap-winmm PRIVATE ${cvap_mod_warnings})

# The Windows smoke test (tests/loader/, research/release-loader.md, "Smoke test"), not part of
# the stage. The runner, winmm-smoke.exe, imports no winmm.dll and has none beside it; the case
# program, which imports winmm.dll as the game does, goes with a copy of the candidate into
# case/, which the runner copies into a new folder for each case.
add_executable(winmm-smoke "${PROJECT_SOURCE_DIR}/tests/loader/winmm_smoke.cc")
target_include_directories(winmm-smoke PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(winmm-smoke PRIVATE cvap_options)
add_executable(winmm-smoke-case "${PROJECT_SOURCE_DIR}/tests/loader/winmm_smoke_case.cc")
target_include_directories(winmm-smoke-case PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(winmm-smoke-case PRIVATE cvap_options winmm)
# Staged by file: any of the three rebuilt (a new mod version, say) restages all three, so the
# smoke never tests an older candidate (tools/loader_check.py --smoke checks it is the ZIP's).
set(smoke_dir "${CMAKE_BINARY_DIR}/winmm-smoke")
set(
  smoke_files
  "${smoke_dir}/winmm-smoke.exe"
  "${smoke_dir}/case/winmm-smoke-case.exe"
  "${smoke_dir}/case/winmm.dll"
)
add_custom_command(
  OUTPUT ${smoke_files}
  COMMAND ${CMAKE_COMMAND} -E make_directory "${smoke_dir}/case"
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:winmm-smoke> "${smoke_dir}"
  COMMAND
    ${CMAKE_COMMAND} -E copy $<TARGET_FILE:winmm-smoke-case> $<TARGET_FILE:code-vein-ap-winmm>
    "${smoke_dir}/case"
  DEPENDS winmm-smoke winmm-smoke-case code-vein-ap-winmm
  VERBATIM
)
add_custom_target(winmm-smoke-stage ALL DEPENDS ${smoke_files})

install(FILES $<TARGET_FILE:code-vein-ap-winmm> DESTINATION CodeVein/Binaries/Win64)
