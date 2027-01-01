// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

#ifndef SRC_AP_INTERNAL_AP_RUNTIME_H_
#define SRC_AP_INTERNAL_AP_RUNTIME_H_

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gml/archipelago/client.h"

#include "ap/config.h"
#include "ap/delivery.h"
#include "ap/generated.h"
#include "ap/new_game.h"
#include "ap/partner.h"
#include "ap/save_binding.h"
#include "base/error.h"
#include "cv/events.h"
#include "cv/pickups.h"
#include "cv/save.h"
#include "ue/game_thread.h"

namespace cvap::ap::runtime {

namespace archipelago = gml::archipelago;
namespace ev = archipelago::event;
namespace fs = std::filesystem;
inline constexpr std::size_t kEventsPerStep = 16;

// The same actionable reason for the first visible field and refused placements.
inline constexpr std::u16string_view kOnlineMode =
    u"Archipelago: no checks in Online mode, bosses included. Quit to the title and choose "
    u"Offline.";

enum class BindingDiagnostic : uint8_t { kDefault, kHandled, kFollowUp, kLoadFailed };

struct RetiredEvents {
  std::vector<archipelago::Event> events;
  std::size_t reported;
  BindingDiagnostic diagnostic;
};

struct LogValidation {
  std::vector<archipelago::Event> events;
  std::string save_id;
};

enum class CreationPhase : uint8_t {
  kNone,
  kAwaitingPreparation,
  kWriteInterrupted,
  kReadbackPending,
  kPrepared,
};

struct PendingCreation {
  // SaveBinding::Create generates 16 hexadecimal characters in the pinned library.
  std::array<char, 16> save_id{};
  int32_t slot = -1;
  CreationPhase phase = CreationPhase::kNone;
};

// A delivery whose game effect (or hold) ran but whose report the library did not record. Only
// the report is repeated, never the grant (archipelago/SPEC.md, "Own-world items at pickup").
struct PendingReport {
  archipelago::ItemBatch::Mode mode;
  archipelago::Item item;
  bool applied;
  archipelago::HoldKind kind;
  std::string_view reason;
  std::size_t growth;
};

struct PickupIdentity {
  int32_t slot;
  std::string save_id;
};

// Presentation only: why the loaded character can't play Archipelago, told once in its field with
// a room configured. kOtherRoom comes from the library's BindingProblem for the attached binding
// and is dropped by the next Connected event; every reason is dropped when the load ends.
enum class LoadNotice : uint8_t { kNone, kNoRecord, kUnreadable, kOtherKind, kOtherRoom };

// Presentation only. The server broadcasts the winning team and slot to the whole room.
enum class GoalNotice : uint8_t { kWaiting, kPending, kConsumed };

struct Saves {
  // Protects the client and reload state against shutdown during a save hook. A nested
  // save request on the game thread enters recursively and is rejected during preparation.
  std::recursive_mutex mutex;
#ifdef CVAP_DEV
  // Invalidate open field panels on departure, load, attachment and binding.
  // This can reject a snapshot. Only reading the carrier can verify one.
  uint64_t identity_generation = 0;
#endif
  std::unique_ptr<archipelago::Client> client;
  // The consent (ap/new_game.h) of this client, the one owner of its BindProposed: made with
  // the client, dropped with it; each verified attachment Tracks its character anew.
  NewGameConsent consent;
  // The latest explicit connection request, for CancelBindRequest.
  std::optional<BindRequest> bind_request;
  uint64_t bind_requests = 0;
  uint64_t bind_generation = 0;
  std::optional<ev::Connected> pending_room;
  std::optional<archipelago::Config> client_config;
  std::optional<archipelago::SaveBinding> initial_binding;
  std::optional<Connection> connection;
  std::optional<LogValidation> log_validation;
  std::string failed_unbound_log;
  std::string collected_error;  // the collected triggers' last failure logged (collected_due)
  std::optional<std::string> first_snapshot_id;
  uint64_t first_save_attempt = 0;
  uint64_t save_attempt_sequence = 0;
  // Ground evidence not yet given to Check(), by character and kind of room: in host state
  // across a reload, here when the host has none. Lost when the game exits.
  std::map<std::string, LegacyPickups> local_pickups;
  std::map<std::string, GroundSet> local_extra_pickups;
  std::optional<PendingPickups> attached_pickup;
  // The goal boss's victory not yet given to Goal(), kept the same way beside the pickup
  // evidence: by character and kind of room, across a reload and a busy departure.
  std::map<std::string, bool> local_goals;
  bool* attached_goal = nullptr;
  int goal_team = -1;
  int goal_slot = -1;
  GoalNotice goal_notice = GoalNotice::kWaiting;
  // Evidence taken in provisional_slot before the character's save ID was known.
  GroundSet provisional_pickups = 0;
  // Evidence taken while the slot lookup failed: given to the next adopted slot, dropped by a
  // refused one.
  GroundSet unresolved_pickups = 0;
  // The attached character's placements the library has logged or the server checked.
  GroundSet reported_pickups = 0;
  std::optional<PickupIdentity> blocked_pickup;
  // Host-owned retry identity for creation interrupted by a DLL reload.
  PendingCreation* creation = nullptr;
  std::vector<archipelago::Event> events;
  std::list<RetiredEvents> confirmation_events;
  std::list<RetiredEvents> retired_events;
  std::size_t next_event = 0;
  std::chrono::steady_clock::time_point next_attachment;
  std::optional<Error> attachment_error;
  std::optional<int32_t> provisional_slot;
  std::optional<int32_t> slot;
  std::optional<int32_t> created_slot;
  std::optional<cv::SaveRequest> deferred;
  std::optional<PendingReport> pending_report;
  // A check whose Check() asked for the same report again (CheckResult::kRetryGrantReport).
  std::optional<int64_t> retry_grant_report;
  // Presentation only. Unsent and restored checks must still be missing on connection.
  // Checks already sent in this attachment wait for CheckConfirmed, then for both names.
  GroundSet awaiting_poll = 0;
  GroundSet awaiting_connection = 0;
  GroundSet awaiting_confirmation = 0;
  // One entry per confirmed local check, in confirmation order. Only the current
  // attachment's reported placements can enter this queue.
  std::vector<Ground> outbound;
  uint32_t outbound_wait_ticks = 0;
  // The Regen option the character's deliveries follow; it outlives a disconnection.
  RegenMode regen_mode = RegenMode::kUnknown;
  // The client's current connection's Regen option, once the mod has handled its Connected
  // event. A save unloaded and another loaded on the same connection get no second one.
  std::optional<RegenMode> room_regen;
  // Whether the slot data follows the generated room's contract, the same way: the character's
  // deliveries in a generated room wait for a compatible room (ap/generated.h).
  bool slot_compatible = false;
  std::optional<bool> room_compatible;
  // Whether the room enables the locker Coin, the same way; empty until compatible slot data is
  // read, and the Coin's evidence waits rather than being reported or dropped.
  std::optional<bool> extra_pickups;
  std::optional<bool> room_extra_pickups;
  // Whether the bound character's room gates Oliver on his Seal, the same way (OliverSeal).
  std::optional<bool> oliver_seal;
  std::optional<bool> room_oliver_seal;
  // Whether the attached save holds the Seal (OliverSealReceived): read from the binding once it
  // is needed, and again only after an attachment or a recorded Seal; empty until then, or while
  // the client can't list the save's receipts.
  std::optional<bool> seal_received;
  // The bound character's room's partner option, the same way: empty until it is read, and the
  // mod then leaves the partner alone (ap/partner.h).
  std::optional<PartnerSetting> partner;
  std::optional<PartnerSetting> room_partner;
  // A partner check is due: a new character or connection, the field settled again, or a SetBuddy
  // call. It waits for a safe point, tried every kPartnerRetryTicks; nothing runs while none is
  // due.
  bool partner_due = false;
  bool partner_queued = false;
  bool partner_in_field = false;
  uint32_t partner_wait_ticks = 0;
  uint64_t partner_changes = 0;
  std::optional<PartnerRemoval> partner_removal;
  // Oliver's arena gate (cv/arena_gate.h): due on a new settled field, a new connection or
  // character, and a recorded Seal, each tried at the next tick; a deferred attempt (no quiet
  // field yet, the arena's level not loaded, the trigger occupied) waits gate_wait_ticks before
  // the next. A direct denial can queue the same job just for the warning.
  bool gate_due = false;
  bool gate_queued = false;
  bool gate_in_field = false;
  uint32_t gate_wait_ticks = 0;
  // The collected triggers (cv/collected_triggers.h): due on a new settled field while anything
  // is collected or held, and when CollectedElsewhere, read every collected_poll_ticks, changes
  // from the set the last attempt saw; a deferred attempt (no quiet field, the level not loaded, a
  // trigger in use, another slot active) waits collected_wait_ticks before the next. A failed
  // attempt is tried once more after the same wait (collected_failure_retried), then not until an
  // attempt sets the triggers, the set changes (seen by the poll or the job) or a new field; a
  // deferral keeps that state, and a failure the same as the last since then isn't logged.
  bool collected_due = false;
  bool collected_failure_retried = false;
  bool collected_queued = false;
  bool collected_in_field = false;
  uint32_t collected_wait_ticks = 0;
  uint32_t collected_poll_ticks = 0;
  GroundSet collected_seen = 0;
  std::size_t catch_up_applied = 0;
  uint32_t hold_check_ticks = 0;
  BindingDiagnostic event_diagnostic = BindingDiagnostic::kDefault;
  // A bound attachment or a new binding successfully published to the carrier. Keep through
  // departure until the last report for that character.
  bool binding_active = false;
  bool connection_suppressed = false;
  bool log_blocked = false;
  bool log_validation_queued = false;
  // The character is unbound or bound to a room of the configured kind of checks.
  bool pickup_eligible = true;
  bool pickup_queued = false;
  bool departing = false;
  bool retiring_queued = false;
  bool polling_queued = false;
  bool attempted = false;
  // This load's attempt read the game's Online mode, so nothing attached; with a room configured,
  // the refusals and a one-time field warning say why. Wait through fades and menus.
  bool online_load = false;
  bool online_warning_done = false;
  bool online_warning_queued = false;
  uint32_t online_warning_wait_ticks = 0;
  LoadNotice load_notice = LoadNotice::kNone;
  bool load_notice_shown = false;
  bool load_notice_queued = false;
  uint32_t load_notice_wait_ticks = 0;
  bool retried_attachment = false;
  bool attachment_delayed = false;
  bool first_attachment = true;
  bool loading_queued = false;
  bool awaiting_initial_snapshot = false;
  bool loaded_from_title = false;
  bool preparing = false;
  bool applying = false;
  bool snapshot_blocked = false;
  bool new_game = false;
  bool new_game_saved = false;
  bool first_save_started = false;
  bool at_title = false;
  bool delivery_queued = false;
  // Whether the last delivery step found the game ready: a change to ready is a safe point.
  bool delivery_ready = false;
  bool temporary_holds = false;
  // The binding has no room for the next delivery; resumes on the next character load.
  bool delivery_full = false;
};

Saves& State();

#ifdef CVAP_DEV
// Closing a disappearing form retires only its own connection. A proposal may
// already have arrived while the player was still looking at the waiting view.
void DismissBindRequest(ue::GameThread thread, const BindOwner& owner, const BindRequest& request);
#endif

// The attached eligible character isn't bound yet: it takes no check, reward or grant until
// the player consents to an offer and the binding is committed (docs/scope.md).
[[nodiscard]] bool AwaitingConsent(const Saves& state);

// Callers hold state.mutex for helpers that take Saves. The OnGameThread queue callbacks
// take the mutex themselves before using the runtime state.
// Whether `slot` can be the new character's; it takes the evidence taken while the slot was
// unknown, or drops that evidence when refused.
[[nodiscard]] bool AdoptNewSlot(Saves& state, int32_t slot);
[[nodiscard]] Result<void> RequireAttachedField(ue::GameThread game_thread, int32_t slot);
// The attached slot in a settled Offline field, whatever the session: where the game has already
// given a pickup whose evidence is kept while its report waits for a quiet session. It does not
// authorize any of Archipelago's effects: those need RequireAttachedField.
[[nodiscard]] Result<void> RequireAttachedSlotForEvidence(ue::GameThread game_thread, int32_t slot);
void ResumeAttachment(Saves& state, std::chrono::steady_clock::time_point now);
// An interrupted creation needs a title load before the runtime can attach.
[[nodiscard]] bool NeedsTitleLoad(const Saves& state);
[[nodiscard]] Result<void> KeepPickupForCarrier(ue::GameThread game_thread, Saves& state,
                                                int32_t prepared_slot, std::string_view save_id,
                                                GroundSet placements);
ue::Step LoadOnGameThread(ue::GameThread game_thread);
// WithBinding's operation for a caller that holds state.mutex. With a pending report it runs
// only that report's repeat, despite the blocked snapshot the failed report left.
[[nodiscard]] Result<void> ApplyWithBinding(
    ue::GameThread game_thread, Saves& state, std::size_t max_growth,
    const std::function<Result<void>(archipelago::Client&)>& apply);

// Whether the config asks for the #19 rig's checks and items rather than a generated room's.
[[nodiscard]] bool RigChecks(const Saves& state);
// The room kind a new consent may offer: the config's checks= (RigChecks), fixed for its life.
[[nodiscard]] NewGameMode ConsentMode(const Saves& state);
// The location `placement` reports in the configured kind of room, if it is a check there.
[[nodiscard]] std::optional<int64_t> PickupLocation(const Saves& state, Ground placement);
// Returns the pending placements for this save ID and the configured kind of room, using host
// state across reload.
[[nodiscard]] PendingPickups PickupForBinding(Saves& state, std::string_view save_id);
// The same character's pending victory, beside its pickup evidence.
bool& GoalForBinding(Saves& state, std::string_view save_id);
// Whether the attached character has a victory not yet given to Goal() that can be reported now:
// not while the snapshot or the log is blocked, as for the pickup evidence.
[[nodiscard]] bool GoalReportable(const Saves& state);
bool OwnsPickup(const Saves& state);
// OliverEntryFor's policy, for a caller that holds state.mutex.
[[nodiscard]] OliverEntry OliverEntryOf(Saves& state);
// Whether a pending placement can be reported now: the Coin waits for its room's setting.
bool HasUnreportedPickup(const Saves& state);
void ReconcilePickup(Saves& state, const archipelago::Client& client, bool bound);
[[nodiscard]] Result<void> RecordPickup(ue::GameThread game_thread, Saves& state,
                                        const cv::PickupEvidence& pickup);
// The chest's evidence, kept as RecordPickup keeps a ground placement's: one withheld award with
// its persistent hold true (OpenedChest). A withheld award without it is an error: the character
// got neither the item nor the check.
[[nodiscard]] Result<void> RecordChest(ue::GameThread game_thread, Saves& state,
                                       const cv::ChestOpened& opened);
// Report unexpected vanilla awards. A withheld reward was recorded in the guard itself.
[[nodiscard]] Result<void> CheckBossAward(const Saves& state, const cv::BossRewards& rewards);
// Keeps the victory of the goal boss's final-phase reward call (IsGoal) when the game gave the
// award, for the attached character in its Offline field; a withheld award's victory was kept in
// the guard (KeepOliverCheck). Never from a check, a flag, a grant or the server. A win the mod
// can't attribute is an error: no goal is recorded.
[[nodiscard]] Result<void> RecordGoal(ue::GameThread game_thread, Saves& state,
                                      const cv::BossRewards& rewards);
// Reports the kept victory once the attached character's Offline field is quiet.
void ReportActiveGoal(ue::GameThread game_thread, Saves& state);
// Oliver's rule: replaced for an attached character of the configured kind of room in which he
// is a check; none (vanilla) without a config, for the rig, for a character proven to have no
// binding, for one of another kind of room, and while the attachment isn't known. A boss can't be
// refused at its reward: the fight is the commit point (research/bosses.md, "Oliver: the reward
// replacement").
[[nodiscard]] std::optional<cv::BossRule> BossRuleFor(const Saves& state);
// What `placement`'s pickup gives now (cv::GroundAward): replaced only when RecordPickup will keep
// its evidence for a check of the attached character's room, refused while that can't be known
// or recorded, and vanilla outside Archipelago play or where it is no check.
[[nodiscard]] cv::GroundRule GroundRuleFor(const Saves& state, Ground placement);
// A chest's rule as GroundRuleFor gives it, except vanilla wherever it is no check, before the
// attachment is asked; none without a config, which leaves the chest to the game (or to a
// development command).
[[nodiscard]] std::optional<cv::GroundRule> ChestRuleFor(const Saves& state, Ground chest);
// Gives cv/ this tick's rules for the ground placements, the chests and Oliver.
void PublishGroundRules(ue::GameThread game_thread, const Saves& state);
void ReportActivePickup(Saves& state);
// Reports through the departing character's live client before that attachment is released.
void ReportDepartingPickup(Saves& state);
// Ends a departing character's attachment: its pending check is reported if the session reads
// quiet now, and kept in the host otherwise. On the game thread, after its log validation.
void FinishDeparture(ue::GameThread game_thread, Saves& state);
ue::Step SendPickupOnGameThread(ue::GameThread game_thread);
// Restores only pending local checks at attachment, before connecting.
void RestoreOutbound(Saves& state, const archipelago::Client& client);
// Arms unsent and restored checks only if the matching server still lists them as missing.
void ArmPendingChecks(Saves& state, const ev::Connected& connected);
// Accepts a confirmation only for a waiting placement confirmed in the current attachment.
void ConfirmOutbound(Saves& state, int64_t location);
// Tries one ready notice in the attached field. Missing names wait across reconnects.
void ShowOutbound(ue::GameThread game_thread, Saves& state);
// Requires an engaged log_validation. Clears it after draining the last batch.
void ValidateLogStep(Saves& state);
ue::Step ValidateLogOnGameThread(ue::GameThread game_thread);

void ReportDiagnostic(const archipelago::Event& event, BindingDiagnostic diagnostic);
void ReportDiagnostics(const std::vector<archipelago::Event>& events, std::size_t first,
                       std::size_t last,
                       BindingDiagnostic diagnostic = BindingDiagnostic::kDefault);
void ScheduleRetirement(Saves& state);
void RetireCurrentEvents(Saves& state);
// Loads the verified character into the runtime's client and queues its unbound-log diagnostics.
// `consent` is `client`'s: it observes both Polls and Tracks the character after LoadSave.
[[nodiscard]] Result<void> Attach(Saves& state, archipelago::Client& client,
                                  const archipelago::SaveBinding& binding, NewGameConsent& consent);
// Requires a live attached client. Opens the connection after log validation has cleared.
void ConnectAttached(Saves& state);
// Requires a live client. Releases its save and requests disconnect if it owned the attachment.
void Detach(Saves& state, bool attached);
ue::Step PollOnGameThread(ue::GameThread game_thread);

// Whether deliveries or their repeated reports wait for the game thread.
[[nodiscard]] bool DeliveryPending(Saves& state);
// Applies one item, or repeats one report, per step while the game stays ready.
ue::Step DeliverOnGameThread(ue::GameThread game_thread);
// A new slot connection: the room's Regen option and a safe point for held items.
void OnConnected(Saves& state, const ev::Connected& connected);
// The connection closed: the next character waits for the next Connected event's option.
void OnDisconnected(Saves& state);
// Forgets the delivery state of the previous character.
void ResetDelivery(Saves& state);

// The partner check's part of each tick in a settled field, with no game call: queues
// PartnerOnGameThread while a check or a delayed removal is due (ap/partner.h). OnTick clears
// partner_in_field on the frames outside a field, so each settled field is checked once.
void QueuePartnerCheck(Saves& state);
ue::Step PartnerOnGameThread(ue::GameThread game_thread);

// The Oliver gate's part of each tick in a settled field, with no game call: queues
// OliverGateOnGameThread for a due gate or a pending denial. OnTick clears gate_in_field outside a
// field. The job closes the arena unless OliverEntryOf says open, and opens only what it closed.
void QueueOliverGate(Saves& state);
ue::Step OliverGateOnGameThread(ue::GameThread game_thread);

// The ground items whose checks the room has collected for the attached character in the configured
// kind of room. Includes the Coin only where `extra_pickups` is on. Excludes this character's
// own take while its evidence is kept. Empty without the config, a client or an attached
// eligible character. Library state only, no game call.
[[nodiscard]] GroundSet CollectedElsewhere(const Saves& state);
// The collected triggers' part of each tick in a settled field, with no game call and the
// client read only every few ticks: queues CollectedTriggersOnGameThread while due. OnTick clears
// collected_in_field outside a field. The job hides CollectedElsewhere's triggers in a quiet
// Offline field of the attached slot, nothing for another slot, and shows what it hid once unlisted
// (cv/collected_triggers.h).
void QueueCollectedTriggers(Saves& state);
ue::Step CollectedTriggersOnGameThread(ue::GameThread game_thread);

}  // namespace cvap::ap::runtime

#endif  // SRC_AP_INTERNAL_AP_RUNTIME_H_
