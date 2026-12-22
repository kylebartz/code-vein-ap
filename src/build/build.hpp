// Build detection and the engine's entry points: the one place for anything that depends on the
// game's build (AGENTS.md, "Decisions"). Signatures and how they were found: research/engine.md.
#pragma once

#include <cstdint>

#include <gml/mod.hpp>

namespace cvap::build {

// A build the mod knows, identified by the exe's PE header.
struct Build {
  const char* name;
  std::uint32_t time_date_stamp;
  std::uint32_t size_of_image;
};

// The build of the running game, or nullptr if it is not one we know.
const Build* detect();

// Addresses of the engine's globals and functions, found by signature.
struct Engine {
  // FName::GetNames()'s static: a TStaticIndirectArrayThreadSafeRead<FNameEntry, 2M, 16384>*,
  // null until the first FName is made.
  void** gnames = nullptr;
  // GUObjectArray, an FUObjectArray.
  void* guobjectarray = nullptr;
  // UObject::ProcessEvent(UFunction*, void* params): its body (vtable slot 0x3F holds a stub
  // that jumps here).
  void* process_event = nullptr;
  int process_event_slot = 0;  // its vtable slot: calls go through it (AActor overrides it)
  // The vtable slot of the engine object's Tick(float DeltaSeconds, bool bIdleMode): the hook for
  // the game thread (ue/game_thread.hpp). Not found by signature: the slot of this build.
  int engine_tick_slot = 0;
};

// Finds every entry point, logging each; false if any was not found exactly once. With an unknown
// build, tries the signatures of the known ones.
bool find_engine(const gml::mod::Host& host, Engine& engine);

// Checks the found addresses against the live engine (the first name is "None", object 0 is
// /Script/CoreUObject, vtable slot 0x3F leads to ProcessEvent) and logs what it sees. Only
// meaningful once the engine has started (it says so if not).
bool check_engine(const gml::mod::Host& host, const Engine& engine);

}  // namespace cvap::build
