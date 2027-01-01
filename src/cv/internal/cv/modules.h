// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// What each module of cv/ gives cv.cc, which resolves and hooks them all: private to the layer
// (under internal/, on the include path of cv's own sources only).
#ifndef SRC_CV_INTERNAL_CV_MODULES_H_
#define SRC_CV_INTERNAL_CV_MODULES_H_

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "gml/mod.h"

#include "base/error.h"
#include "base/memory.h"
#ifdef CVAP_DEV
#include "cv/approach.h"
#endif
#include "cv/flow.h"
#include "ue/declare.h"
#include "ue/label.h"

namespace cvap::cv {

// death.cc, flow.cc, instance.cc, items.cc, pickups.cc, player.cc, progress.cc: each module's
// declarations.
[[nodiscard]] ue::Declarations& BossDeclarations();
[[nodiscard]] ue::Declarations& ChestDeclarations();
[[nodiscard]] ue::Declarations& ChestInputDeclarations();
[[nodiscard]] ue::Declarations& DeathDeclarations();
[[nodiscard]] ue::Declarations& FlowDeclarations();
[[nodiscard]] ue::Declarations& OnlineDeclarations();
[[nodiscard]] ue::Declarations& SessionDeclarations();
[[nodiscard]] ue::Declarations& InstanceDeclarations();
[[nodiscard]] ue::Declarations& SingletonDeclarations();
[[nodiscard]] ue::Declarations& HudDeclarations();
[[nodiscard]] ue::Declarations& ItemDeclarations();
[[nodiscard]] ue::Declarations& InventoryDeclarations();
[[nodiscard]] ue::Declarations& PickupDeclarations();
[[nodiscard]] ue::Declarations& PlayerDeclarations();
[[nodiscard]] ue::Declarations& ProgressDeclarations();
[[nodiscard]] ue::Declarations& RestorationDeclarations();
[[nodiscard]] ue::Declarations& GrantDeclarations();
[[nodiscard]] ue::Declarations& NameDeclarations();
[[nodiscard]] ue::Declarations& WorldDeclarations();
// Interns the game object path for article lookup.
[[nodiscard]] Result<ue::FName> StringToName(ue::GameThread game_thread, std::u16string_view text);
// The game's text for `text`; the caller keeps it for the process (ue::FText).
[[nodiscard]] Result<ue::FText> StringToText(ue::GameThread game_thread, std::u16string_view text);
// grants.cc: shows `text` in the field HUD's popup for 3 s. The game gives no answer to check: its
// popup always reports false (research/native-ui.md, "Popup message").
[[nodiscard]] Result<void> ShowFieldPopup(ue::GameThread game_thread, const ue::FText& text);
// names.cc: shared declaration for a scoped text return.
[[nodiscard]] ue::LabelConversion TextConversion();
// inventory.cc: the object at a CodeVein/Content/ asset path through LoadArticle's GetAsset call,
// unclassified, or null. Valid for the current game-thread operation only.
[[nodiscard]] Result<ue::Object> LoadAsset(ue::GameThread game_thread, std::string_view asset);
#ifdef CVAP_DEV
// flow.cc: turns `session-refuse` off (cv::Stop).
void ForgetSyntheticRefusal();
// title_probe.cc: the read-only title probe's declarations (the dispatch's apart, so that its
// failure leaves the rest), its part of each tick while armed (one queued look), and its end at
// cv::Stop.
[[nodiscard]] ue::Declarations& TitleProbeDeclarations();
[[nodiscard]] ue::Declarations& TitleProbeDispatchDeclarations();
void OnTitleProbeTick(ue::GameThread game_thread);
void StopTitleProbe();
// Revert the previous development load's inventory request if its menu is still live.
void RestoreInventoryCursor(ue::GameThread game_thread);
[[nodiscard]] ue::Declarations& PointerDeclarations();
// settings_editor.cc: the private Settings editors, beside the Settings control's group.
[[nodiscard]] ue::Declarations& SettingsEditorDeclarations();
// The dummy read's SetText and Slot, apart from the editor's group.
[[nodiscard]] ue::Declarations& SettingsDummyTrialDeclarations();
[[nodiscard]] ue::Declarations& ProgressCommandDeclarations();
[[nodiscard]] ue::Declarations& CheckPointDeclarations();
[[nodiscard]] ue::Declarations& PositioningDeclarations();
// pickups.cc, chests.cc: what `nearest` and `goto` say of a ground item or a chest, read with
// the module's declarations; absent for any other object or while they aren't resolved.
[[nodiscard]] std::optional<PlacementState> PickupPlacement(ue::GameThread game_thread,
                                                            ue::Object actor);
[[nodiscard]] std::optional<PlacementState> ChestPlacement(ue::GameThread game_thread,
                                                           ue::Object actor);
// bosses.cc: a boss arena's reflected state for `goto`'s arena guard; absent for any other object
// or while the boss declarations aren't resolved.
[[nodiscard]] std::optional<ArenaReading> BossArenaReading(ue::GameThread game_thread,
                                                           ue::Object actor);
#endif

// connection_panel.cc: retire an earlier host generation's passive widget once on load.
void RemovePriorConnectionPanel(ue::GameThread game_thread);

// title.cc: the title label's declarations, and its part of each tick: O(1), queues an attempt
// to mount the label when the game is settled at the title and it isn't up.
[[nodiscard]] ue::Declarations& TitleDeclarations();
void OnTitleTick(ue::GameThread game_thread);
// partner.cc: its declarations and the hook on CharacterHelper:SetBuddy's implementation, which
// it skips when they didn't resolve.
[[nodiscard]] ue::Declarations& PartnerDeclarations();
[[nodiscard]] Result<void> InstallPartnerHooks(const gml::mod::Host& host);
void ForgetPartnerHooks();

[[nodiscard]] ue::Declarations& ShopDeclarations();
[[nodiscard]] Result<void> InstallShopHooks(const gml::mod::Host& host);
void ForgetShopHooks();
void OnShopTick(ue::GameThread game_thread);

// Finds the actor's component by its native class. An empty result value means there is none.
[[nodiscard]] Result<ue::Object> FindComponent(ue::GameThread game_thread, ue::Object actor,
                                               ue::Class component);

[[nodiscard]] Result<void> InstallBossHooks(const gml::mod::Host& host);
void ForgetBossHooks();
void OnBossTick(ue::GameThread game_thread);
// bosses.cc, for the arena gate: whether `actor` is a boss arena with that BossDefeatSymbol, and
// whether an arena is idle (not active, not won, before its first phase); absent for any other
// object or while the boss declarations aren't resolved. Both O(1), copying nothing.
[[nodiscard]] bool IsBossArena(ue::Object actor, std::string_view defeat_symbol);
[[nodiscard]] std::optional<bool> BossArenaIdle(ue::Object actor);
// The arena's AreaActivate trigger volume, empty for any other object or while its own group
// ("boss trigger") isn't resolved.
[[nodiscard]] ue::Declarations& BossTriggerDeclarations();
[[nodiscard]] ue::Object BossArenaTrigger(ue::Object actor);
// The optional hit observer has no part in installing the reward or enforcing the gate.
[[nodiscard]] ue::Declarations& ArenaContactDeclarations();
[[nodiscard]] Result<void> InstallArenaContactHook(const gml::mod::Host& host);
void ForgetArenaContactHook();
void WatchArenaBrush(ue::GameThread game_thread, ue::Object brush);
void OnArenaContactTick(ue::GameThread game_thread);
[[nodiscard]] Result<bool> ConsumeArenaContact(ue::GameThread game_thread, ue::Object brush);
// arena_gate.cc: its declarations, and its part of each tick: O(1) while it holds an arena
// closed, nothing otherwise.
[[nodiscard]] ue::Declarations& ArenaGateDeclarations();
void OnArenaGateTick(ue::GameThread game_thread);
// The world's streaming level whose package `matches`, for the arena gate and the collected
// triggers: whether one is listed, and its level once loaded (empty before). Neither listed nor
// loaded without a world. With the arena gate's declarations only.
struct StreamedLevel {
  bool listed = false;
  ue::Object level;
};
[[nodiscard]] Result<StreamedLevel> FindStreamedLevel(
    ue::GameThread game_thread, const std::function<bool(ue::FName package)>& matches);
// collected_triggers.cc: its declarations.
[[nodiscard]] ue::Declarations& CollectedTriggerDeclarations();
// A primitive component's collision profile name (PrimitiveComponent:GetCollisionProfileName).
[[nodiscard]] ue::FName CollisionProfileName(ue::GameThread game_thread, ue::Object component);

// death.cc: the hook on AIDataManager::OnPlayerDeath, once its declarations resolved; and
// forgetting it in OnShutdown.
[[nodiscard]] Result<void> InstallDeathHooks(const gml::mod::Host& host);
void ForgetDeathHooks();

// items.cc: the hook on ItemComponent::RPCServer_GainItem's implementation, once its declarations
// resolved; and forgetting it in OnShutdown.
[[nodiscard]] Result<void> InstallItemHooks(const gml::mod::Host& host);
void ForgetItemHooks();
[[nodiscard]] std::string ArticleFlag(ue::GameThread game_thread, ue::Object article);

// restorations.cc: the UI's memory lookup supplies context for a same-tick reward grant.
[[nodiscard]] Result<void> InstallRestorationHooks(const gml::mod::Host& host);
void MatchRestorationGain(uint64_t tick, memory::Address article, int32_t count);
void OnRestorationTick(ue::GameThread game_thread);
void ForgetRestorationHooks();

// chests.cc: records a chest's completed opening and joins same-tick progress evidence.
[[nodiscard]] Result<void> InstallChestHooks(const gml::mod::Host& host);
void OnChestTick(ue::GameThread game_thread);
void ForgetChestHooks();

// The replaced chest's award (research/chests.md, "Award call"), in three steps on the game thread:
// its opening arms it (chests.cc), the item input hook names the spawned contents actor whose
// release follows, and the award guard on CharacterHelper:GetItemOrWeaponOrJinkaku (grants.cc)
// withholds the first award after that, once, if it is that actor's. Each is cheap while unarmed.
[[nodiscard]] bool ChestAwardArmed();
void NoteChestContentsInput(ue::Object actor, ue::Object character, bool chest_contents,
                            ue::Object article, int32_t count);
// False to withhold this call. It can't fail: the guard's original must run on any error.
[[nodiscard]] bool AllowAward(ue::Object target, ue::Object article, int32_t count,
                              int32_t grind) noexcept;
// bosses.cc: false to withhold this call, the ruled boss award inside its arena's reward call
// (cv/bosses.h, SetBossRule). It can't fail, as AllowAward.
[[nodiscard]] bool AllowBossAward(ue::Object target, ue::Object article, int32_t count) noexcept;
[[nodiscard]] Result<void> InstallAwardGuard(const gml::mod::Host& host);
void ForgetAwardGuard();
[[nodiscard]] memory::Address AwardGuardTarget();
// The hook on the item chest's input override, which applies the chest's rule (cv/chests.h); after
// the award guard and the pickup hooks, whose bodies it refuses to hook again.
[[nodiscard]] Result<void> InstallChestInputHook(const gml::mod::Host& host);

// pickups.cc: input supplies an actor candidate. The item hook supplies evidence of a gain.
[[nodiscard]] Result<void> InstallPickupHooks(const gml::mod::Host& host);
void ForgetPickupHooks();
struct PickupTarget {
  int slot = 0;
  memory::Address address = 0;
  bool hold_expected = false;
};
// Whether the gain is the one an armed kReplace release makes for its own article and count to
// its inputting character (cv/pickups.h, GroundAward); true once per release. On the game thread
// only: the gain hook calls it after its own thread check.
[[nodiscard]] bool WithholdPickupGain(ue::Object component, ue::Object article, int32_t count);
[[nodiscard]] PickupTarget MatchPickupGain(ue::Object component, ue::Object article, int32_t count,
                                           uint64_t tick);
void KeepPickupFlags(uint64_t tick);
void CollectPickupGain(ue::GameThread game_thread, uint64_t tick, PickupTarget target);
void OnItemTick(ue::GameThread game_thread);
[[nodiscard]] bool ItemGainsPending(ue::GameThread game_thread);
void OnPickupTick(ue::GameThread game_thread);
// A refused input's reason, which the next pickup tick shows once in the field popup; an empty
// reason shows nothing. On the game thread, from an input hook.
void NoteRefusal(std::u16string_view reason);
// Whether `name` is a rule's `text`, as the pickup input compares it: by the name found for it
// before, else in place; nothing if it can't be read. `text` has static storage. On the game
// thread; a save load forgets the names found.
[[nodiscard]] std::optional<bool> IsPlacementName(ue::FName name, std::string_view text);
// Keeps the names found so far, and puts them back: a benchmark's comparisons leave none behind.
void KeepFoundNames();
void RestoreFoundNames();
// Read a trigger's hold state through its component, absent when the component isn't available.
[[nodiscard]] std::optional<bool> ReadTriggerHold(ue::GameThread game_thread, ue::Object actor,
                                                  std::u16string_view name);
// How far the player's interaction with a placement's trigger has come, for the collected
// triggers (cv/collected_triggers.h): kDone once taken or opened (its hold, bGetItem or Opened),
// kBusy while a release or an opening is under way, else kIdle.
enum class TriggerUse : uint8_t { kIdle, kBusy, kDone };
// pickups.cc: a ground item's; chests.cc: an item chest's. Absent for any other object, without
// a hold component, or while the module's declarations aren't resolved. On the game thread.
[[nodiscard]] std::optional<TriggerUse> GroundItemUse(ue::GameThread game_thread, ue::Object actor);
[[nodiscard]] std::optional<TriggerUse> ChestUse(ue::GameThread game_thread, ue::Object actor);

// A queued batch owns one count until its last step, including when a step throws.
class EvidenceStep {
 public:
  explicit EvidenceStep(int& queued) : queued_(queued) {}
  EvidenceStep(const EvidenceStep&) = delete;
  EvidenceStep& operator=(const EvidenceStep&) = delete;
  EvidenceStep(EvidenceStep&&) = delete;
  EvidenceStep& operator=(EvidenceStep&&) = delete;
  ~EvidenceStep() {
    if (!more_) --queued_;
  }
  [[nodiscard]] ue::Step Continue(bool more) {
    more_ = more;
    return more_ ? ue::Step::kMore : ue::Step::kDone;
  }

 private:
  int& queued_;
  bool more_ = false;
};

// progress.cc: the hooks on AppSaveManager's SetGameProgress and SetGameProgressInt, once its
// declarations resolved, and forgetting them; and the flag journal's part of each tick, after
// WatchFlow: acts on the flow's change, if any, and queues the journal's jobs.
[[nodiscard]] Result<void> InstallProgressHooks(const gml::mod::Host& host);
void ForgetProgressHooks();
[[nodiscard]] bool ProgressWritesPending(ue::GameThread game_thread);
void OnProgressTick(ue::GameThread game_thread, const std::optional<FlowChange>& change);

}  // namespace cvap::cv

#endif  // SRC_CV_INTERNAL_CV_MODULES_H_
