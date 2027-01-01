// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INCLUDE_AP_GENERATED_H_
#define SRC_AP_INCLUDE_AP_GENERATED_H_

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>

#include "gml/archipelago/items.h"

#include "ap/delivery.h"
#include "cv/bosses.h"
#include "cv/events.h"

namespace cvap::ap {

// A room the apworld generated from the shared catalog (data/README.md), which a character joins
// without `checks=delivery-rig`. Its IDs never overlap the #19 rig's (data/README.md, "ID
// allocation").

// The shared item's article and grant count, or for a seal, mod state with no game effect.
[[nodiscard]] std::optional<Delivery> GeneratedDelivery(int64_t item);

// Whether the loaded save holds Oliver's Seal, mod state the save's receipts carry
// (docs/scope.md, "What is randomized"): an applied receipt of it in `items`, the client's
// ReceivedItems() (Received(k): below N and not held), or a Found Seal the binding's pickups
// record before its server entry arrives. Both live in the binding, which rolls back with the
// save. Whether the room needs the Seal is OliverSeal's.
[[nodiscard]] bool OliverSealReceived(const gml::archipelago::SaveBinding& binding,
                                      std::span<const gml::archipelago::Item> items);

// The catalog's placements the mod reports (data/catalog.json, data/underground.json): the 27
// ground items, from pickup evidence, the locker Coin among them a check only where the room's
// `extra_pickups` setting enables it; the six chests, from their openings; and Oliver's reward,
// from his final-phase reward call. Chests and Oliver share the ground placements' set and paths,
// only their evidence and their rules' hooks differ (cv/chests.h, cv/bosses.h).
// A placement is its bit's number. The five preview placements keep the bits older builds saved;
// the others take the next bits in check ID order, so an added check takes a new bit.
enum class Ground : uint8_t { kAdd4 = 0, kUc4 = 1, kCoin = 2, kFirstChest = 3, kOliver = 4 };

// How many placements the catalog has (research/checks-rcu.md, "Underground catalog"); generated.cc
// checks it against the catalog.
inline constexpr std::size_t kPlacementCount = 34;
// Every placement, in catalog order: the order they are reported in.
[[nodiscard]] std::span<const Ground> ReportedPlacements();
// The ground placements in catalog order, whose rules the pickup input applies (cv/pickups.h).
[[nodiscard]] std::span<const Ground> GroundPlacements();
// The chest placements in catalog order, one ChestRules slot each in this order (cv/chests.h).
[[nodiscard]] std::span<const Ground> ChestPlacements();

// A set of Ground placements as bits.
using GroundSet = uint64_t;

[[nodiscard]] constexpr GroundSet Bit(Ground placement) {
  return GroundSet{1} << static_cast<uint8_t>(placement);
}
static_assert(kPlacementCount <= std::numeric_limits<GroundSet>::digits);

// The pending placements the host keeps across a reload, in the one byte its version 2 key has
// always held: older builds read and write the same block, and the host gives no block to a
// request of another size. The byte is the only copy, so whichever build runs last decides it.
using LegacyPickups = uint8_t;
// Only the five older builds know: one would take another bit for a pickup it can't report.
inline constexpr GroundSet kLegacyPlacements = Bit(Ground::kAdd4) | Bit(Ground::kUc4) |
                                               Bit(Ground::kCoin) | Bit(Ground::kFirstChest) |
                                               Bit(Ground::kOliver);
inline constexpr GroundSet kExtraPlacements =
    ((GroundSet{1} << kPlacementCount) - 1) & ~kLegacyPlacements;
static_assert(kLegacyPlacements <= std::numeric_limits<LegacyPickups>::max());

// `placements` as the byte stores them: a placement above its bits stays out of it.
[[nodiscard]] constexpr LegacyPickups Legacy(GroundSet placements) {
  return static_cast<LegacyPickups>(placements & kLegacyPlacements);
}

// Non-owning view of one character's pending checks. Only the extra placements supported
// by the current catalog belong to this build. Each bit has exactly one writable home.
class PendingPickups {
 public:
  explicit PendingPickups(LegacyPickups& preview) : preview_(&preview) {}
  PendingPickups(LegacyPickups& preview, GroundSet& extra, GroundSet mask)
      : preview_(&preview), extra_(&extra), mask_(mask & ~kLegacyPlacements) {}

  [[nodiscard]] GroundSet Read() const {
    return Legacy(*preview_) | (extra_ == nullptr ? 0 : *extra_ & mask_);
  }

  void Store(GroundSet pending) const {
    *preview_ = Legacy(pending);
    if (extra_ != nullptr) *extra_ = (*extra_ & ~mask_) | (pending & mask_);
  }

  void Add(GroundSet bits) const { Store(Read() | bits); }
  void Remove(GroundSet bits) const { Store(Read() & ~bits); }

 private:
  LegacyPickups* preview_;
  GroundSet* extra_ = nullptr;
  GroundSet mask_ = 0;
};

// The placement that persistent hold evidence is of, matched by its level and actor against the
// catalog's placement key (`Level.Actor`), never by the item or flag it gives. A gain or a hold
// write that isn't the saved one proves no pickup: a replaced award has no gain (cv/pickups.h).
[[nodiscard]] std::optional<Ground> GroundPickup(const cv::PickupEvidence& pickup);

// The chest placement an opening is of, matched by its catalog key as GroundPickup matches, and
// only from the evidence the replaced award leaves: the game's award withheld and the chest's
// persistent hold true afterwards (research/chests.md, window 2). No ground placement matches.
[[nodiscard]] std::optional<Ground> OpenedChest(const cv::ChestOpened& opened);

// The boss placement whose catalog key is `defeat_symbol`. Only its reward call with the game's
// award withheld is its check (KeepOliverCheck); a defeat alone never is.
[[nodiscard]] std::optional<Ground> BossOf(std::string_view defeat_symbol);

// Whether `defeat_symbol` is the catalog goal's boss (`goal_location`). Its final-phase reward
// call is the goal's victory, whether the award was withheld or the game's; nothing else is.
[[nodiscard]] bool IsGoal(std::string_view defeat_symbol);

// cv/'s rule for a boss placement's vanilla reward: its defeat symbol and the catalog's vanilla
// item and count, which the arena's one host row must be.
[[nodiscard]] cv::BossRule BossRuleOf(Ground placement);

// The level and actor of `placement`'s catalog key, with static storage.
struct GroundActor {
  std::string_view level;
  std::string_view actor;
};
[[nodiscard]] GroundActor GroundActorOf(Ground placement);

// The catalog location the mod reports in a generated room for `placement`; the rig reports only
// Add4, as kRigPickup.
[[nodiscard]] int64_t GroundLocation(Ground placement);

// Whether the Connected slot data follows the preview contract the mod was built with
// (data/README.md, "Preview slot data contract"): slot data version 1, the packaged data version,
// the catalog's goal and an explicit boolean for every packaged feature.
[[nodiscard]] bool SlotCompatible(std::string_view slot_data);

// Whether compatible slot data enables the locker Coin; empty for slot data the mod can't read,
// so the Coin's availability is never guessed.
[[nodiscard]] std::optional<bool> ExtraPickups(std::string_view slot_data);

// Whether compatible slot data gates Oliver on his Seal; empty for slot data the mod can't read.
[[nodiscard]] std::optional<bool> OliverSeal(std::string_view slot_data);

// Whether a character may enter Oliver's arena (docs/scope.md, "What the logic uses"), from its
// room's `oliver_seal` setting and its save's Seal receipt (OliverSealReceived). Open outside
// Archipelago play, in the rig, in a room without the gate, and wherever the save holds the Seal,
// also before the room's setting is read; kSealMissing while an enabled gate's Seal isn't
// received; kUnknown while the attachment, the kind of room, or the setting and the receipts can't
// be read, and for a room refused as incompatible since the load. A checked reward, the goal or a
// game flag never opens it.
enum class OliverEntry : uint8_t { kOpen, kSealMissing, kUnknown };

// The room's `partner` option (docs/scope.md, "Partner"): kNone sets aside a partner the player
// chose in the Underground, kVanilla leaves the game's own behaviour.
enum class PartnerSetting : uint8_t { kVanilla, kNone };

// Reads `partner` from the Connected slot data (data/README.md, "Preview slot data contract"). A
// room generated before the option has none and keeps the game's behaviour, kVanilla; any other
// value, or slot data the mod can't read, is empty, and the mod then changes nothing.
[[nodiscard]] std::optional<PartnerSetting> ParsePartner(std::string_view slot_data);

// The checks an unbound character has logged or holds as pending evidence, by kind of room.
struct OwnedChecks {
  bool rig = false;
  bool generated = false;
};

// Whether an unbound character may bind to the proposed slot. Rig checks, logged or configured,
// stay in Vein's slot of the #19 room; any other character binds only to a generated room with
// compatible slot data, so neither kind of check is reported to the other kind of room.
[[nodiscard]] bool BindingAllowed(bool rig_configured, OwnedChecks owned, bool slot_compatible,
                                  std::string_view seed, int slot);

// Whether a bound character's room takes the configured kind of checks.
[[nodiscard]] bool BoundRoomMatches(bool rig_configured, std::string_view seed, int slot);

}  // namespace cvap::ap

#endif  // SRC_AP_INCLUDE_AP_GENERATED_H_
