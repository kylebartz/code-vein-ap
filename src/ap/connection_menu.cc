// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#include "ap/connection_menu.h"

#include <mutex>
#include <string>
#include <variant>

#include "gml/archipelago/items.h"

#include "ap/runtime.h"
#include "ap/save_binding.h"
#include "cv/flow.h"
#include "cv/save.h"
#include "cv/save_record.h"
#include "ue/game_thread.h"
#include "ue/ue.h"

namespace cvap::ap {
namespace {

// A malformed name must not become a different name when converted for native text.
bool Displayable(const std::string& value) {
  return !value.empty() && ue::ToUtf8(ue::ToUtf16(value)) == value &&
         value.find_first_of("\r\n\0", 0, 3) == std::string::npos;
}

}  // namespace

bool DisplayableRoom(const std::string& seed, int slot, const std::string& slot_name) {
  // SaveBinding::Encode and Decode reserve a single dash for an unbound seed
  // (game-mod-libs archipelago/src/items.cc). Reject it before committing any checks.
  return slot > 0 && seed != "-" && Displayable(seed) && Displayable(slot_name);
}

MenuIdentity ReadMenuIdentity(ue::GameThread game_thread) {
  game_thread.Check();
  if (!CharacterReady(game_thread) || cv::AtTitle(game_thread)) return UnverifiedCharacter{};

  // The game can replace a character in the same slot. Check the live carrier again without
  // invoking attachment, which can change pickup ownership and connect to a room.
  const auto record = cv::ReadSaveRecord(game_thread);
  if (!record) return UnverifiedCharacter{};

  auto& state = runtime::State();
  const std::scoped_lock lock(state.mutex);
  if (!state.client || !state.slot || state.departing) return UnverifiedCharacter{};
  const auto encoded = cv::DecodeSaveRecord(*state.slot, *record);
  if (!encoded || !*encoded) return UnverifiedCharacter{};
  const auto saved = gml::archipelago::SaveBinding::Decode(**encoded);
  // Decode accepts arbitrary IDs. The binding contract requires 16 hex digits
  // (game-mod-libs archipelago/SPEC.md, "The binding").
  if (!saved || saved->save_id.size() != 16 ||
      saved->save_id.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
    return UnverifiedCharacter{};
  }

  const auto attached = state.client->Binding();
  if (saved->save_id != attached.save_id || saved->slot != attached.slot ||
      saved->seed != attached.seed || saved->slot_name != attached.slot_name) {
    return UnverifiedCharacter{};
  }

  if (!saved->Bound() && saved->slot == -1 && saved->slot_name.empty()) return UnboundCharacter{};
  if (!DisplayableRoom(saved->seed, saved->slot, saved->slot_name)) {
    return UnverifiedCharacter{};
  }
  return BoundCharacter{.seed = saved->seed,
                        .slot_name = saved->slot_name,
                        .slot = saved->slot,
                        .save_id = saved->save_id};
}

// ReadMenuIdentity rechecks both the native carrier and the attachment. Game-thread actions
// cannot interleave with another load, but the player may still be looking at an old panel.
bool MatchesPanel(ue::GameThread game_thread, const BoundCharacter& shown) {
  const auto current = ReadMenuIdentity(game_thread);
  const auto* bound = std::get_if<BoundCharacter>(&current);
  return bound != nullptr && bound->slot == shown.slot && bound->save_id == shown.save_id &&
         bound->seed == shown.seed && bound->slot_name == shown.slot_name;
}

}  // namespace cvap::ap
