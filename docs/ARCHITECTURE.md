# Architecture

How the client mod (`src/`) is built **today**. The plan (the layers still to come and the
contracts between them) is in [scope.md](scope.md#internal-structure-interfaces-to-build); this
file changes with the code that changes the structure. Rules for writing the code:
[standards/](standards/README.md).

## Layers

The mod is one DLL, `code-vein-ap.dll`, made of layers. Each layer is a folder of `src/` and a
static library (`cvap::<layer>`, made by `cvap_layer` in `cmake/options.cmake`) that links only the
layers listed for it. A layer's public headers are in `src/<layer>/include/<layer>/`, included as
`"<layer>/file.h"`, so including a layer it may not use fails to compile. Every layer may use the
C++ standard library and Win32. A target that builds without the DLL (`CODE_VEIN_AP_DLL=OFF`: the
`native*` presets on Linux and macOS, `msvc-test` on Windows) builds only the layers' portable
sources, and the unit tests against them (`tests/`, below).

| Layer | Is | May use | Built into |
|---|---|---|---|
| `base/` | the boundaries every layer goes through: game memory (`memory`), the entry functions and hooks (`entry`), the error type (`error`), Win32 handles (`win32`) | game-mod-libs' `gml::mod` (logging, hooks) | every build |
| `build/` | build detection, byte signatures, the engine's entry points: the one place for anything that depends on the game's build | `base/`, `gml::mod` | every build |
| `ue/` | the engine layer, game-agnostic: typed handles to objects, names, classes, reflection, the engine's containers, declarations of a game's types, calling a `UFunction` and hooking a native one, the game thread and its token, the type dump | `base/`, `gml::mod` | every build |
| `cv/` | the game layer: Code Vein's systems, one module each, which owns its declarations of the game's types and its hooks and exposes typed handles ([standards/game-types.md](standards/game-types.md)) | `ue/`, `base/`, `gml::mod` | every build |
| `ap/` | Archipelago config, connection, check reporting, character binding lifecycle and item delivery | `cv/`, `ue/`, `base/`, `gml::mod`, `gml::archipelago`, the client's pinned nlohmann/json headers to read slot data, and `shared_data.h`, generated at configure time from `data/catalog.json` and `data/underground.json` | DLL and portable tests with the same pinned client |
| `dev/` | development diagnostics (the freeze watchdog, the exception log) and the development commands with their registry | `build/`, `cv/`, `ue/`, `base/`, `gml::mod`, dbghelp | development builds only (`task package` checks a release DLL holds no command) |
| `code_vein_ap.cc` | the DLL: `OnInit` and `OnShutdown`, which only wire the layers together | everything above | every build |

`ue/` gets the engine's addresses from `code_vein_ap.cc` (`ue::SetGlobals`), not from `build/`
itself, so it doesn't depend on the build layer; the same way, it finds a native function's
implementation through the finder it is given there (`build::FindImplementation`). `cv/` starts at
the engine's first tick, which `code_vein_ap.cc` hands it (`cv::OnFirstTick`, given to
`ue::StartGameThread` with `cv::OnEveryTick`, which runs every tick, the first included, after
the first-tick function). The layers planned
next (`ui/`, `data/`) are added here, with their edges, in the change that creates them.

Pickup collection publishes sufficient gain or hold evidence on the game thread. For a placement
the AP layer replaces, the game's award is withheld at the release, and only the persistent hold
write that follows is evidence. AP uses the
character binding's save ID to associate validated evidence with plain host state. Evidence
collected before validation stays with the current field session until the mod reads the carrier.
A budgeted game-thread job appends the check to the library log, using the previous attachment
if the character is leaving.
Host state retains the evidence until a fresh client reads it from the bound slot's log,
so a temporarily unwritable log can recover after hot reload. A late confirmation from a
previous attachment cannot clear that evidence.
Before connecting an unbound character, the queue processes check-log diagnostics in bounded
steps and leaves the socket closed if the log cannot be read.
For a new Offline character, AP waits for the native async character task and the settled
transition through the game's first-save gate. It checks the slot and ID against the prepared
snapshot before attaching. A native saved-data load from the title also verifies the ID.
Host state keeps this proof across hot reloads for that saved character.
Readiness, attribution of new pickups and binding mutation require a settled Offline field
and a resolved native slot matching the attachment. Readiness, binding mutation and pickup
reports also require a quiet session (`cv::RequireQuietSession`: no rescue signal, co-op or
other player); a pickup's evidence is kept while the session is busy and reported once quiet.
A departure in an unsafe session detaches without the report and keeps the evidence by save ID;
at shutdown `ap::FinishChecks` reports a pending check on the game thread only if the session
reads quiet then, and `ap::Stop`, off it, reports none.
It also keeps the phase of an unfinished Offline creation. A reload in AvatarCreation can
resume preparation. An interrupted carrier write can be retried with the retained slot and
ID. Once a snapshot was prepared, a reload discards the old attempt's publication evidence
and AP requires a genuine title load to attach.
The journal's completed pickup event can arrive later with final flag and animation observations.
Received items reach the game through one queued job, one item per step, while the attached bound
character is ready and `cv::GrantReady` finds a live player in a settled Offline field with no
cutscene, fade, menu, dialog or prologue. Otherwise the items wait in the library and nothing is
held. The server's items also wait until the mod has handled their connection's `Connected` event,
which carries the room's options; those options belong to the connection and pass to the next
character loaded on it. A character that leaves with its connection takes them along, before the
queued disconnect is handled. Each step pulls one item, bounds the binding's growth for every possible
report before any effect, and grants and reports it in one binding operation. An unknown item, a
grant that adds nothing, a Regen receipt beyond the highest level or before the room's Regen option
is known is held with a reason. A return from an unsafe state retries temporary holds, and a new
connection retries every hold. A report the library fails to record is repeated without the grant
while saves and other binding operations wait. A binding operation whose callback changed the active
slot, the Offline field or the attachment stores nothing and drops its deferred save.

The release candidate (the `*-release-winmm` presets, `CODE_VEIN_AP_WINMM=ON`; #139) builds
`code_vein_ap.cc` and the layers a second time, with `src/loader/`, into `winmm.dll`. That DLL
forwards winmm's exports to the system's (`winmm.def`) and gives the mod the hot-reload contract
from a startup thread, which `DllMain` starts only once the DLL is pinned (never unmapped): a log,
game-mod-libs' private `HookSet` (built from its fetched source as `cvap_gml_hooks`) and state
blocks, with no commands and no unload. Whether it may start the mod is `loader/start_policy.h`,
portable and built everywhere for its tests (`test_loader`). It is not a layer: it links the layers
as the DLL does ([research/release-loader.md](../research/release-loader.md)).

Release builds (the `*-release` presets, `CODE_VEIN_AP_DEV=OFF`) leave out `dev/` and the
hot-reload host: a release has no commands. `CODE_VEIN_AP_DEV` defines `CVAP_DEV` for every layer
(`cmake/options.cmake`), for the development-only parts outside `dev/` (the game-thread check).

## Modules

Paths under `src/`; a header `x/y.h` is in `src/x/include/x/`.

| File | Does |
|---|---|
| `ap/config.cc` | parses the local connection settings without including setting text in errors |
| `ap/save_binding.h`, `save_binding.cc` | coordinates save events, the game-thread queue and shutdown. A configured Online load schedules one field warning. Exposes character readiness after a verified binding attaches and its check log is validated |
| `ap/character.cc` | creates and restores character bindings and prepares native snapshots. A native save requested inside a binding operation is deferred until the operation succeeds and the attachment is unchanged |
| `ap/bind_prompt.h`, `bind_prompt.cc` | Submits credentials for one attachment and scopes Back, Yes and No to the view the player saw. The development Settings dialog supplies the configured credentials. |
| `ap/new_game.h`, `new_game.cc` | Tracks one verified unbound save per client. Pairs proposals with live handshakes and checks the exact offer again before answering. New Game, Load and Continue share this path. |
| `ap/connection.cc`, `ap/menu_actions.h` | rechecks the displayed character for field menu requests, attaches and detaches the pinned client, manages connection requests and proposals, drains diagnostics in bounded steps and presents the winning slot’s server confirmation in a quiet field |
| `ap/connection_panel.h`, `connection_panel.cc` | dev only. Formats the verified pair and a request-time link snapshot for the Stats preview and tests the longer caption with optional server snapshot. A generation in `runtime::Saves` and field readiness invalidate a held panel without scanning the carrier. InventoryDialog checks the owner and attachment before dispatching one-shot Settings requests against the original displayed identity. For an eligible unbound character the development dialog uses BindPrompt to submit a request and display a specific offer for confirmation. The bound preview supplies a SettingsSession per opening. It checks the displayed attachment and link on input, uses the configured endpoint and waits for a click after release |
| `ap/connection_menu.h`, `connection_menu.cc` | reads the attached Offline character's identity on the game thread for the field menu. Returns the full seed and slot name together only when the live carrier agrees with the attachment, otherwise Unbound for a verified fresh binding or Unverified |
| `cv/settings_editor.h`, `settings_editor.cc` | dev only. Two private `AppEditableTextBox` editors (server, masked password) for the Settings dialog: masked and read-only before mount, the edit grant from `ap::InventoryMenu`, drafts cleared by detaching on cancellation, retirement and handoff; the game natives read a box through `ue/text_read.h` only when opted in for dummy-text tests and the one-shot `settings-dummy-read` command (a fixed dummy text on one unmounted, masked box, fixed result lines), so the mod's own natives can't read, no box is created and the dialog shows no draft fields ([research/connection-ui.md](../research/connection-ui.md#dummy-draft-read)) |
| `ap/inventory_menu.h`, `inventory_menu.cc` | Pure inventory presentation and mouse policy over menu identity, server status and retry evidence. Returns focus, draft disposal and one-shot request intents. Owns no editors, game objects or client |
| `ap/delivery.h`, `delivery_policy.cc` | what a received item becomes (an article, or a Regen level in auto mode), the room's Regen option from slot data, the held reasons, the worst-case binding growth of each report, and whether a grant counts as given |
| `ap/delivery.cc` | the delivery job: readiness, one item per step through the binding operation, held reasons, repeated reports and the catch-up summary |
| `ap/outbound_row.h`, `outbound_row.cc` | Selects both names from the bound slot's `Lookup`. `check_recovery.cc` and `connection.cc` track eligibility, confirm against the client and retry missing names in a quiet field. One ready row per poll step goes through `ShowOutboundPickup` to `cv::ShowPickupLabel`. The page owns the submitted notice. The separate scoped fixture remains development only. |
| `ap/check_recovery.cc` | Keeps the in-memory placement sets in 64 bits and the five preview placements in the existing one-byte host record. `PendingPickups` splits additional bits into a separate host block only for a catalog that reports them. It publishes each tick's ground award per placement (replaced when the attached character's room has the check and its evidence can be kept, refused while that is unknown or unrecordable, vanilla outside Archipelago play), and each of the six chests' rules in its own slot (vanilla before any attachment question where it is no check, as in the rig), and Oliver's rule (replaced only for an attached character of the configured kind of room, vanilla otherwise: a boss can't be refused at its reward), associates persistent hold evidence (the 27 ground items, the locker Coin among them), a chest's withheld, persisted opening and Oliver's withheld award (kept for the attached character even while a report, a validation or the connection waits) with the save ID as one set of placements, validates the unbound check log and reports each placement as the rig's or the generated room's location (the rig has only Add4; the Coin waits for its bound room's `extra_pickups`), repeating a report the library asks to repeat, and Oliver's entry policy (`OliverEntryFor`: the room's `oliver_seal` and the save's Seal receipt, cached until an attachment or a recorded Seal; enforced by `oliver_gate.cc`) |
| `ap/generated.h`, `generated.cc` | the generated room's side of the catalog: its items' articles, the 34 reported placements, each a bit (the five preview ones on the bits older builds saved, the rest in check ID order), and their locations by placement key and catalog kind (ground evidence matches only ground placements, a chest opening only a chest, a boss reward only Oliver by his defeat symbol), cv/'s rule for Oliver's vanilla row, whether slot data matches this build and enables the Coin, the room's `partner` option, and which room an unbound or bound character may use, keeping rig and generated checks apart |
| `ap/partner.h`, `partner.cc` | the `partner: none` option in the game: which partner to set aside and whether its delayed removal still applies, and the job the tick queues while a check is due (a new character or connection, the field settling, a `SetBuddy` call), which resets a chosen Underground partner with a notice and removes its actor after the native delay ([research/story-order.md](../research/story-order.md#partner)) |
| `ap/oliver_gate.cc` | Oliver's Seal gate in the game: the job the tick queues while the gate is due (a new settled field, a Connected, a new character, a recorded Seal), which closes the arena (`cv::SetArenaGate`) unless `OliverEntryOf` says open, or the native slot isn't the attached save's, in a quiet Offline field at the grant's safe point; retries a deferred close after `kGateRetryTicks`; opens only an arena it closed, also before unload (`FinishChecks`); the same job consumes a pending denial once, only while the same slot is safe and missing the Seal, with policy changes and opening taking priority |
| `ap/collected_triggers.cc` | the placements the room has collected elsewhere (`CollectedElsewhere`: the 27 ground items only, leaving the chests openable and Oliver fightable; the Coin only with `extra_pickups`; not this character's own kept take), read from the client on a new settled field and every `kCollectedRetryTicks`, and the job the tick queues when that set changes or a field with one begins: hides their triggers (`cv::SetCollectedTriggers`) in a quiet Offline field of the attached slot, hides nothing for another slot and shows what it hid, retrying while a level loads, a trigger is in use or the slot differs; shown again before unload (`FinishChecks`) |
| `ap/internal/ap/runtime.h` | shared runtime state guarded across native save entry and shutdown, holding one active client and its binding |
| `cv/save.h`, `cv/save_record.h` | the typed character slot, native save guards, and versioned progress table carrier. The game declarations remain in `cv/progress.cc` |
| `src/code_vein_ap.cc` (target `code-vein-ap`) | `GML_MOD(OnInit, OnShutdown)`: finds and checks the engine, gives `ue/` its globals, gives `cv/` the title label's text and (dev only) Stats preview reader, starts the game thread with `cv/`'s first-tick and every-tick functions, and in dev builds the diagnostics, the commands and the journal; stops the journal and the diagnostics, removes the dev preview and title label, finishes a pending check on the game thread (`ap::FinishChecks`), then the game thread (which closes the queue and waits for running tick functions and queue steps), then `cv/` |
| `base/memory.h`, `memory.cc` (portable) | trusted and guarded reads of game memory, a prefetch hint for walks, the casts between addresses and pointers, and the `Source` a test replaces the process's memory with |
| `base/entry.h`, `entry.cc` (portable) | `entry::Run` (an entry function's body: logic, then its failure logged once), `entry::Command<>` (a command handler) and `entry::Hook<>` (a typed hook that observes inputs or results; a guard can defer or reject the original call) and `entry::RewriteHook<>` (its observer edits copies of the arguments the original gets, the game's own if it fails, with an optional completion after the call) |
| `base/timing.h`, `timing.cc` (portable) | `Timing` (durations of one kind of work: count, mean, worst, slow ones; cheap enough for a hot hook), `Scope`, and the registry of named timings the `perf` command lists |
| `base/error.h` (portable) | `Error`, `Result<T>` (`std::expected<T, Error>`) and `Fail` |
| `base/win32.h`, `base/scope_exit.h` | an owned Windows `HANDLE` and a portable scope guard |
| `build/build.h`, `build.cc` | the known builds (by PE header), checks of the Steam label property tables and methods (and, dev only, the string property's, apart from them), the main module's sections, `FindEngine` (GNames, GUObjectArray, ProcessEvent by signature; the ProcessEvent and engine tick vtable slots), `CheckEngine` against the live engine, and `FindImplementation` (a native function's C++ implementation, by its pattern inside the thunk: a call's target, or for a member function the entry its virtual call reads from the vtable it is given) |
| `build/internal/build/signatures.inc` | the signatures and the implementations' thunk patterns (with expected RVAs for the live suites and the vtable's RVA per build for a member function's, `CVAP_VTABLE`, for `tools/sigscan.py`), one macro per line, read by the mod, `tools/sigscan.py` and the Frida helper (signatures only) |
| `build/scan.h`, `scan.cc` (portable) | an image's executable sections, pattern parsing and scanning, rip-relative targets, Denuvo `jmp` stubs, virtual calls (`VirtualCallOffset`), and `FindInThunk` (one match in a thunk's first bytes, resolved as a call or through a vtable) |
| `ue/ue.h`, `ue.cc` (portable) | the handles (`Object`, `Struct`, `Class`, `Function`, `Property`, `Enum`), names (`FName` pool), the object array with the load guard, a count of its walks (`ObjectWalks`) and a prefetch ahead of each walk, classes and their default objects (read from the class), paths, a level's actors read in place and checked (`FindLevelActor`, from the unreflected `ULevel::Actors`, within a cap; `LiveObject`), reflection (properties, functions, enums), `Params` and `call` through `ProcessEvent`, and `FindImplementation`, which asks the finder given in `Globals` for the C++ function a native thunk calls (given the vtable of the object it is called on, for a member function) |
| `ue/containers.h`, `containers.cc` (portable) | the engine's values and containers read in place: `FName` (an object's with `NameOf`, compared to a text in place with `NameIs`), `FString`, `TArray`, `TSet`, `TMap` (slots in order, removed ones left out) |
| `ue/declare.h`, `declare.cc` (portable) | The `DirectField` checks ownership, field bounds, overlap, target identity and text flags during resolution. Declarations of the game's types: a module's `Declarations` group of `Bind`s (a class or struct by name) with their `Field<T>`s, `StaticFunction`s and `MemberFunction`s, and the game's enums as C++ enums (`GameEnum`), listed once per group that uses them; `Resolve` finds them all by reflection (one walk stopping once all requested types and enums have matched, a class's default object read from the class) and checks each type, size and signature, and each enum's values, refuses a group with any failure (`Ready`), and times its parts for the first tick's log line; typed calls through `ProcessEvent` (an `FText` and structs passed as the game's bytes: another object's field through `StructRef`, a plain struct by value), and a native function's implementation found from its thunk (a member function's through its class's default object's vtable) |
| `ue/text_read.h`, `text_read.cc` | dev only. Reads a text box's `FText` (`WithText`, the `GetText` return owned for one call) into a bounded UTF-16 span through an owned `Conv_TextToString` string, its frame and header checked; `WithStringText` lends an owned `Conv_StringToText` result for one call; the string's property methods come from an installed finder ([research/connection-ui.md](../research/connection-ui.md#text-entry-and-ownership)) |
| `ue/label.h`, `label.cc` | Owns the text conversion result for one call and uses the checked property methods and resolved field offsets to assign a temporary item’s name and texture. |
| `ue/hook.h` (portable) | `NativeHook<>`: an `entry::Hook` on a static or member native function's implementation, found through its declaration, whose observer gets the arguments (after the object, for a member function) typed as the declaration has them, plus the result for a member returning `FName`, and is timed (listed as `hook <Class>:<Function>`, or `guard` for snapshot guards); `RewritingNativeHook<>`, the same over `entry::RewriteHook` for a member function whose observer gets typed references to change |
| `ue/game_thread.h`, `game_thread.cc` | the `GameThread` token, the hook on the engine object's `Tick`, the engine object it keeps with its slot (`ue::Engine`, O(1), through `StillAt`), the first-tick function it calls once per load and the every-tick function it calls on every tick, the first included, after the first-tick function (before the queue), the frame and tick-work timings, the first tick's duration (`FirstTickDuration`), `RunOnGameThread`, which queues work for the tick and waits for it, and `QueueOnGameThread`, which queues a job of steps and doesn't (both refused before the first tick), with the queue's summary for `perf` |
| `ue/task_queue.h`, `task_queue.cc` (portable) | the queue under it: `Run` waits for the work with a timeout, `Queue` queues a named job of steps and returns, `RunQueued` runs work in order on the thread that pumps it until the tick's budget (`kTickBudget`, measured on a clock a test can replace) is used and carries the rest, putting a job with more steps behind the rest; `Peek` and `Take` give what it ran (`QueueSummary`); `Close` refuses new work, fails what is waited for and drops queued jobs |
| `ue/dump.h`, `dump.cc` | the type dump for `tools/sdk_diff.py`, and the inventory of declarations in its format (`DumpDeclarations`) |
| `cv/cv.h`, `cv.cc` (portable) | the layer's start: `OnFirstTick` resolves every module's declarations (one log line per failure), installs the hooks of the modules that resolved, and logs what each part took; `OnEveryTick` reads the flow, emits its events and runs the flag journal's tick; `Stop`; `Declarations()` for the inventory |
| `cv/modules.h` (internal) | what each module gives `cv.cc`: its declarations group, its hooks to install and forget, and the flag journal's part of each tick |
| `cv/instance.h`, `instance.cc` (portable) | the game instance (`AppGameInstance`, from the kept engine object's `GameEngine.GameInstance`) the game singleton's checkpoint definitions (`Engine.GameSingleton`, `AppGameSingleton.CheckPointDefinition`, its own group) and the field HUD (`Utility:GetHUD`); and the active world through the game viewport (`GameWorld`, its own group) |
| `cv/events.h`, `events.cc` (portable) | the events the layer emits (`PlayerDied`, `ItemGained`, `LocationTaken`, `ChestOpened`, `BossRewards`, `VestigeRestored`, `ShopPurchase`; `FlagSet`, `FlagWritesUnchanged`, `SaveLoaded`, `SaveUnloaded`, `NewGame`; each with the tick it was observed in: the hook's call, the flow read or the pass that found it), the subscribers (`Subscribe`, `Unsubscribe`, from `OnInit` and `OnShutdown`), and `Emit`, which modules call on the game thread, from a queued job or from `cv::OnEveryTick` (the flow's events) |
| `cv/death.h`, `death.cc` (portable) | the hook on `AIDataManager:OnPlayerDeath`'s implementation, whose observer queues a job that emits `PlayerDied`; `CharacterHelper:TryExecuteDeath` with `CharacterDownType` (the game's `ECharacterDownType`), used by the dev-only `KillPlayer` to start the player's death sequence; the deaths seen (`SeenDeaths`), and the idle calls the `performance` suite times it with |
| `cv/items.h`, `items.cc` (portable) | the hook on `ItemComponent:RPCServer_GainItem`'s implementation (a member function, through `ItemComponent`'s vtable), whose observer records the gain for a job that emits `ItemGained`; the items seen (`SeenGains`), and the idle calls the `performance` suite times it with (on the player's `ItemComponent`, found with `Actor:GetComponentByClass`) |
| `cv/bosses.h`, `bosses.cc` (portable) | The member hook on the boss-area reward implementation, a queued check of its last phase, and a `BossRewards` event with the arena identity and its four configured reward lists ([research/bosses.md](../research/bosses.md)); applies the one boss rule the AP layer gives (`SetBossRule`): before the call it arms only for the rule's defeat symbol, its single host row's article and count, `IsLastPhase` true and the local player, and the award guard withholds that one award to that player inside the call, once, game thread only; the guard calls the rule to keep the check in host state before skipping the award and marks the journal event `award_withheld` ([reward replacement](../research/bosses.md#oliver-the-reward-replacement-115)) |
| `cv/arena_contact.h`, `arena_contact.cc` (portable) | the optional `Actor:ReceiveHit` wrapper hook for a configured client ([research/bosses.md](../research/bosses.md#warning-on-denied-entry-121)) records the moving capsule's first blocking sweep into the held brush. The gate tick checks separation along its normal. Only the contact latch survives reload, revalidated against the game. A warning needs the same player, idle arena and closed brush at display time |
| `cv/arena_gate.h`, `arena_gate.cc` (portable) | a boss arena's entry gate, and the streaming-level and collision-profile reads the collected triggers share ([research/bosses.md](../research/bosses.md#oliver-the-seal-gate-in-the-game-121)): finds the rule's arena in its streaming level's actors (bounded, at a due job, never per tick), closes its `AreaActivate` brush (read through `bosses.cc`'s own `boss trigger` group, apart from the rewards') to pawns with one reflected `SetCollisionResponseToChannel` when the arena is idle, the brush is as cooked and neither the player nor the partner overlaps it, and opens only the brush it closed, still as left, with the profile name read before; read back after each write; keeps what it closed in the host's state, checked against the game before any use, so a later load still opens it; reuses the arena found for a deferred retry; a level that lacks it isn't retried, only walked once more for a new connection or character; each tick, O(1) while one is held, it opens one whose arena became active |
| `cv/collected_triggers.h`, `collected_triggers.cc` (portable) | a collected placement's prompt ([research/pickups.md](../research/pickups.md#trigger-state-95)): finds the ground item or item chest in its streaming level's actors (bounded, at a due job, through `arena_gate.cc`'s level and profile reads), and sets it `Hidden` with the game's own `FieldTriggerBase:SetState` only when `pickups.cc` or `chests.cc` say it is unused (not taken, opened, released or opening), it is `Active` and its `BindingArea` reads `OverlapAllDynamic`; read back, a bad hide put back at once; shows (`ActivateAndUpdateOverlaps`) only a trigger it hid, still at its slot, still `Hidden` with `NoCollision` and unused, else drops the record and leaves it; keeps the first four records in the original host block and 23 more in a separate block |
| `cv/restorations.h`, `restorations.cc` (portable) | joins the restoration UI memory lookup, item grant and same-tick progress changes to emit one `VestigeRestored` per repair ([research/restorations.md](../research/restorations.md)) |
| `cv/shops.h`, `shops.cc` (portable) | Observes successful native shop purchases and reads their authored row, price and stock in a queued job ([research/shops.md](../research/shops.md)) |
| `cv/pointer_receiver.h`, `pointer_receiver.cc` | dev only. Pairs stock and modal mouse edges, requests capture and cancels gestures on owner or capture loss. Has no native listener |
| internal `cv/inventory_cursor.h`, `inventory_cursor.cc` | dev only. Verifies stock input ownership and the inventory cursor property. The automatic Stats watcher requests the cursor for the active inventory instance and restores its change on departure or stop. The host retains the menu, name and object slot for cursor cleanup. The card has separate tree and border handles. |
| `cv/button_events.h`, `button_events.cc` | dev only. The Settings actions command installs three UButton observers at verified build targets. The game thread filters mounted controls by address, queues up to 16 edges and discards the batch on overflow. Removal clears the watch and shutdown retires the observers |
| `cv/connection_panel.h`, `connection_panel.cc`, internal `cv/ui.h` | shares UMG declarations with the title. Dev commands request a single [Stats preview](../research/connection-ui.md#stats-preview) or enable automatic snapshots until field exit or reload. Queued work checks selection and dismisses stale cards. A separate development opt-in adds a native Settings checkbox, dimmer and read-only dialog under one removable root. An alternative opt-in adds five configured connection buttons under the same root. The watcher requires prior hover and rechecks the current identity before showing or hiding the dialog. Separate development declarations sample the controller and field menu on request without retaining either. Both builds check the previous tree and border handles after resolution and retry cleanup every six ticks while either slot is busy |
| `cv/title.h`, `title.cc` (portable) | the title screen's passive `Archipelago <version> · Mod loaded` label (`· Choose Offline` with a room configured, from `ap::Configured`): once per visit to the settled title, a queued step mounts a native text block on the background menu's canvas, styled like its version bar; `NativeText` gives the other modules the game's text for a string; `RemoveTitleLabel` takes it off on the game thread from `OnShutdown` ([research/connection-ui.md](../research/connection-ui.md#title-screen-label)) |
| `cv/title_probe.h`, `title_probe.cc` (development only) | the read-only `title-probe`: armed by the command at the title for at most 3600 engine ticks or 8 visits, one queued look a tick classifies each visit to the Online/Offline choice as first seen early (opening), late or unknown (a replacement at a new address is never a pass), samples both pieces when a visit begins opening, and logs the selected piece, the two pieces' visibility and what `SelectableInterface:SetSelectable` resolves to (its own declaration group, never called); `TitleProbe` (pure) holds the window, its stale-look token and the visits ([research/engine.md](../research/engine.md#the-titles-network-choice-opening-probe)) |
| `cv/names.cc` | Converts strings to game names for article grants and shop tests through the shared declaration. Provides the same text converter to the native pickup label path. |
| `cv/inventory.h`, `inventory.cc` | Resolves the census asset path and reads current carried and stored counts or ability acquisition. Equipment reads the live component rows. In both builds, `LoadAsset` returns the unclassified object at a path through the same `GetAsset` call. |
| `cv/pickup_texture.h`, `pickup_texture.cc` | Startup requires the pak file. After grant readiness, label rows use `LoadAsset` on the game thread and check the live non-template Texture2D, name, package and 512 × 512 size. No object is cached. The development command `pickup-texture` times the lookup. |
| `cv/display_item.h`, `display_item.cc` | Checks the reflected item name and icon layout and compares the stock texture with GetIcon before submitting a fresh display item. The following diagnostics are development only. `check-display-item` checks construction alone after the same readiness gate as grants. `check-pickup-label` also checks the private item’s name and icon without dispatch. `preview-pickup-label` submits a fixed sample synchronously to the stock indicator once. The separate outbound fixture requires a caller-supplied lifetime and initializer. Shares the `NotifyItemGet` call in `internal/cv/pickup_notice.h` with grants. Only the fake engine supplies the scope today. |
| `cv/grants.h`, `grants.cc` | `SendLabel` formats a recipient and item for both the confirmed send and native previews. The development pickup preview reuses the field checks and indicator for a stock Chemical Light without invoking an award. Applies article, Haze and Regeneration grants on the game thread in a settled Offline field outside the prologue, whose character's inventory isn't saved, and says whether one could run now (`GrantReady`). Unique grants query ownership before mutation. `FieldNoticeReady` checks the player and HUD for warnings even in the prologue or Online. It gives no permission to grant. The game supplies pickup notices. `ShowFieldPopup` puts a refused pickup's reason in the field HUD's popup, once: the popup's answer is always false. `ShowFieldNotice` shows AP messages there, including the Seal denial warning. Holds the guard on `GetItemOrWeaponOrJinkaku`'s implementation, which lets the mod's own grants through and asks `chests.cc` and `bosses.cc` about every other award; the performance suite calls it idle and judges it against the hook budget |
| `cv/approach.h`, `approach.cc` (development only) | the named approach points `goto` may use, offsets from an anchor placement, each verified or not; the checks on a destination; how `nearest` classifies and orders placements (portable, unit-tested) |
| `cv/positioning.h`, `positioning.cc` (development only) | the player's location and facing; the ground items and chests near them (one object walk, states from `pickups.cc` and `chests.cc`); one move to a verified point at a `GrantReady` moment, read back |
| `cv/checkpoints.h`, `checkpoints.cc` (development only) | `Teleport` checks the requested checkpoint against the game singleton's definitions and sends the spawn request through the player's HUD component |
| `cv/flag_copy.h`, `flag_copy.cc` (portable) | the flag journal's copy of the progress flag table, plain data: compares a hook's write in O(1) through its index, and the whole table in a pass of steps, a fixed number of slots each; the `FlagSet` and `FlagWritesUnchanged` events |
| `cv/flag_journal.h`, `flag_journal.cc` (portable) | `cv::FlagJournal`, the flag journal's logic, plain data: the writes the observers record (`Record`, under a mutex, into a buffer reserved beforehand; dropped past `kMaxPending`), what each tick asks for (`OnTick`: the copy kept, dropped, retaken or compared after a flow change, a pass every 300 ticks in the world, the jobs to queue), the writes compared in steps (`CompareWrites`) and the pass (`PassStep`, which first compares the writes recorded so far, so that a change a hook saw keeps its setter); what it saw (`Seen`) |
| `cv/flow.h`, `flow.cc` (portable) | the game's flow (`AppFlowManager.CurrentFlowState` and `ActiveTransition`), read once a tick (`WatchFlow`); `FlowWatch` (pure) turns the states into the `SaveLoaded`, `SaveUnloaded` and `NewGame` events and what the copy must do; grants and other development operations also check the game's Offline mode through a separate declaration group; `RequireQuietSession` reads the session manager's rescue state and the other players through a third (`session`), and `CheckSession` (pure) accepts only Offline, `Idle` and no other player, timed as `session read`; `RequireOfflineFieldForEvidence` requires the settled host field in Offline mode, for evidence only (it authorizes no effect), and `RequireOfflineField` adds a quiet session, for effects, each reading the mode once; in development builds a synthetic refusal (`session-refuse`) can follow a real quiet reading, never replace one ([research/engine.md](../research/engine.md#network-mode-and-sessions)) |
| `cv/chests.h`, `chests.cc` (portable) | observes completed item chest openings, reads the hold state and contents, and joins opening-tick flags into `ChestOpened` ([research/chests.md](../research/chests.md)); applies up to six rules in stable placement slots (`SetChestRules`, only the first is active in the preview) at the item chest's own input hook: a refused release becomes the game's cancel with the pickups' refusal notice, a replaced release from Wait is accepted and keeps its rule until its opening; it arms at that chest's Opening → Opened, takes the spawned contents' release from the item input hook, and withholds the first award after it if it is that release's, once, game thread only ([award call](../research/chests.md#award-call)); the input hook goes on only when its body is no other hook's, else it logs why and every chest stays vanilla; the live suite checks the setter hook, the item chest's native spawn override, the award guard and the input hook, and the performance suite runs the input observer idle (without the game's original) and judges it against the hook budget |
| `cv/pickups.h`, `pickups.cc` (portable) | ground items: the native item type, interaction and hold-state hooks, and correlation with gains and progress changes. The pickup’s actor, article and hold evidence go to `LocationTaken` from a queued job ([research/pickups.md](../research/pickups.md)). The AP layer's per-tick `GroundRule`s (cleared by a save load, an unload, a new game and a reload) make a placement's release keep, withhold or refuse its award (matched by the engine's names of the actor and its level, kept once found since the load; an unreadable name is refused while any placement is randomized): a replaced release withholds its own one gain while the call runs, a refused one becomes the game's `ReleaseCancel` and a queued job shows the reason in the field popup |
| `cv/player.h`, `player.cc` (portable) | `cv::Player`, the player character (`HumanCommonBase`, through `GameplayStatics:GetPlayerCharacter`), and whether it is the prologue's |
| `cv/partner.h`, `partner.cc` (portable) | the partner (`CharacterHelper:GetBuddy`, `GetBuddyInstance`), whether the current field is the Underground (`AppFieldManager:GetCurrentField` against the checkpoint table's field 1), whether the Underground's lane ended (`e02100`) and `ClassifyPartner`; `ResetBuddy`, `BuddyInstanceDestroy` and the notice in the field popup (`ShowFieldPopup`, grants.cc); the hook on `SetBuddy`'s implementation, which only counts calls |
| `cv/progress.h`, `progress.cc` (portable) | `cv::ProgressFlags`, the game instance's `GameProgressFlagTable`: its `BoolMap` and `ValMap` read in place; `CheckProgress`, a symbol as `AppSaveManager:CheckGameProgress` reports it; the flag journal: the hooks on `AppSaveManager:SetGameProgress` and `SetGameProgressInt`, whose observers record each write into the `cv::FlagJournal`, and the jobs that compare the writes (`progress: writes`) and pass over the table (`progress: pass`, every 5 s in the world and after a transition); `SeenFlagWrites`, and `RewriteFlag` for the `progress` suite; in dev builds `SetFlag` writes boolean or ordered story symbols and verifies them through the game's progress query and `ReloadProgress` dispatches the Blueprint overrides of scenario actors in the active world's levels |
| `dev/diagnostics.h`, `diagnostics.cc` | the watchdog (stack and minidump when the game thread stalls) and the vectored exception handler |
| `dev/registry.h`, `registry.cc` (portable) | the command registry: a `Command` declares its name, arguments (words or integers in a range), help line and whether it needs the game thread; `Dispatch` splits and checks the line, refuses a game-thread command before the first tick, and answers `help` |
| `dev/journal.h`, `journal.cc` (portable) | the journal: subscribes to the game layer's events and logs one parseable line per event (`journal <Event> tick=… key=value …`) |
| `dev/pickup_preview.h`, `pickup_preview.cc` (portable) | decodes the two escaped `preview-send` words from `tools/host.py` and builds the `preview-lengths` and `preview-burst` sequences. The command thread waits for each game-thread submission and stops on failure. |
| `dev/commands.h`, `commands.cc` | the command table: `engine`, `classes`, `dump`, `types` (the inventory), `player` (through `cv::Player`, with the deaths the death hook saw and the items the item hook saw), `flags` (what the flag journal saw), `perf` (the timings, the queue's summary and object-array walks), `give`, `give-level`, `inventory`, `ensure-regen`, `give-haze`, `set-flag`, `flag`, `reload-progress`, `teleport`, `kill`, `menu-pointer` (one controller and menu sample), `session` (the real session reading), `session-refuse` (the synthetic refusal), `test`, `hang <seconds>` and `crash`; registers the handler (`entry::Command`) |
| `dev/game_tests.h`, `game_tests.cc` | the in-game suites the `test` command runs (build, engine, names, classes, functions, call, declarations, progress, bosses, pickups, chests, restorations, shops, performance, tick, reload), each replying pass, fail or skip |

## Threads

| Thread | Runs | Started and stopped by |
|---|---|---|
| The host's start thread | `OnInit`, `OnShutdown`; in `OnShutdown`, the title label's removal and `ap::FinishChecks` run on the game thread through `RunOnGameThread` (2 s at most each), then `StopGameThread` closes the game-thread queue and waits for any running tick callbacks and queue steps. Tick-installed hooks take the host's hook-set lock. Queue jobs must never wait on a thread that can be waiting for the game thread. | the hot-reload host (a release loader the same way) |
| The host's command thread | the command handler (dev builds: the registry's `Dispatch`), one command at a time | the host; the handler is forgotten on unload |
| The game thread | the engine's tick; through the tick hook, `cv::OnFirstTick` once per load (declarations resolved, hooks installed), `cv::OnEveryTick` on every tick, the first included, after the first-tick function (the flow read and its events emitted, the flag journal's tick), then the work queued by `RunOnGameThread` and `QueueOnGameThread` within the queue's budget per tick, which gets the `GameThread` token; detours of game functions (`OnPlayerDeath`'s, `RPCServer_GainItem`'s, `SetGameProgress`'s, `SetGameProgressInt`'s and `GetMemoryResidueName`'s implementations), and the events their jobs emit, delivered to the subscribers (the Archipelago client and dev's journal) | the game |
| The Archipelago library I/O thread | connects and reconnects the socket, consumes server packets and flushes library caches | the client in `ap::Start` and `ap::Stop` (joined). If a disconnect cannot queue, the mod destroys the client. During a refused binding it reattaches the same character offline. Otherwise it recreates the client at the next character load |
| The tick-hook waiter | polls the object array (read only) until the engine object exists, then hooks its `Tick` | `ue::StartGameThread` / `StopGameThread` (joined) |
| The watchdog (dev) | checks the tick count every 500 ms; on a stall, suspends the game thread to read its stack | `dev::StartDiagnostics` / `StopDiagnostics` (joined) |
| Any thread (dev) | the vectored exception handler | added and removed by the diagnostics, which wait for calls in progress |

Game objects are only read or called on the game thread, after the first tick. The functions that
walk the object array or call into the game take a `GameThread` token. The tick hook and queue
provide their callbacks with tokens. The native character save guards obtain one after checking
the current thread, so a save can finish while the queue closes for reload. Dev builds also check
the thread a token is used on. The waiter's read-only pass over the object array before the engine
has ticked gets a token to find the engine object. Commands that need game objects queue the work
and wait.

## Boundaries

Three places where the mod meets something it doesn't control, each one place in the code:

*   **The game's build** (`build/`): build detection and every byte signature. Nothing else in
    `src/` knows which build is running. Engine layouts (offsets) are UE 4.18's, the same for every
    build, and live in `ue/` (and, for the checks, in `build.cc`).
*   **Game memory** ([standards/game-memory.md](standards/game-memory.md)): `base/memory`. Every
    read of game memory and every cast between an address and a pointer is there; the rest of
    `src/` holds handles and `memory::Address` values. clang-tidy's reinterpret-cast and
    int-to-pointer checks are on everywhere, and the casts in `base/` carry a NOLINT that says so.
*   **Entry points** ([standards/entry-points.md](standards/entry-points.md)): `base/entry`. Each
    place the game or the host calls the mod is a thin `noexcept` function made with it: `OnInit`
    and `OnShutdown` in `code_vein_ap.cc` (`entry::Run`); the command handler (`entry::Command`, in
    `dev/commands.cc`); the detours of the engine tick (`entry::Hook`) and of `OnPlayerDeath`'s,
    `SetGameProgress`'s, `SetGameProgressInt`'s, `GetMemoryResidueName`'s and `BuyItem`'s
    implementations (`ue::NativeHook` over `entry::Hook`). Observers can read return values and out
    parameters after the original runs. The ground item's `ProcessInputButtonEvent` and
    `RPCServer_GainItem` detours (`ue::RewritingNativeHook` over `entry::RewriteHook`) can change
    the arguments for a replaced or refused ground award only. The `AppSaveManager:Save` and
    `SaveASync` guards can defer the native writer until the game thread has prepared the binding.
    The `GetItemOrWeaponOrJinkaku` guard can skip one replaced chest's award or Oliver's host
    award; its observer can't fail, so a mod error never skips the game's award. The boss reward
    hook (`ue::RewritingNativeHook`) changes no argument: it only arms and disarms that award
    around the call.
    The guards use a checked game-thread token independent of the queue during shutdown.
    The first-tick and every-tick functions, the waiter's and watchdog's thread functions and the
    exception handler use `entry::Run`. An error or exception stops there, logged once.

## Tests

`tests/` (built when `BUILD_TESTING` is on and the DLL is off) holds one doctest executable per
layer, `cvap_<layer>_test`, linking that layer and `tests/support/`: a fake host (logging collected,
hooks refused) and `FakeMemory`, a `memory::Source` that tests write game memory into.
`tests/ue/fake_engine` lays out a name pool, an object array, classes, script structs, properties
(containers among them) and functions in it as the live engine does (research/engine.md).
`tests/cv/fake_game_thread` fakes the game thread's queue (`QueueOnGameThread`, `TickCount`),
which needs the engine's tick, so a test (the death and item hooks') runs the jobs a hook queued
itself. `tests/cv/fake_table` lays out the progress flag table's two maps for the flag journal's
tests. `tests/ap/fake_runtime` fakes the character table, slot, field and grants the `ap/` layer
reads through `cv/`, for its tests against game-mod-libs' fake server. The in-game suites are in
`dev/` above; their expected list is `tests/game/suites.txt`, checked by `tools/game_test.py`.

## Dependencies

Fetched by CMake (`CMakeLists.txt`, `tests/CMakeLists.txt`), each pinned by its URL and the
archive's hash (AGENTS.md, "Decisions"):

*   [game-mod-libs](https://github.com/kylebartz/game-mod-libs): `gml::mod` (the hot-reload
    contract, the host's logging, hooks, reload state and command port) and the hot-reload host for
    development installs. The mod logs `std::format`-style through `gml::mod` (its only style since
    0.3.0), checked at compile time. The `ap/` layer links its Archipelago client
    (`gml::archipelago`) for the connection, check log and character binding.
*   doctest (tests only).
*   safetyhook, through game-mod-libs' host (the mod hooks only through `host.Hook`).
