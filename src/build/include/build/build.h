// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// Build detection and the engine's entry points: the one place for anything that depends on the
// game's build (AGENTS.md, "Decisions"). Signatures and how they were found: research/engine.md.
#ifndef SRC_BUILD_INCLUDE_BUILD_BUILD_H_
#define SRC_BUILD_INCLUDE_BUILD_BUILD_H_

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"

namespace cvap::build {

// A build the mod knows, identified by the exe's PE header.
struct Build {
  const char* name;
  uint32_t time_date_stamp;
  uint32_t size_of_image;
};

// The build of the running game, or nullptr if it is not one we know.
[[nodiscard]] const Build* Detect();
// The save directory for the detected game build (research/save.md).
[[nodiscard]] Result<std::filesystem::path> FindSaveDirectory();
// The mod's texture pak in the detected build's install, if it is there (research/native-ui.md,
// "Label rows"). Label rows require it.
[[nodiscard]] Result<std::filesystem::path> FindPickupTexturePak();

// Resolves the active character slot in AppSaveManager (research/save.md).
[[nodiscard]] Result<void> FindCharacterSlot(const gml::mod::Host& host);
[[nodiscard]] Result<int32_t> ReadCharacterSlot(memory::Address manager);
[[nodiscard]] Result<void> FindCharacterSaveTask(const gml::mod::Host& host);
[[nodiscard]] Result<bool> CharacterSaveActive();

// Verify the native bodies against their table entries once before installing the finder.
[[nodiscard]] Result<void> CheckLabelMethods(const gml::mod::Host& host);

// Looks up an operation only on the audited Steam property tables.
// Zero means that this build, table or slot is unsupported.
[[nodiscard]] memory::Address FindLabelMethod(memory::Address table, std::string_view operation);

#ifdef CVAP_DEV
// Only the audited Steam UButton calling conventions (research/connection-ui.md).
struct ButtonHandlers {
  memory::Address pressed;
  memory::Address released;
  memory::Address clicked;
};
[[nodiscard]] Result<ButtonHandlers> FindButtonHandlers(const gml::mod::Host& host);

// Checks the string property's lifetime slots for Settings drafts, apart from CheckLabelMethods:
// its failure leaves the label finder as it was. The development startup calls it.
[[nodiscard]] Result<void> CheckDraftMethods(const gml::mod::Host& host);
// A text or string property's checked "initialize" or "destroy" (ue::TextReadFinder). The text
// slots come from FindLabelMethod; the string slots only after CheckDraftMethods passed.
[[nodiscard]] memory::Address FindDraftMethod(memory::Address table, std::string_view operation);

// The address independently recorded by CVAP_EXPECT in signatures.inc for this build and
// signature name. The live tests compare it with the address that the runtime found.
[[nodiscard]] std::optional<memory::Address> ExpectedAddress(std::string_view name);
#endif

// Addresses of the engine's globals and functions, found by signature.
struct Engine {
  // FName::GetNames()'s static: a TStaticIndirectArrayThreadSafeRead<FNameEntry, 2M, 16384>*,
  // null until the first FName is made.
  memory::Address gnames = 0;
  // GUObjectArray, an FUObjectArray.
  memory::Address guobjectarray = 0;
  // UObject::ProcessEvent(UFunction*, void* params): its body (vtable slot 0x3F holds a stub
  // that jumps here).
  memory::Address process_event = 0;
  int process_event_slot = 0;  // its vtable slot: calls go through it (AActor overrides it)
  // The vtable slot of the engine object's Tick(float DeltaSeconds, bool bIdleMode): the hook for
  // the game thread (ue/game_thread.h). Not found by signature: the slot of this build.
  int engine_tick_slot = 0;
};

// Finds every entry point, logging what it finds; fails unless each was found exactly once. With
// an unknown build, tries the signatures of the known ones.
[[nodiscard]] Result<Engine> FindEngine(const gml::mod::Host& host);

// Optional actor hit notification for the Seal warning (research/bosses.md, E).
[[nodiscard]] Result<memory::Address> FindReceiveHit(const gml::mod::Host& host);

// Finds the native typed trade data table lookup (research/shops.md).
[[nodiscard]] Result<memory::Address> FindTradeItemRow(const gml::mod::Host& host);

// The C++ function the native exec thunk of `function` ("Class:Function") calls, by the pattern
// signatures.inc gives for it, searched only inside the thunk (research/engine.md, "Hooking a
// native function"). A member function's thunk calls it through the vtable: `vtable` is its
// class's (0 for a static function). Fails if no pattern is listed for it, it doesn't match once
// there, or a member function's has no vtable.
[[nodiscard]] Result<memory::Address> FindImplementation(std::string_view function,
                                                         memory::Address thunk,
                                                         memory::Address vtable);

// Checks the found addresses against the live engine (the first name is "None", object 0 is
// /Script/CoreUObject, vtable slot 0x3F leads to ProcessEvent) and logs what it sees. False,
// logged, if the engine hasn't started yet: there is nothing to check against.
[[nodiscard]] Result<bool> CheckEngine(const gml::mod::Host& host, const Engine& engine);

}  // namespace cvap::build

#endif  // SRC_BUILD_INCLUDE_BUILD_BUILD_H_
