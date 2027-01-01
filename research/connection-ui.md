# Archipelago connection menus

This study covers the Offline title menu and field menu on Steam 1.53.93354 (#97). The
[scope](../docs/scope.md) calls for the server, slot and password fields and a reconnect action.
The [save study](save.md) covers the binding carrier. The [boot trace](engine.md#boot-path) covers
the existing native Continue sequence.

## Prologue interaction target

The [PC playtest](../docs/scope.md#player-facing-prologue-demo) uses mouse clicks and
keyboard text entry. The earlier [panel](#field-menu-panel) covered the map. Test a
clickable strip below it with live, labeled Archipelago status and a dimmed settings dialog.
Check cursor ownership, hit testing, text focus, blocked background clicks and restoration
of the prior selection. The keyboard and controller studies below remain historical
evidence. A new menu category and custom shortcuts are outside the prologue.

## Save identity and native controls

The [menu design](../docs/scope.md#connection-menus) pairs the full seed with the slot
name for each verified bound character, even disconnected. Both come from the binding.
Keep the native character list order, selection highlight, fonts and input prompts.
An unbound character has no saved room identity. Verify the loaded character before
connecting. Never infer a binding from the current config or a save position. The
[load menu study](save.md#load-menu-labels) explains why pre-load labels are deferred
until after the MVP. The focus trials below used
empty edit boxes.

## Title and field dispatch

**Status:** static, from the effective cooked Blueprint packages on Steam 1.53.93354. The
table names the owner and function from reflection (Blueprint classes in their corresponding
`/Game/UserInterface/Title` or `/Game/UserInterface/FieldMenu` package). Calls inside the same
ubergraph can belong to different branches.

| Surface | Evidence | Candidate insertion point |
|---|---|---|
| New Game | `WDT_TitleMenu_C` dispatches the highlighted piece through `DecideMenu`. The package calls `TitleMenuUIComponent:AssignNewSaveSlot` and `BP_TitleMenuUIComponent_C:StartAvatarCustomize`. The latter also calls `AssignNewSaveSlot`. | Keep both calls in the native flow. Offer connection after verifying the first persisted character ID (#96). |
| Load Game | The title menu calls `MenuBase:OpenAnotherMenu` with `SaveDataMenu` and `WDT_SaveDataLoad_C`. The slot menu calls `RequestLoad(GetSaveInfos()[GetCurrentActualIndex()].SlotId)`. `BP_TitleMenuUIComponent_C:LoadGame` calls `/Script/Extensions.AppSaveManager:Load(self, Slot)`. | Keep native Load selection. Verify the character that actually loads before connecting. |
| Continue | `WDT_TitleMenu_C` calls `RequestContinue`. The component eventually calls `ContinueGame`, which calls `AppSaveManager:Load(self, -1)`. The stock boot probe reads `GetContinueSlotIndex` first. | Keep the native resume target. Verify the loaded character before connecting. A save index cannot establish AP identity. |
| Field | `WDT_FieldMenu_C:SwitchToMainMenuByEditionMain` uses `MenuBase:OpenAnotherMenu` for Status, Inventory and Matching. `WDT_FieldMenu_C:Finish` calls `MenuBase:EndListeningInput`. | Test an AP-owned child of the field menu and return through its menu stack. Reconnect operates on the current attached save. |

`WDT_SaveDataLoad_C:DecideToDialog` also calls `TitleMenuUIComponent:RemoveSaveSlot`
with the selected `SlotId`. Avoid
intercepting these actions. Leave slot assignment and full-save handling to the game.
If the actual character changes while the connection form is open, discard the draft and
any pending consent.

The decoded `StartAvatarCustomize` also calls `AppSaveManager:ClearSaveData` and requests
the `Title` to `AvatarCreation` transition. `RequestContinue` and `RequestLoad` request a
solid fade. `ContinueGame` and `LoadGame` check save-load success and save-data version and
request `DecidedSavedataToLoad` from `Title` to `FieldAsHost`. These calls make the
component's full dispatch the candidate resume path.

The effective cooked packages contain two literal requests for
`StartGameWithNewlySavedata`, both from `AvatarCreation` to `FieldAsHost`.
`MainGame_C:ExecuteUbergraph_MainGame` in `/Game/Maps/MainGame` makes one.
`BP_AvatarCustomizeUIComponent_C:DecideFinalConfirmation` in the corresponding Blueprint
package under `/Game/UserInterface/AvatarCustomize` makes the other.
Neither request proves that the first save has completed.
See [first-save completion](save.md#first-save-completion) for #96.

**Status:** static native disassembly, Steam 1.53.93354.
`/Script/Extensions.AppSaveManager:IsExistSaveFile` with a negative slot returns whether
`SaveInfos.Num` is positive. The implementation branches on `test esi, esi`, then compares
the manager field at `+0x120` against zero for negative slots. A nonnegative slot builds a
`GameData_Slot` key and calls a storage routine. That routine can write the save manager's
working state, including a byte at `+0x362`. Keep the explicit-slot call out of read-only
menu preflight. Neither branch establishes that the expected binding identity persisted.

## Text entry and ownership

**Status:** static, from Steam 1.53.93354 cooked Blueprint bytecode and SDK declarations.

*   `/Game/UserInterface/Common/GameDialog/WDT_PasswordInputDialog.WDT_PasswordInputDialog_C`
    owns one `AppEditableTextBox`. Both its ubergraph and `CommittedPasswordText` call
    `/Script/Extensions.ConfigurationManager:SetMatchingPassword`. The confirmation path
    uses `DialogBase:DecideSimpleOption`. The text commit path calls
    `Utility:StringSanitize(L_Password, 2, 8)`. `LeaveDialog` ends input listening and calls
    `MenuBase:StartClosing(false, false)`. The stock commit path would apply the game's
    sanitation and put an AP password in its multiplayer settings.
*   `/Game/UserInterface/Config/WDT_ConfigNetworkPage.WDT_ConfigNetworkPage_C` has separate
    `CodeNameTextBox` and `PasswordTextBox` fields. `SwitchToPasswordEditMode` and
    `SwitchToCodeNameEditMode` call `EditableTextBox:SetIsReadOnly(false)` and
    `Widget:SetKeyboardFocus`. The commit flows return fields to read-only.
*   `/Script/Extensions.AppEditableTextBox` adds `KeyboardTrigger` and
    `KeyboardDismissAction` to `/Script/UMG.EditableTextBox`. The SDK shows a reflected
    `IsPassword` property on the latter, with `SetIsReadOnly`, `SetError` and `ClearError`
    functions. `SetIsPassword` is declared on `/Script/UMG.EditableText`, which is a
    different class. These are candidates for a fresh widget with separate credential storage.

Test a form owned by the current screen's player/controller, with its own draft values.
Capture the selected menu piece before opening. Release text focus, end input listening
and remove the widget before restoring a still-live parent. Clear the draft and discard
deferred actions when the owner closes, on travel and on unload. The stock game listens
for menu input separately from the editable widget's keyboard focus, so a Slate focus check
alone cannot establish that a confirmation key is consumed.

**Private editors (development only, offline tests only).** `cv/settings_editor.h` owns the
server and masked password boxes. They are two fresh `AppEditableTextBox` widgets in the field
menu's widget tree. Both start read-only and are read back. The password's `IsPassword` is set
and read back before any mount. The editor writes nothing to the stock multiplayer settings and
has no slot or seed field. `ap::InventoryMenu` grants editing. Clearing detaches both boxes
and retires the editor. Only a box that is busy or still has a slot leaves `Cleared` false, and
the caller retries. A handoff freezes both boxes and rechecks the mask before reading. Drafts
are handed over only after both boxes have been read and both detached.
A draft can't be read in the game yet. Steam 1.53.93354's code (static analysis only) gives
the ownership: `execGetText` (0x1909140) move-assigns its `FText` into the caller's initialized
return slot, and `execConv_TextToString` (0x23919c0) borrows its input and move-assigns the
`FString` into a zeroed return slot. `UStrProperty`'s vtable (0x30f63b8) initializes a value at
+0x2d8 (body 0x9f31fa0) and destroys it at +0x2d0 (body 0x9c895c0); the text property's slots are
the label path's. `ue/text_read.h` (development only) reads one draft that way: `WithText` owns
`GetText`'s return for one call, and `CopyText` converts it into an owned string, checks its
header and copies it into a bounded span. From the header's scalars alone it refuses a Num
outside Max, Data missing for a nonzero Max or present for a zero one, and a text longer than the
span, before any of the buffer is read. Then it checks that all Max units are readable and that
the last of Num units is the only NUL. Nothing is copied unless every check passes. Both
functions check the frame against the Steam SDK before initializing anything, and the string
methods are checked apart from the label methods (`build::CheckDraftMethods`), so a bad string
signature does not change the pickup method table. This isolation has only been checked
offline. The engine frees the string's buffer without overwriting it.
The development startup installs the draft finder when `CheckDraftMethods` passes and
logs an error otherwise, without touching the labels. The editor's game natives read through
`WithText` and `CopyText`, but only the instance opted in with `DraftReads::kDummyTextTests`, and
only while the finder is installed and the editor's declarations (with `GetText` and
`Conv_TextToString`) resolved. Only fake-engine tests and the
[dummy draft read](#dummy-draft-read) opt in, with dummy text only. The mod's own
natives (`DraftReads::kOff`) still report reading unavailable, so `Create` spawns neither box,
the dialog shows no draft fields, and no real credential is read. A
read-only box still takes keyboard focus ([Single field edit box](#single-field-edit-box)), so
read-only is never relied on to keep focus out. Clearing hides a
draft from the player and the mod. The box's own text stays in engine memory until
collection. The request's UTF-8 copy of the drafts is not wiped either.

## Archipelago boundary

**New Game decision (#99).** Use the same connection flow for a newly saved character
and an eligible unbound character selected through Load or Continue. Keep title input
and the native first save independent of room availability. Verify the persisted ID
before presenting the form. Validate the entered server and slot, show the full seed
and slot name, and confirm only the current proposal for that ID and connection.
Cancel leaves the character unbound and able to retry. Keep AP checks and deliveries
disabled until binding succeeds. An already bound character retains offline play.

**Offline implementation (#99).** The game creates and saves the character before
the prompt can open. A configured unbound attachment waits for the player, even
after a reload. The configuration selects generated rooms or the delivery rig.
Only a bound character connects automatically. Without a configuration there is
no form and the game keeps its vanilla awards.

`BindPrompt` accepts the server, slot and password for one verified attachment.
It keeps no credentials. The waiting view belongs to one submission. Back cancels
only that request. If an offer arrives just before Back, the waiting view can
still refresh. Only a displayed offer can be declined. A room needs a positive
slot and names that survive conversion to native text. The seed cannot be the
single dash reserved for an unbound save in the library's encoding.
The offered view includes the full seed, slot name and number of
checks already in the unbound log. Both Yes and No must match that view, including
the hidden attachment, connection and proposal identifiers. A fresh submission
can retry on the same character. Retire the view when its owner goes away.

The runtime observes the client's events in Poll order before routing diagnostics.
The current client emits a proposal immediately before its handshake, or alone on
a connection that is already up. The latter requires the same live connection.
Recheck the library's current proposal and connection, the live character's
carrier and the ownership of checks when displaying and answering. Even a reload
of the same character invalidates the earlier form. A delayed Yes uses only the
matching handshake's settings. No disconnect or room change can act as Yes.

Confirmation runs inside `WithBinding`. An operational failure before the library
commits can leave its proposal current. Restore the unchanged unbound carrier
and require a new request. After commit the library may already have merged
legacy checks and sent them. A carrier write failure blocks play and requests
a disconnect. It cannot roll back a committed merge. Publication updates the
live carrier. The next native character save persists it.

The pinned game-mod-libs client exposes `RequestConnect`, `IsConnected`,
`IsProposalCurrent` and `IsDisconnected`. Loopback tests drive the prompt and
runtime against the client. The [development dialog](#configured-settings-buttons)
uses configured credentials. Editable credentials and Steam evidence remain open.
No title interception or title polling is needed.

At game-mod-libs pin `83c54b8`, the local fake-server test
`fake_automatic_binding_recovers_from_a_precommit_failure` passed its
`connection before save` subcase (seven assertions). It observes `Connected` before
calling `LoadSave`. Four other fake-server cases passed (46 assertions): bound save seed
and slot mismatches, an answer after a room change, and save attachment while the old
connection retires. These are historical loopback checks. They do not
verify the post-save player flow.

## Reproduce the dispatch probe

Use disposable Offline saves and the recorded Steam build. Keep trace output local. Bundle
`tools/frida/trace.js` with `task frida-bundle SCRIPT=trace`, then attach with a zero baseline
and a name filter covering `WDT_TitleMenu_C`, `WDT_SaveDataLoad_C`,
`BP_TitleMenuUIComponent_C`, `TitleMenuUIComponent:AssignNewSaveSlot`,
`AppSaveManager:Load` and `WDT_FieldMenu_C`. The trace records function and object names.
Never record text arguments from the password widget or AP client.

For the static pass, read the effective pak entries using `tools/story_audit_pak.py` in
`pak_order`. Read the `.uasset` package header and its effective `.uexp` sidecar, then walk
the function exports through `tools/story_audit_kismet.py`'s `Decoder`. Select the menu
classes in the dispatch table, `WDT_ConfigNetworkPage_C` and `WDT_PasswordInputDialog_C`
and filter the decoded call records by the callees cited above.

## Offline live checkpoint

**Build:** Steam 1.53.93354, 2026-12-26, with the stock game and a disposable Underground save.
The loader was temporarily disabled. Steam Cloud was off.

*   **New Game:** selecting New advanced to the stock avatar intro and its Remember Name
    menu. The filtered trace produced no matching dispatch records for that attempt. The
    cooked graph identifies candidate assignment sites. Their execution order remains open.
*   **Load:** the trace saw `WDT_TitleMenu_C`'s Decide input, its `OnClose`, then
    `WDT_SaveDataLoad_C:OnSelectChildWidget` and `OnOpen`. Confirming the row produced the
    save list's Decide input and reached the disposable Underground character at the Mistle.
    The trace did not capture `RequestLoad` or its argument. The slot operand above comes
    from cooked bytecode.
*   **Continue:** the menu item was present. This run did not select it. The prior boot
    probe and cooked calls remain the evidence for its native path.
*   **Field menu:** opening the menu produced `WDT_FieldMenu_C:OnActivate` and `OnOpen`.
    The local probe created a native `UIBase`, used its empty widget tree to mount a
    `VerticalBox` and three `AppEditableTextBox` children, and called
    `UserWidget:AddToViewport`. Three blank rows appeared. The game process terminated
    during subsequent keyboard and mouse testing, before the requested removal logged.
    No cause was established. Mounting the rows is the last verified step.

The combined script used one ProcessEvent attachment. A second simultaneous attachment
could not find the already patched ProcessEvent body. The first ownership experiment
scanned live objects and required both `IsActive` and `IsTopMenu`. It found no qualifying
title or save-list menu and caused hitches of 2.7 to 4.2 s. The successful field mount used
the menu object observed through ProcessEvent and checked `IsActive`. The live reflected
parameter on `GameplayStatics:SpawnObject` was `Outer`. The SDK dump spells it `Outer_0`.
The field probe used no network credentials and logged no field text.

The original save tree and its separate backup matched the pre-run manifest at all 358
entries after restore. The original loader hash also matched. Code Vein and Frida were
stopped and the desktop, tunnel and lock were released.

## Empty widget recovery probe

On 2026-12-27 UTC, the stock Steam 1.53.93354 executable ran Offline with a disposable
Underground save, Steam Cloud off and the loader disabled. This run isolated an empty
viewport mount. The earlier edit-box termination remains unexplained.

The local Frida probe used one `ProcessEvent` observer for native menu lifecycle and input
callbacks and the existing [engine Tick](engine.md#game-thread-at-the-cold-title) for
scheduled work on the same thread. It used a fixed set of SDK object indices and checked
each object's reflected type, name and function owner before enabling the mounts. This
avoided object-array iteration. The indices were probe inputs specific to this executable
and session. They are unsuitable as production declarations.

After observing a native menu event and waiting 1.6 s, the probe called
`/Script/UMG.UserWidget:GetOwningPlayer` on that menu. It created an
`/Script/Extensions.UIBase` through `WidgetBlueprintLibrary:Create`, with the native menu
as world context and its controller as owning player. It put an empty
`/Script/UMG.VerticalBox`, created via `GameplayStatics:SpawnObject`, in the new widget's
`WidgetTree.RootWidget`. The native menu's widget tree was untouched. It called
`UserWidget:AddToViewport`, checked `IsInViewport`, waited 0.75 s, called
`Widget:RemoveFromParent` and checked that `IsInViewport` was false. It ran two cycles
per surface. No input was sent while the probe was mounted. The probe made no focus writes.

| Surface | Stock evidence | Empty mount and removal |
|---|---|---|
| Cold Offline title | `WDT_TitleMenu_C_0` emitted a direction input callback and `OnMenuPieceSelect`. | 2/2. The selected piece matched before and after both cycles. |
| Load list | Title `OnClose` preceded `WDT_SaveDataLoad_C_0:OnSelectChildWidget` and `OnOpen`. Escape returned to the title with Load selected. | 2/2. Both `MenuBase` getters returned null. The stock row was still available. |
| Field menu | Stock Continue reached the Mistle. The title and save list emitted `OnFinish` and `Destruct`. `WDT_FieldMenu_C_0` emitted `OnActivate` and `OnOpen`. Escape returned to play, and reopening created `WDT_FieldMenu_C_1`. | 2/2 on the first field menu. The selected piece matched before and after both cycles. |
| Returned Offline title | Field Quit Game returned to Press Any Key. After Offline was visibly selected again, `WDT_TitleMenu_C_1:OnOpen` opened a fresh owner. Title Quit Game ended the process with exit code 0. | 2/2 on the new owner. The selected piece matched before and after both cycles. |

`MenuBase:GetFocusedMenuPiece` was null and `Widget:HasKeyboardFocus` on the owner was
false before and after every cycle. These samples show unchanged values during this
empty-widget trial. They do not describe the focused descendant or prove that focus can be
restored after moving it to a child. In particular, the Load list requires a row-specific
focus check. The viewport test confirms removal from the viewport, with object collection
and cleanup while the owner is closing or on hot reload still open. A trace check passed
all eight cycles and failed when one recorded stable-focus result was changed to false.

After normal quit, SSH and independent Windows-MCP checks matched the original and
backup manifest at all 384 save-tree entries, including `SaveGames.cvap-backup` and
`Config`. Deployment files, `winmm.log` and deployment metadata matched their backups.
`archipelago.cfg` remained absent. The game, Frida and tunnel were stopped and the desktop
and lock released.

## Dummy draft read

**Status:** matched once on Steam 1.53.93354 at the title (development `16bdfc6a`).

The development command `settings-dummy-read` takes no arguments. On the game thread it makes
one fresh `AppEditableTextBox` through the opted-in editor natives, masked and read-only, with
the game instance as its outer. The box is never mounted. The command sets a fixed dummy text,
reads it back with `WithText` and `CopyText`, blanks the box and checks that it reads back
empty. It then replies with one fixed line: matched, mismatched, unavailable, failed, or failed
with cleanup incomplete. No error text, draft text or length is printed or logged.

Steam 1.53.93354's code (static analysis of the local executable) gives:

*   `EditableTextBox:SetText` (native 0x190af80, frame 0x18, `InText` at 0). The thunk steps
    the parameter into a local copy, calls `UEditableTextBox::SetText` (0x18f4640) with a
    copied temporary and releases both. The caller's `FText` is borrowed. `SetText`
    copy-assigns `Text` (+0xf8). With no Slate widget (+0x948 zero, the last member before the
    class's 0x958 bytes) it returns without touching Slate. `GetText` (0x18bfec0) then copies
    `Text` back. So an unmounted box reads back exactly what was set.
*   `KismetTextLibrary:Conv_StringToText` (0x23918e0, frame 0x28, a `StrProperty` at 0, the
    `FText` at 16). The thunk copies the input string and swaps its result into the caller's
    return slot (the move-assignment `GetText` uses), then releases the slot's old value.
    `ue::WithStringText` therefore initializes the slot with the text property's checked
    lifetime methods, lends the text to one `SetText` and destroys the slot once on every path.
    It rejects interior NULs and lengths that cannot fit the signed count with a terminator.
    It checks the frame against the SDK, borrows the local string's existing terminator
    and wipes the local copy on return.
    It uses the names group's declaration, the one the labels use; the label path is unchanged.
*   `GameplayStatics:SpawnObject` (body 0xec77040) refuses only a missing class and a null
    outer ("null outer"), then calls `NewObject(Outer, Class)`. A live game instance is an
    eligible outer. So far the mod's live spawns have used a widget tree as the outer.
*   `Widget:RemoveFromParent` (vtable +0x248, body 0xd1d12d0) returns when `Slot` (+0x28) is
    null, so an unmounted box has nothing to detach.

Before each write and each read, the trial checks that the box is still the spawned
`AppEditableTextBox` in its object slot, of that outer, in no panel, masked and read-only.
It checks again inside the conversion, just before `SetText`. Once anything was written,
cleanup blanks the box and requires an empty read. A box that is stale or fails either check
is left alone, and cleanup is reported incomplete. A box in a panel is detached. An incomplete
cleanup always overrides the result. The trial declares `SetText` separately and shares
the `Widget.Slot` declaration with the panel and editors. If either group is unresolved,
the command creates nothing. A missing `SetText` leaves the editor's group unaffected.
The read buffer is wiped on every exit. The box's own text copies and the engine's
freed string buffers are not. The unreferenced box is left to garbage collection, which has not
been timed.

The fake engine supplies a box in place of the native spawn. It exercises conversion,
comparison, blanking and cleanup failures. The interior NUL test reached conversion
before the input check and now fails before initialization. The linked Windows cross builds
contained the command name and the fixed UTF-16 sample once each in development and
neither in release. On Steam the command returned `settings dummy read: matched` with
no visible field. This covers the native spawn with a game instance outer, the comparison
and the empty read after blanking. It says nothing about mounted editors or real credentials.

## Single field edit box

On 2026-12-27 UTC, a separate stock Steam 1.53.93354 Offline run used the same
disposable Underground fixture and viewport construction as the empty-widget probe.
After Continue reached the Mistle, one ProcessEvent observer found the
`WDT_FieldMenu_C` owner through `OnMenuPieceSelect`, `OnActivate` and `OnOpen`.
The Tick probe added exactly one `/Script/Extensions.AppEditableTextBox` to the new
`VerticalBox` with `AddChildToVerticalBox`. Each trial created a fresh box. It left
the stock menu active and made no input-mode changes. The operator advanced only after
the preceding removal was verified.

| Trial | Observation |
|---|---|
| Unfocused, no input | Both mounts and removals passed. `Widget:HasKeyboardFocus` stayed false for the box. Stock Escape still closed the field menu. |
| Focus only, no input | On the reopened field menu, `Widget:SetKeyboardFocus` about 300 ms after mounting gave the box keyboard focus. Both boxes lost focus on removal. |
| Single dummy key | After focus was observed, pressing `j` visibly put one `j` in the box. |
| Navigation | Tab on the focused empty box produced no visible change. There was no second control and no post-Tab descendant focus sample. |
| Read-only | `EditableTextBox:SetIsReadOnly(true)` before mounting still allowed keyboard focus. The same dummy key left the display blank. |
| Masking | Setting the inherited `EditableTextBox.IsPassword` property before mounting made the same dummy key appear as one bullet. |

All eight removals cleared `IsInViewport` and the box's sampled keyboard focus. The
native menu's sampled selected piece, focused piece and keyboard-focus flag matched
before and after each cycle. The last trial logged a successful masked-box removal
at 130.3 s after attachment. Stock field Quit then returned to the title and normal
title Quit exited with code 0. The probe logged no text argument and used no server.
The read-only and masking results are visual. They do not establish controller
navigation, storage behavior, or recovery after a focused box's owner closes.
The earlier three-box termination remains unexplained.

SSH and independent Windows-MCP reverified the original and backup manifests
after restore, with all 384 save-tree entries and the deployment, `winmm.log` and
`deployed.json` matching. `archipelago.cfg` was absent. The game and Frida were stopped,
and the desktop, tunnel and lock released.

## Two field edit boxes

On 2026-12-27 UTC, stock Steam 1.53.93354 ran Offline with the same disposable
Underground fixture. The probe used the field menu events and Tick schedule from the
single-box run. Each trial mounted a fresh `UIBase` containing one `VerticalBox` and two
`AppEditableTextBox` children, appended in order with
`/Script/UMG.VerticalBox:AddChildToVerticalBox`. The probe left the stock menu active
and used the default widget navigation. It created no form and submitted no text.

| Trial | Live result |
|---|---|
| Two inert mounts | In both cycles neither box reported `Widget:HasKeyboardFocus`. Both pairs were removed cleanly. |
| Explicit focus transfer | `Widget:SetKeyboardFocus` first gave the first box focus, then gave the second box focus in the same trial. The probe verified a single focused box at each sample. |
| Tab | With the first box focused, one Tab moved focus to the second. The second box still held it at removal. |
| Shift+Tab | With the second box focused, Shift+Tab opened the Steam overlay. No reverse transfer was sampled. The second box still had focus at timed removal. This does not establish whether the shortcut reaches native navigation with the overlay absent. |

All five removals cleared `UserWidget:IsInViewport` and both children's sampled
keyboard focus. The native menu's sampled selected piece, focused piece and
keyboard-focus flag matched before and after removal. The final successful marker was
the Shift+Tab pair's removal at 80.7 s after attachment. The probe stopped after the
overlay result. After closing the overlay, stock Escape returned to play, and stock
Quit returned to title and then exited normally with code 0. Escape with a probe box
focused and controller navigation remain untested.

The fixture was prepared in a separate directory and its source and staged hashes
matched before switching saves. After exit, SSH and independent Windows-MCP verified
the original and backup manifests at all 384 save-tree entries and checked the
deployment, `winmm.log`, `deployed.json` and absent `archipelago.cfg`. The game and Frida
were stopped, and the tunnel, desktop and lock released.

## Escape with a field edit box focused

On 2026-12-28 UTC, stock Steam 1.53.93354 ran Offline with the disposable Underground
fixture (a clone of one test character and its common data), the loader disabled and Steam
Cloud off. One 240 s Frida attachment started at the cold Offline title, and Continue reached
the Mistle. Each trial mounted the two-box form from the run above in the field menu
(`WDT_FieldMenu_C_0`), focused the first box with `Widget:SetKeyboardFocus`, verified it and
waited for one Escape. The probe also resolved `MenuBase:Activate`, `Deactivate` and `IsActive`
and `WidgetBlueprintLibrary:SetFocusToGameViewport`. It typed no text and read none.

| Trial | Live result |
|---|---|
| Menu active | After one Escape, the owner emitted no `InpActEvt_` callback for 15 s. The box kept keyboard focus in every tick sample, and the field menu stayed open on screen. Removal cleared viewport membership and both boxes' focus. The menu's sampled focused piece, selected piece and keyboard-focus flag matched. One Down then produced `InpActEvt_Direction_Down` and `OnMenuPieceSelect` on the same owner without the viewport-focus fallback. |
| Menu deactivated | `MenuBase:Deactivate` returned true, `IsActive` became false, and no `OnDeactivate` callback was observed. After one Escape the box lost keyboard focus and the owner emitted no callbacks. After removal, `Activate` returned true, `IsActive` became true, and the samples matched. Thirteen ms later `WDT_FieldMenu_C_1` emitted `OnMenuPieceSelect`, `OnActivate`, `OnOpen` and `OnFinishOpening`. No close callback from `WDT_FieldMenu_C_0` was observed. |

The probe stopped on that unexpected second instance and sent no Down. Its planned
`SetFocusToGameViewport` fallback ran at 110.8 s. It then stopped at 118.8 s with nothing
mounted and no owner deactivated. After the attachment ended, one stock Escape returned to
play. Field Quit reached the title, Offline was visibly selected, and title Quit exited with
code 0. Whether `WDT_FieldMenu_C_0` was closed, replaced or left open is unknown. No stacked
menu was observed. The probe made the Deactivate/Activate pair, and the pair is set aside as a
way to keep Escape from the menu.

Limitations: the same keyboard path delivered Down and later Escapes, but nothing recorded
the first Escape arriving. Whether the box or Slate consumed it or it never arrived is unknown.
Each trial ran once, on a focused empty box. No controller input was sent.

**Explicit cancel** (static, SDK declarations). With the menu active, focus samples didn't
detect the Escape. The existing reflected surface was checked for a cancel control that a
focused box can reach. `/Script/UMG.Button` has `IsFocusable`, and Tab already moved focus
between sibling boxes, so a button after the boxes could join the same order (untested).
A stock Slate button presses on its accept action, not on focus (UE 4.18 source, not
checked in this game). The button reports the press through the `OnClicked` and `OnPressed`
dynamic multicast delegates, which need a reflected function to bind, or through polling
`IsPressed`. `EditableTextBox.OnTextCommitted` is also a delegate.
`AppEditableTextBox.KeyboardDismissAction` only selects an on-screen keyboard behavior.
Without a delegate target, a ProcessEvent observer, polling or a native hook, no stock
control reports an explicit cancel to the mod. This approach doesn't support it.

The original and backup manifests matched at 384 save-tree entries after restore, through SSH
and independent Windows-MCP checks. The deployment, `winmm.log`, `deployed.json`, the loader
and the executable hash also matched, and `archipelago.cfg` was absent. The game and Frida
were stopped, and the tunnel, desktop and lock released.

## Escape key state with a box focused

On 2026-12-29 the same fixture, an Offline Continue to the Mistle and one 240 s Frida
attachment checked one route for a cancel signal: the owning controller's key state, read on
the engine Tick with the field menu (`WDT_FieldMenu_C_0`) left active. The probe built FName
`Escape` once with `KismetStringLibrary:Conv_StringToName` and read the name back. It then read
`PlayerController:IsInputKeyDown`, `WasInputKeyJustPressed` and `WasInputKeyJustReleased` for
that key each tick. Before the form existed, the controller came from the field menu's
`UserWidget:GetOwningPlayer` on the first tick after the menu opened. The form was created with
that same player. Every object kept across ticks was checked against its object-array slot
before use. Each Escape and Down was held for 100 ms.

| Step | Live result |
|---|---|
| Control | The Escape from play that opened the menu read as down and just pressed 6 ms after `OnActivate`. It then read as up for 1.6 s before the trial was armed. |
| Focused trial | The two-box form was mounted and box 0's keyboard focus verified. After one Escape, only `WasInputKeyJustReleased` read true, on one tick. `IsInputKeyDown` and `WasInputKeyJustPressed` read false on every tick. Box 0 kept focus, and the menu emitted no `InpActEvt_` callback. The form was removed on that tick, and the menu's sampled pieces and focus flag matched. |
| Restore | The 8 s wait for a Down ran out before the operator's single Down arrived, so the planned `SetFocusToGameViewport` ran first. That Down then produced `InpActEvt_Direction_Down` on the same menu. |

After the attachment ended, one stock Escape returned to play, so one field menu was open.
Field Quit, the title, Offline and Quit Game followed, and the game exited with code 0. The
saves, deployment, loader, executable hash and absent `archipelago.cfg` matched under the lock,
through SSH and independent Windows-MCP checks.

**Reading:** with a box focused, the controller saw Escape's release but not its press. Where
the press went was not observed. A release-edge read while the form is mounted reported one
Escape without hooks, delegates or Deactivate/Activate. It is a cancel candidate, not a decided
design. Not established: whether the release reads every time, with other hold times or with
text in the box; whether removing the form alone restores native input in this run (the
fallback ran first, but the 2026-12-28 run restored without it); and any controller button.
Each step ran once.

## Cancel on the Escape release read

On 2026-12-29, stock Steam 1.53.93354 ran Offline with the same disposable Underground fixture
(the two saves' SHA-256 checked at copy, stage and before the run), the loader disabled and Steam
Cloud off. One 240 s Frida attachment started at the cold Offline title, and Continue reached the
Mistle. The probe kept the key-state run's mount, controller and reads. It changed what
follows the read. The release read removes the form on that tick. The verdict is the order of
the trace alone. The probe called `SetFocusToGameViewport` only after a negative verdict.

**Timing.** One `bt key code-vein esc down --hold 100 --gap 500` command delivered both keys.
Separate words are pressed in sequence, each released before the gap (bt's key task), so
Escape was released about 500 ms before Down went down. A Direction event on the menu while the
form was mounted would have made the trial inconclusive.

| ms | Live result |
|---|---|
| 28162 | Control: the Escape from play that opened `WDT_FieldMenu_C_0` read as down and just pressed, 5 ms after `OnActivate`. It then read as up for 1.58 s before the trial was armed. |
| 30317 | The two-box form was mounted on the menu's owning player, and box 0's keyboard focus was verified. |
| 37255 | Only `WasInputKeyJustReleased` read true. Box 0 still had focus, and the menu had emitted no `InpActEvt_` callback. |
| 37394 | Removal cleared viewport membership and both boxes' focus. The menu's focused piece, selected piece and keyboard-focus flag matched. The removal step took 139 ms, as in the key-state run. |
| 37767 | `InpActEvt_Direction_Down` and `OnMenuPieceSelect` on `WDT_FieldMenu_C_0`, 373 ms after removal. No viewport-focus call had been made. |
| 45264 | One stock Escape: `InpActEvt_Cancel` on the same menu, then its `OnFinish` and `Destruct`. The game was back in play (screenshot). No other field menu opened in the next 2 s. |

**Reading:** removing the form alone returned native input to the same menu, for a direction
and then for Cancel. Where the focused box's Escape press went is still unobserved. With the
menu left active, a release read followed by removal is the candidate cancel. It needed no
fallback, hook, delegate or Deactivate/Activate. This run answers the key-state run's open
point about whether removal alone restores native input. Not established: whether the release
reads on every Escape (two of two so far, one per run), other hold times, text in the box, a
held Escape, and any controller button. This trial ran once.

Field Quit, the title, Offline and Quit Game followed, and the game exited with code 0. Under the
lock, the saves (384 entries against the original and the backup), the deployment, `winmm.log`,
`deployed.json`, the loader, the executable hash and the absent `archipelago.cfg` matched,
through SSH and independent Windows-MCP checks. The lock was released afterwards.

## Title screen label

**What:** the passive `Archipelago <mod version> · Mod loaded` label (#100, `src/cv/title.cc`),
mounted in the title background's own widget tree. With a room configured it reads
`Archipelago <mod version> · Choose Offline` (#117; seen on Steam on 2026-12-29, at the cold
title and after a return, clear of the footer, the choice and the menu:
[engine.md](engine.md#network-mode-and-sessions)). It takes no input, opens no menu or overlay
and claims no connection.

**How to find it** (Steam 1.53.93354; static from the effective cooked packages, then live):

*   **The owner.** `BP_TitleMenuUIComponent_C:Open` calls `BaseUIComponent:OpenTopMenu` with
    `TitleMenuBGTop` and `WDT_TitleBG_C` (cooked bytecode). The background holds the version bar
    and stays open behind the title's menus. The mod reaches it with
    `/Script/Extensions.UIHelper:GetUIManager(game instance)`, then
    `UIManagerComponent:GetMenu(TitleMenuBGTop)`. These are three reflected calls and no object
    array walk. Every class is native, so the declarations resolve at the first tick.
*   **The canvas.** The menu's `UserWidget.WidgetTree` has `ScaleBox_0` as its `RootWidget`,
    not the canvas. The label goes on the first `CanvasPanel` under it, `CanvasPanel_0` in a
    1920 by 1080 `SizeBox`, found by a breadth-first walk through `PanelWidget:GetChildrenCount`
    and `GetChildAt` (bounded to 256 widgets). The cooked tree has about 75 widgets. None of the
    canvas's direct children is a `TextBlock` (images, borders, a size box and an overlay), so a
    direct `TextBlock` child is the label. Mounting removes any it finds first.
*   **The style.** The bar's label `RomVersion` (`Application Ver.` in the package, shown as
    `Game Client Ver.`) supplies `Font` (`GezFontSet`, typeface `Title Letter`, size 17, outline
    2) and `ColorAndOpacity`. The mod copies both through `TextBlock:SetFont` and
    `SetColorAndOpacity`. The label is a `TextBlock` from `GameplayStatics:SpawnObject` in the
    widget tree. Its text comes from `KismetTextLibrary:Conv_StringToText` and `SetText`, and it
    is added with `CanvasPanel:AddChildToCanvas`, `CanvasPanelSlot:SetLayout` and
    `SetAutoSize`.
*   **The place.** Anchor and alignment are bottom left. The offset is 64 units from the left
    and 124 above the bottom. The bar's row and its dividers take the bottom 110 units. At 76
    units the label sat inside the bar's left cell, beside the copyright.

**When:** the engine Tick at the cold title ([engine.md](engine.md#game-thread-at-the-cold-title))
queues one attempt per visit once the flow is settled at `Title`. It retries every 30 ticks while
`GetMenu` finds no menu. The background is the menu's, so it leaves with the title. A return to
the title made a new menu (`WDT_TitleBG_C_1`), and the next visit mounted the label again.
`OnShutdown` removes it on the game thread before the game thread stops. An attempt queued in
the same tick as that removal runs after it and finds the watch stopped, so the removal stands. If
the removal can't find the canvas because a lookup fails at unload (not because no title menu is
open, and not because the declarations it needs failed at the first tick, which was logged then
and mounted no label), it logs `title label: not removed: …` once. Runs 1 to 3 below came
before that line; run 4 has it, and its unload logged no `not removed`.

**Evidence** (live, 2026-12-26, Steam 1.53.93354, Offline, a disposable copy of an Underground
save, no `archipelago.cfg`). Four runs, each with its own build:

*   **Run 1, the first build (before review):**
    *   **Cold launch:** the first tick came 6.7 s after the tick hook went in, and the label
        was up 31 s after the start, behind the auto-save notice. It showed at `Press Any Key`
        and stayed through the Online/Offline choice and the title menu. The footer read
        `Game Client Ver. 1.53.93354`, and the DLC list at the bottom right and the menu were
        unobstructed. Log: `title label shown on
        …App_GameInstance_C_0.WDT_TitleBG_C_0.WidgetTree_0.CanvasPanel_0 (replaced 0)`.
    *   **Input:** keyboard Down and Enter moved through the Online/Offline choice and the
        title menu and opened Load. Loading the save reached the field without the label, and
        Quit Game returned to the title.
    *   **Return to title:** one label on the new menu (`replaced 0`).
    *   **Reload:** each reload logged `title label removed` before the unload, then `shown …
        (replaced 0)` in the new generation, at the cold title and after a return.
    *   **Unload:** `title label removed`, and the footer was back to stock.
*   **Run 2, the build with the shutdown race fix (DLL SHA-256 `c81e96a3…`):** the same cold
    launch, reloads, unloads and single label after a return. `task game-test` passed 16 of 16
    suites with the save loaded. The first tick after the suites' reload took 43.6 ms, and the
    longest job step was the character save hooks' (3.1 ms).
*   **Run 3, `3d52b27` (DLL `2eb49e9e…`):** `task game-test` passed 16 of 16 suites, with a
    first tick after the reload of 47.7 ms and a longest job step of 3.8 ms (character save
    hooks). The cost below is from this run.
*   **Run 4, `a964b58` (DLL `35ef71d1cf4176923d8c60ab5b131a73e0307cebafc00ff64ba22825fc2b53e6`;
    it changes only the removal at shutdown from `3d52b27`):** all 20 declaration groups
    resolved. Cold title: the label shown, footer clear. A reload at the title menu showed it
    once. An explicit unload logged `title label removed`, left the stock footer and logged no
    `not removed` line. A load showed it again. The field had no label, and Quit Game left one
    label on the new menu. `task game-test` exited nonzero, 15 of 16: the performance suite
    failed with `the first tick took 52.7 ms, over its budget of 50.0 ms`, measured after the
    suites' reload in the field. The longest job step was 4.1 ms (character save hooks). #89
    tracks first ticks over budget, at startup and after a hot reload in the field, from before
    this label. It is a known issue with the same symptom, not a proven cause of this overrun
    and not proof that the label added nothing to it. No `perf` was taken at this run's cold
    launch: its log gave only the first tick's parts (types 27.4 ms, members 4.3 ms, hooks
    27.9 ms), which this note doesn't add into a first-tick figure.
*   **Cost** (run 3: `3d52b27` against the base `640a15c` (DLL `7c19cdb5…`), swapped by hot
    reload at the settled Offline title menu, two runs each):
    *   Steady tick work, over 30 s after the reload's first tick: base 5.7 and 5.1 µs a tick,
        with the label 5.5 and 6.3 µs. The once-a-tick check is lost in the noise.
    *   First tick after the reload: base 41.4 and 40.7 ms, with the label 40.7 and 40.2 ms.
    *   The label's step: 190 µs on the cold menu, 180 µs after a reload and 186 µs on the menu
        a return to the title made. A build with a timer around the queued job measured these
        (`3d52b27` plus one log line, not committed, DLL `643cb6ab…`). That build's cold launch
        had a first tick of 52.7 ms, over the 50 ms budget (#89). On the return, the queue's
        own timing in `perf` named the label's step as the longest, at 190.7 µs (`title:
        label`). After a reload the character save hooks' step (3.8 to 3.9 ms in both builds,
        4.5 ms at the cold launch) hides it from `perf`, which names only the longest step.
    *   The queue starts no new step once it has used 2 ms of a tick, and a job's step may take
        at most 10 ms (docs/standards/performance.md). The label's step is under a tenth of the
        first and under 2% of the second. The label added no object array walk.

The first build bound the mount to the tree's root and logged `root … ScaleBox_0 isn't a
canvas`. One attempt per visit kept that to one line.

Each load of the DLL keeps one reference to its label text, an `FText` from
`Conv_StringToText` (ue/declare.h). The engine's `FText` destructor isn't reflected.

**Input note:** on the Online/Offline choice, the mouse cursor resting over `Online` won over a
keyboard selection of `Offline`. Enter then chose Online. Move the cursor away from the menu
first.

**Status:** verified (live, as above; run 4's `task game-test` was 15 of 16, see there).

## Keyboard Back with dummy text

**Status:** one stock Steam 1.53.93354 Offline trial (#97). Continued a disposable
Underground character to the Mistle. With no loader, calibrated the owning controller's
Escape from the field menu's own Cancel and required both release and closure within
three seconds. Reopened once. The owner reported `FieldMenu`, active and open.

After the opening key was up, mounted two native edit boxes with password mode set on
the second before display. Kept the menu active. Typed three dummy characters, Tab,
three more (100 ms holds, 500 ms gaps). The caret moved to the second box. The first
showed plain text and the second showed three bullets. No text was read by the probe.
Sent one Escape then Down sequence with the same timing to keep operator latency out
of the return test.

| Time from probe start (ms) | Observation |
|---|---|
| 22,143 | First edit box focused |
| 30,817 | Second edit box focused |
| 39,989 | Escape release with second box focused, just pressed false |
| 40,052 | Form removed, owner focus and selection sample unchanged |
| 40,500–40,501 | Stock Down then selection change on that menu, Stats to Weapon 1 |
| 47,815–47,816 | Separate Escape reached stock Cancel and closed the menu |
| 49,823 | Two seconds without another owner, play visible at the Mistle |

No viewport focus fallback or connection request. The local waiting commands ended
early after the completion marker. The same Windows probe process finished its timed
attachment with exit 0. Normal Quit via Offline title also exited 0. Both independent
checks matched original saves and deployment after restoration. This proves one
keyboard path. It does not prove remaps, a held key, controller Back, owner destruction,
or that a production form can consume every stock action.

## Field menu panel

**Status:** Steam tutorial Back verified once. The original panel covered the field map.
Automatic display has been removed (#97, #99).
In the cooked Steam build, `BP_PlayerIndicatorUIComponent_C` compares the opening menu
to `FieldMenu`. The field component's Open passes the menu name and `WDT_FieldMenu_C`
to OpenTopMenu. The keyboard trial confirmed the name on the live owner. The tutorial open exercised
lookup through `UIManagerComponent:GetMenu`. The cooked tree has a canvas and a
`FieldName` text block. Use its font and color. Steam SDK UMG declares Border padding
(left, top, right, bottom) and brush color (RGBA), ScaleBox ScaleToFit (2) and DownOnly
(1), and Widget HitTestInvisible (3). Test each reflected declaration after a reload.

The two Steam trials below used an earlier design.
The read-only panel leaves focus, button prompts and Back to the native field menu.
Inspect only in queued work spaced six ticks apart in the field. Check a generation on load, departure,
attachment and binding change, plus current slot and session readiness. Drop an expired
panel and read again on its next open, including when an unverified wait ends. A held
panel does no carrier reads. Without a lifecycle signal a raw carrier replacement can
only be found on reopening, explicit refresh or action validation. Read the full pair
on open and recheck it before publishing the widget. A configured bound character
also gets the server link sampled once, labeled `Server at open`. It can change while
the menu stays open and says nothing about permission to play.
No observer can guarantee instantaneous removal between samples. Native text retains
a reference for the process. Reuse identical captions and stop at 128 distinct ones
per DLL load. Shutdown signals stop before waiting two seconds for game-thread removal.
If that wait times out, a resumed inspection can only remove the panel. If no tick
resumes, the passive widget can remain until the owner dies or the next load checks
the stored slots and outer before removal. The widget carries no callback into the DLL.

**Steam 1.53.93354, 2026-12-29, 4338f1e.** Offline Continue on fresh T starts
in the movement tutorial, not at the Underground Entrance Mistle. The disposable
character bound to slot 1 with zero checks merged. During normal quit, Escape
opened Stats with one panel showing `Slot name  Vein`, `Seed  85606265051996587371`
and `Server at open  Connected`. All 29 declaration groups resolved. First tick
was 75.0 ms (#89). In the interval containing the open, the longest queue step
was `connection panel` at 273.7 µs with zero overruns. The host recorded normal
field departure and the title label returned. No Down, Back or reload trial ran.

Desktop and game client were 3840×2160. Internal render resolution is unknown.
The tutorial camera glyph extended into the background at rows 180–184 of the
full frame, clear of the text. Move the top from 90 to 110 layout units, keeping
the 680-unit width and native font. Recheck that gap and the lower edge in game.
Long-name readability under ScaleToFit remains unproven. To reach the Mistle
from T, first confirm quiet Offline tutorial play, a clean ledger and stable
position. Use one authorized `teleport 1 0`, wait at least 25 seconds and verify
the destination, quiet session and idle saves again before opening the menu.

**Steam 1.53.93354, 2026-12-29, 7da5af4.** Development DLL SHA-256
`c6fe172d8b2455e1804d2f97ef56951e582626ce3c67a9b30d333962e408f3e7`,
generation 0. Offline at both titles, disposable T, fresh room95, Vein bound
to slot 1 with zero checks merged. All 29 declaration groups resolved. On
the 3840×2160 client the panel began at y=220, clear of the camera glyph.
Stats retained focus. Escape returned to tutorial play with no panel. After
the quiet checks, one checkpoint spawn as above and another quiet interval,
the next Escape opened Stats at the Underground Entrance Mistle. Both opens
showed one panel, the same full pair as above and `Server at open  Connected`.

**Placement failed.** The panel (x=2008–3367, y=220–507) covered the upper
part of the native map (about x=2100–3635, y=200–1735). The field name, 16%,
player marker, Switch Display and a voiced phrase notice remained visible.
Stopped before Down, Back at the Mistle or game-test. Normal quit returned
to the title label and exited with code 0. No pickups, local reports or
deliveries. Both independent restoration manifests matched. Evidence in
`local/panel97c/run/` includes `tutorial-stats.png`, `tutorial-back.png`,
`mistle.png`, `open.png`, the host log and the performance samples.

First tick 64.7 ms (#89). The longest job step on each open was the panel,
310.0 µs in the tutorial and 293.2 µs at the Mistle. On tutorial Back the
longest job step was progress at 104.3 µs, an upper bound for the panel.
No tick work or queue overruns in those three samples. Session reads in
µs (mean / peak, the 20 µs diagnostic threshold in `flow.cc`):

| Sample | Mean | Peak |
| --- | ---: | ---: |
| Cold load through binding | 11.5 | 45.5 |
| Settled tutorial | 10.2 | 17.3 |
| Tutorial Stats | 9.0 | 26.0 |
| Tutorial Back | 7.5 | 20.5 |
| After Back | 10.3 | 44.7 |
| Before travel | 9.4 | 23.9 |
| Travel | 11.2 | 76.4 |
| Settled Mistle | 12.3 | 17.0 |
| Mistle Stats | 9.1 | 19.4 |

Comparing the stock menu at the same Mistle with the two Mistle frames,
Switch Display ends around y=1816. A two-line footer at x=2188–3547,
y=1848–2015 would clear that prompt, the left tabs, quick slots, HP, Haze
and the center notice in these Stats frames. The same area contains ichor
and skill controls during play. Other selections, transitions, notice rows,
long names and other viewport sizes remain unverified. A separate native
menu action could give the pair its own view without covering the map.

## Field action and child view

**Static, Steam 1.53.93354 (#97, #99).** Design only. Keep automatic display off.
No field footer, shortcut, title inference, credentials or requests in this trial.

### Stock traversal

Read the effective packages under `/Game/UserInterface/FieldMenu` in pak precedence
order with `tools/story_audit_pak.py`. Use `tools/story_audit_kismet.py` for the export
owners and serialized UFunction calls. Byte positions below are within each cooked
script. For `WDT_FieldMenu`, follow each `WDT_FieldMenuMainItem_C` export's
`Navigation` to its `WidgetNavigation`. Check both widget trees separately.
Read the direction struct's `Rule`, `WidgetToFocus` and resolved `Widget` where present.

Both trees have ten main pieces in group `MenuSlot`, type `MainMenu`. There are 16
explicit directions per tree. The two horizontal ones form a wrap.

| Piece | First tag | Explicit Left | Explicit Right | Explicit Up |
|---|---|---|---|---|
| `FieldMenu02_Status` | `StatusMenu` | `FieldMenu02_07` | | `FieldMenu04_01` |
| `FieldMenu02_07` | `GameExitMenu` | | `FieldMenu02_Status` | `FieldMenu04_08` |

A blank means no explicit rule found. A target name alone is weak evidence.
`FieldMenu02_01.Left` names `FieldMenu02_07` and `FieldMenu02_07.Down` names
`FieldMenu07_05` without a serialized Explicit rule. The resolved references in
the second tree agree with both explicit wrap targets.

*   `ExecuteUbergraph_WDT_FieldMenu` calls `MenuBase:SelectNextPieceByDirection`
    at 388, 1322, 553 and 151 (Up, Down, Left and Right per SDK `EN_DirectionKey`).
    Whether that native selector follows the UMG rules is open. `SelectFocusSlot`
    resolves a name through `GetPieceByName` at 100 and selects at 111, with
    another selection of Status at 144. It does not establish user focus.
*   The graph reads selection at 1269 and calls `SwitchToAnotherMenu` at 1275.
    A second pair at 3920 and 3926 follows a selection setter. Selection alone
    cannot authorize dispatch. `SwitchToAnotherMenu` calls `SetTutorialCurrentPiece`
    at 7, checks Available at 90 and compares Type to MainMenu at 200.
    `SwitchToMainMenuByEditionMain` reads selected Tags[0] at 76. GameExitMenu
    compares at 1898 and a GameExit dialog call appears at 2079. Never borrow that piece.
*   The Status comparison at 814 precedes `DiscardActionInput(AnyInput)` at 881,
    `OpenAnotherMenu(Status, WDT_StatusMenuPage_C, 0, true, None, "")` at 902
    and `Deactivate` at 945. The SDK names the boolean `bCloseSelf`. Do not assume
    the parent stays mounted or that a returned menu of the same name is the same object.
*   `PageMainMenu/WDT_StatusMenuPage` binds Cancel (event 3). Its graph contains
    `BeginListeningInput(5, false, true)` at 350 and `StartClosing(false, false)`
    at 121 and 972. It also opens TutorialPage. Call order in the file cannot tell
    which close handled Back. The field graph uses priority offset 3 at 1993 and 2413.
    The flags are MaskAnalog and MaskButton. Field `Finish` ends listening at 27
    and closes the FieldMenu group at 133. Keep it out of child Back.

### Proposed interaction

1.  Prove traversal and available space first. Try one distinct Archipelago main
    piece with its own tag, native highlight, label and prompts, between Exit and
    Status on that wrap only. Left from Status and Right from Exit reach Archipelago.
    From there Left reaches Exit and Right reaches Status. Preserve both vertical
    routes and every other stock destination. Measure Up and Down from the new
    piece before choosing targets. Reject overlap, a navigation trap, a skipped
    disabled piece changing another route, or a held Decide reaching Exit.
2.  Only a fresh mapped Decide on the exact enabled and selected instance of a
    settled Offline field owner may open the view. Require matching controller,
    normal unrestricted menu and no intervening dialog. Leave stock selections
    alone. Observe whether the stock branch can safely decline an unknown tag
    before queuing an open. A passive observer cannot consume an action.
3.  Use a dedicated `MenuBase` subclass through `OpenAnotherMenu`. Check its
    result, group, previous and next names, object lifetimes and active listener.
    Wait for one settled child with exclusive input. Give its read-only summary
    native selection and focus. Check selected piece, focused piece and actual
    user focus separately. A stock Status page owns status updates and tutorials.
    A safe AP child class and its input lifecycle are still missing.
4.  In queued game-thread work read `ReadMenuIdentity` on open or refresh. Show
    full seed and slot name together as literal read-only text even disconnected.
    Reserve a wrapping area and check both values fit without clipping or ellipsis.
    Use `MenuServerStatus` separately. Keep Unbound and Unverified distinct.
    Recheck owner generation and `MatchesPanel` before display. Keep the opaque
    token private to validation, out of widgets, traces and logs. Later explicit
    actions use `RequestMenuConnection` and `RequestMenuDisconnect` with that
    original snapshot. The library owns retries. No new connection path.
5.  Let mapped child Cancel request a single ordinary child close. Require no
    parent action through release. Observe the native return before restoring
    selection and focus to the original piece on the same settled owner. Never
    synthesize Back, activate a stale parent or close the group to recover.
    Invalidate queued work on close, replacement, travel, unload or reload.
    Retire listeners and callbacks, clear the view, restore only still-owned
    navigation links and remove the piece from both the registry and tree.
    Repeating cleanup must be harmless.

The Steam SDK declares `/Script/UMG.Widget:SetNavigationRule` and
`/Script/Extensions.MenuBase:RegisterMenuPieceAdditionally`, but no matching
single-piece unregister on MenuBase. Inventory's `BuildGridBoxes` calls
`RegisterMenuPieces` at 104. That says nothing about clearing old references.
Detaching a widget alone cannot prove the registry, focus and cached navigation
are clean. Hold insertion until a reversible route and child lifetime are proven.

### Offline lifecycle rehearsal

The portable test in `tests/ap/connection_menu_test.cc` unloads and reattaches
the identical binding in the same slot. The original caption's `current` check
matches again, but `held` stays false. Require both lifetime and identity checks.
The new caption preserves the entire long Unicode seed and slot name with no
carrier write. Shortening the fixture seed by one digit failed both caption
checks. Omitting the departure and reload failed the old view's expiry check.

The private trace model compared both trees and followed each explicit edge,
taking one extra step for the proposed wrap. All 16 original destinations survived.
It accepted a tap and a 700 ms hold and rejected 32 mutations. These included
each missing event, wrong owner or target, extra parent input, duplicate Cancel,
focus loss, reload, late Back, late return and an early end to observation.
Removing the owner comparison admitted Decide on Exit. The bounds were 15 s for
Back, 3 s for restoration, Direction 0.5–3 s later and 2 s clear after field close,
within 22 s total. These are synthetic controls, not measured Steam timings.

A separate double cleanup with live or expired parent and child passed all four
combinations assuming reversible registration. A retained registry entry failed
despite visual removal. A foreign replacement link was preserved and failed exact
restoration. Neither the inverse nor input consumption is proven by simulation.

### Smallest passive stock trial

**Strict hypothesis, pending separate clearance.** One disposable Offline field opening,
60 s maximum, no AP widgets, edits, forced calls or input injection. Observe stock menu events,
relative times, device, ephemeral owner identities, stack links, state flags, selected
and focused piece names and focus ownership. Stop on ambiguity or timeout.

1.  On settled Status observe Left then Right. Require Exit then Status, never
    confirm Exit. Record native highlight and glyphs. Confirm Status once.
2.  Compare FieldMenu and Status through opening, activation, close flags and
    listener changes. Check `UIManagerComponent:GetMenu` identities and
    `MenuBase:GetTopMenuName`, `GetPrevMenuName` and `GetNextMenuName`.
    Observe one mapped child Back through release. Record
    whether the original field instance and piece survive, the return callback,
    selection, focus and any parent input. Stop if a tutorial or dialog intervenes.
3.  After 500 ms try one stock Direction and verify its destination. A separate
    field Back must return to play with no menu or listener for 2 s. End capture.

Repeat separately for keyboard and controller before testing hold, remaps, swapped
Decide, device changes, all stock routes, restricted menus, owner loss and reload.
This baseline cannot prove a new piece can be registered or torn down safely.

### Stock keyboard evidence

**Static, Steam 1.53.93354 (#97, #99).** The [trial](#smallest-passive-stock-trial)
is a hypothesis. No new live observations. Keep a chronological record separate from
the strict comparison. For example, a close before release, an empty child selection or
a replacement field owner can answer a question even when the comparison fails.

Read the effective `WDT_FieldMenu` and `PageMainMenu/WDT_StatusMenuPage` exports as
in [Stock traversal](#stock-traversal). Under each generated class, find
`InputActionDelegateBinding.InputActionDelegateBindings`. For each tagged
`BlueprintInputActionDelegateBinding` read `InputActionName`, `InputKeyEvent`,
`FunctionNameToBind` and `bConsumeInput`. Of 21 field and two Status bindings,
these seven have the following `InpActEvt_<action>_K2Node_InputActionEvent_<suffix>`
functions. Follow each function's call at byte 10 to its own class's ubergraph.

| Owner | Action | Press suffix → entry | Repeat suffix → entry |
|---|---|---|---|
| Field | Direction_Left | 22 → 874 | 23 → 712 |
| Field | Direction_Right | 27 → 431 | 28 → 86 |
| Field | Decide | 41 → 7057 | |
| Field | Cancel | 40 → 6992 | |
| Status | Cancel | 3 → 401 | |

All seven serialize consumption enabled. Neither Cancel binding includes release.
Consumption at runtime, the mapped device and the recipient of release remain open.
Status also has `AppInput_Cancel` at ubergraph entry 1230. Its SDK parameter
`EN_AppInputEventType` distinguishes Pressed, Released and Repeat. Whether this
path runs for keyboard Cancel or duplicates the other callback is unknown.
Keep both sources distinct. A close callback cannot establish release or tap duration.

#### What a passive observation can establish

These candidate sources come from the Steam SDK and cooked scripts. A declaration alone
cannot establish that a result is available or safe to query.

| Question | Direct event or sample | Limit |
|---|---|---|
| Solo Offline and unrestricted field | Sample [the four session results](engine.md#network-mode-and-sessions), `AppFlowManager.CurrentFlowState`, `ActiveTransition` and `FieldMenuUIComponent:IsUIRestrictedMode` | Field dispatch reads `BPIsOnlineMode` at 163. That leaves rescue, multiplay and other players unresolved. Missing safety evidence stops the trial. |
| Exact owner and enabled piece | Sample world, local player, controller, manager membership, `MenuBase.Caller`, `MenuPieces`, the two named field members and `MenuPieceBase` group, type, tags and `bIsEnable` together | Require a verified lifetime identifier or complete creation and retirement coverage. A name, address or object index can recur. |
| Wrap and return destination | Observe mapped callbacks, then sample `SelectedMenuPiece` and `FocusedMenuPiece` independently. Record highlight and glyphs visually. | A sample proves a destination at that instant. The route, repeats and intervening actions require events. Glyphs alone cannot identify the input source. |
| Actual user focus | A naturally occurring `Widget:HasUserFocus` result for that controller and widget can establish an instant | A focused descendant, keyboard focus and the menu's focused piece answer different questions. No continuous focus source verified. |
| Child and stack | Sample `UIManagerComponent:GetMenu`, `GetMenuGroup`, `MenuBase:GetTopMenuName`, `GetPrevMenuName`, `GetNextMenuName`, `bIsActive`, `IsMenuOpening` and `IsMenuClosing` | Preserve flags separately. Link names need resolution to current instances. An inactive parent may still exist. |
| Lifecycle and Back | Direct dispatch of `OnStartOpening`, `OnOpen`, `OnActivate`, `OnDeactivate`, `OnClose`, `OnFinish` and `OnReturnFromAnotherMenu(Status)` on identified recipients | One close, callback order, mapped release and no leaked action need event coverage. A callback alone cannot establish removal. |
| Exclusive listener and teardown | Observe effective input routing and registration changes, then sample both memberships and return to play | `BeginListeningInput` and `EndListeningInput` calls alone cannot establish the effective listener set. Two clear frames two seconds apart leave the interval open. |

Use a monotonic clock and preserve order within a frame. Bracket sampled changes between
the last old and first new sample. Leave a timing bound unresolved when the bracket
straddles it. Exact dispatch order, counts, durations between events and absence of
intervening activity need lossless coverage of the relevant paths, including native
ones. Even a complete list of observed Blueprint callbacks may miss native dispatch.
Continuous safety needs authoritative state changes or an independently established
invariant. No such passive source is verified here.

An offline mock retained a child closing with release unknown and no selected piece.
It kept a parent Cancel after the return callback while release was unknown as a stop
witness. Neither sequence establishes Steam behavior. Keep registration and the
dedicated child on hold.

#### Two questions for a later keyboard trial

**Design only.** First ask where the visible highlight goes. Separately ask which
instance owns selection and receives Back. A visual result can stand on its own.
Keep the [strict comparison](#smallest-passive-stock-trial) for the second question.
Neither plan has live clearance. The choice of observer applies to this study only.

Both require a separately approved, disposable Steam Offline field with originals
isolated and hashed, cloud sync off, no tutorial pending and default keyboard mapping.
Use one opening within 60 seconds. Stop on ambiguity about safety or the next action,
an unexpected prompt, a load, save, device change or timeout. Keep the observed prefix,
end observation and check the original hashes after disposal. Never confirm Exit.

*   **Visible traversal on stock.** Requires an operator who can establish the Offline
    setup independently and distinguish Status and Exit on screen. If the window
    requires a machine-checked quiet session, this option alone cannot qualify.
    Use ordinary keyboard input with no mod. From settled Status record the highlight
    and prompts after Left and Right. Only if Status is clear, open it once. Record
    the visible child, the result of Back, the next Left and a separate field Back.
    Observe play for two seconds. Report displayed destinations and apparent return.
    The screen cannot establish session values, selected objects, user focus, callback
    order, listener state or release. A different visible route is evidence too.
*   **Development diagnostic without a config.** Requires separate approval for a
    development host and mod, no `archipelago.cfg`, and a reviewed development-only
    sampling command. That command does not exist yet. Missing config prevents the
    usual configured connection. The mod can still attach a character and store a
    binding, so this needs its own disposable baseline. Require a responsive game
    thread and resolved session, flow, UI and connection panel declarations.
    No preview, new widget, registration or connection request.

The existing `session` command (`ShowSession` in `src/dev/commands.cc`) reports
`cv::ReadSession`, the `CheckSession` verdict and synthetic refusal separately.
Require real quiet and synthetic refusal off. This one reading establishes neither
field readiness nor a later sample's safety. For each proposed game-thread sample
use `cv::RequireOfflineField` (`src/cv/flow.cc`). It checks `FieldAsHost` without
an active transition and applies the existing quiet-session guard including synthetic
refusal. Stop on failure. No second session policy or external memory reader is needed.
A quiet field alone cannot rule out a restricted menu or an intervening dialog.

Use the declarations in `src/cv/internal/cv/ui.h` and the ownership checks in
`src/cv/connection_panel.cc`. Resolve `UIHelper:GetUIManager` and
`UIManagerComponent:GetMenu` for FieldMenu and Status afresh. Validate the exact
class before sampling each menu. Preserve separate `IsActive`, `IsMenuOpen`,
`IsMenuVisible`, `IsTopMenu`, `IsMenuOpening`, `IsMenuClosing` and `IsMenuReturning`
results. For a settled field menu compare `GetSelectedMenuPiece` with the expected
main item class, name and widget tree outer. Keep absence distinct from an unreadable
sample. The Stats preview filters out other selections and transitions and can mount
a card, so it cannot serve as the sampler.

Bound the proposed command to one outstanding request at a time and a fixed sample
limit within the window. Measure game-thread cost and cancel pending work on stop,
unload or owner loss. Retain relative times and ephemeral identity comparisons only.
Samples can expose replacement and bracket changes. They cannot prove uninterrupted
lifetime, reciprocal stack links, focus, a return callback or exclusive input through
Back release. Those questions need independent evidence from the sources above.
Keep release and listener exclusivity unknown in both trials.

## Stats preview

**Development preview (#97, #99).** Both builds check the previous host record
once after title declarations resolve. Require live border and tree slots, widget type,
exact Border class and matching outer before removal. The release has no preview
command, preview declaration group, inspection or caption reader. Opening the field
menu alone does nothing by default in either build.

The dev command `preview-stats` requests one passive mount. The Steam 1.53.93354 SDK
declares `MenuBase:GetSelectedMenuPiece` with one MenuPieceBase pointer return at
offset zero, eight bytes. The keyboard trial sampled this getter. The cooked
`SelectFocusSlot` calls SetSelectedMenuPiece with FieldMenu02_Status at byte 144.
WDT_FieldMenuMainItem_C derives through ThumbnailPieceBase and SelectablePieceBase
from MenuPieceBase. Require that exact instance by class, name, outer and pointer
under the current canvas. The field menu must be active, open, visible, topmost
and neither opening, returning nor closing. The Steam trial below matched settled Stats. Selection
during transitions remains unverified. Focus alone did not identify the selection.

The Steam WDT_FieldMenu archetype has ScaleBox_1 around SizeBox_0 (1920×1080)
around CanvasPanel_0. Follow the single child at each step and require the same
tree. Border_RadarTestBG anchors to the top right with offsets (-870, 484, 768, 768)
and alignment (0, 0.5). Its right and bottom edges are at 1818 and 868. Reserve
another 44 units below it for the translated Border_ChengeOrthoWidthCtrl. On the
archived Underground Stats frame at 3840×2160, adjacent luminance differences
put the sides at x=2100 and 3636 and the bottom at y=1736. The bright prompt
pixels end before y=1804. Keep the full exclusion through y=1824 even when hidden.

Require WidgetLayoutLibrary viewport size 3840×2160 and scale 2. The SDK's Vector2D
is two floats. Stage the Hidden (2) border inset 146 and 72 layout units from the
bottom right. At that scale it spans [2188, 3548) × [1848, 2016) in pixels.
ForceLayoutPrepass then GetDesiredSize must show the complete caption with padding
fits 680×84. Reject unknown dimensions or overflow. Keep the native FieldName font
and foreground. This checks desired size only. See the
[Steam trial](#steam-stats-trial) for clearance on the tested frame.

The first line shows Archipelago, the status sampled at command time and the full
slot name. The second shows the full seed. This development preview uses the Border
brush to tint the whole card. That tint is temporary. The
[player design](../docs/scope.md#connection-menus) keeps the background neutral and
colors a small dot and the status word directly after it. A refusal is Offline. A
disconnected socket alone cannot distinguish a retry from a manual stop. The preview
uses red Offline for a confirmed stop and neutral Unavailable while retry state is unknown.
Loopback checks cover connection, refusal and disconnect.
This passive preview has no icon, mouse handler, settings or live status updates.

Recheck selection and verified binding before making it HitTestInvisible. Unverified
and unbound remain distinct in the identity reader. Neither gets a preview. While
shown, request inspection each tick. Loss of selection, owner, view, viewport,
Offline state or character dismisses it on inspection. No automatic return. Queue
latency and a close followed by immediate reopen between samples remain risks.

The Steam 1.53.93354 trial on `8febf7c` (strict DLL SHA-256
`73b397b061a033f024a5dcc13eb13e284084c56bf4a810597202eadbcc4df57f`)
stopped at the title after an unexpected desktop idle reset. The 3840×2160
client showed the configured Choose Offline label. No Continue, connection,
preview command, timing comparison, reload or game-test. The title screenshot
cannot establish field layout or input behavior.

### Automatic Stats trial mode

The development command `auto-stats 1` opts into showing the same passive
snapshot when Stats settles. Enable it in a quiet Offline field. It starts off
on each load. Use `auto-stats 0` to disable and remove an automatic card.
The explicit preview and automatic mode exclude each other. Neither changes
the connection. The status is sampled at mount and can become stale until
the next opening.

With the card hidden, check the Stats owner every six ticks. Require two
matching observations of the selected piece and tree before mounting.
Recheck the verified identity before showing the card. While visible, inspect
each tick as queue capacity permits. Dismiss on loss of selection, owner or
character lifetime. Require two absent observations before allowing another
mount. A rapid close and reopen may therefore miss a snapshot. Leaving the
field, a failed inspection or failed mount disarms the trial.

This trial keeps the W18 geometry and mouse transparency. Check the first
opening, Back, a reload with Stats closed, default-off behavior after reload
and a fresh opt-in. Measure timing with automatic mode both off and on.

### Automatic Stats on Steam

**Steam 1.53.93354, 2026-12-30.** Revision `c158dcbffdd25480bc61f3f36a9088ed79265f58`,
strict development DLL SHA-256
`112313fe75148ebe51aef931e36402a87fd749f91a8dd6b05de677a7346520cd`.
Used a fresh copy of the [same fixture](#steam-stats-trial), native Offline
and one teleport from the tutorial to the Underground Entrance Mistle.
The game and the local Archipelago connection have separate network states.

With Stats closed in the settled field, `auto-stats 1` left the HUD clear.
Opened inventory with Escape. The card appeared without a preview command.
Stock Back cleared it. Left automatic mode armed with Stats closed for the
one [game-test reload](engine.md#stopping-the-type-walk-early-89). The same
process reconnected. Stats opened without a card after reload, including
two settled samples 323 ticks apart. Closed it with Back.

A fresh `auto-stats 1` in closed play restored the automatic card on opening.
While still on Stats, `auto-stats 0` removed the card and left the stock
menu open with Status selected. Back returned to the field. No manual
`preview-stats` command was used. The two automatic cards both read
`Archipelago · Online | Slot Vein` and `Seed 85606265051996587371`.
The green bands in both 3840×2160 captures spanned [2188, 3548) × [1848, 2016),
24 pixels below the prompt reserve. These are settled frames. They give
no exact latency to first paint.

Selected `perf` intervals at the same Mistle, in microseconds of mod tick work.
Each reading resets the interval. The opening intervals include the stock
transition. No queue carry in the intervals below.

| Interval | Ticks | Mean | Worst |
|---|---:|---:|---:|
| Closed, off | 281 | 26.7 | 367.1 |
| Closed, on | 323 | 32.7 | 415.5 |
| First opening | 957 | 53.7 | 454.9 |
| First card held | 1,212 | 79.5 | 406.0 |
| After reload, Stats open with mode off | 323 | 26.9 | 368.9 |
| Opening after fresh opt-in | 1,093 | 52.9 | 426.2 |
| Second card held | 306 | 88.6 | 414.7 |
| Disabled, still on Stats | 463 | 25.8 | 404.3 |

The longest panel steps on the two openings were 421.0 and 401.4 µs.
Of 912 and 992 session reads during those intervals, three and four exceeded
the 20 µs diagnostic threshold respectively. The first held interval had
six such reads out of 2,426, peaking at 49.2 µs. These samples include
diagnostics. The card reports a snapshot. No test exercised status changes,
a simultaneous pickup or mouse handling. Travel and unload with the card
visible remain untested.

The isolated room recorded two joins and disconnects, no checks or deliveries.
Returned to the title after disabling the card and quit normally (exit 0).
The desktop and remote shell independently compared the original and final
hashes of the Saved tree (384 entries), scripts, loader and log, crash dumps,
deployment metadata and executable. All matched. Both channels also verified
the full backup and the seven-entry SaveGames backup. Steam Cloud remained
off at both checks. No new crash directory, configuration or stash remained.

### Steam Stats trial

**Steam 1.53.93354, 2026-12-30.** Revision `b5fff6473c466b89466f3de7c42c750c8b66d1a9`,
strict development DLL SHA-256
`9a6f650a16c48f6041ae790e7507d21e6a4bde7d24685e30eeec1376e1fd8eb6`.
Use a disposable copy of T, the isolated room95 fixture without collection,
slot Vein and the native Offline title choice. The client bound slot 1 with
zero merged checks. From the movement tutorial, one `teleport 1 0` reached the
Underground Entrance Mistle. Wait for settled play and verify Offline, rescue
Idle, no multiplay and zero other players before commands.

With the menu closed, `preview-stats` returned the expected stable Offline Stats
error (Task exit 201). Open the stock inventory. The first Stats frame had no
card. The native CountedVoiceNum change from 0 to 15 preceded the preview.
On settled Stats the same command returned `Stats preview shown`. The green
card read `Archipelago · Online | Slot Vein` and `Seed 85606265051996587371`.
The 3840×2160 frame and command's 2× viewport gate agreed. Compare the original
stock and shown frames (SHA-256 prefixes `e2661bfc` and `32822447`). The
green region spanned [2188, 3548) × [1848, 2016), with 24 pixels below the
Switch Display exclusion before the card. Neither the map nor its prompt was
covered.

The interval up to the initial stock menu sample averaged 25.4 µs of tick
work over 1,719 ticks. Through the preview sample it averaged 33.5 µs over
1,406 ticks, worst 466.2 µs. No queue carry in either interval. The longest
job step during the second interval was progress at 109.4 µs. One of 443
session reads took 28.9 µs, over the 20 µs diagnostic threshold. The mean
was 6.3 µs. These intervals include other work and cannot isolate the cost
of the synchronous command.

Stock Back removed the card. With Stats closed and the field quiet, the one
`task game-test` ran 15/16 successfully (Task exit 201). Only performance
failed, on the first tick after reload at 57.2 ms against 50 ms (#89).
The cold first tick took 66.2 ms. Both loads resolved 30 declaration groups
without errors. During the suite the worst tick took 217.9 ms, of which
217.8 ms was queue work. There were 28 ticks with work carried over. The
longest individual step was character save hooks at 3.9 ms. The first-tick
failure alone does not certify the remaining budgets.

The client reconnected once without another bind. Reopening Stats showed no
card until a fresh command displayed the same two lines in the same bounds
(frame SHA-256 prefix `17d0c891`). The second preview interval averaged
53.6 µs over 993 ticks, worst 496.7 µs. The longest job step was 123.9 µs.
Four of 962 session reads exceeded 20 µs, mean 7.0 µs and peak 42.4 µs.
The two Back intervals peaked at 462.9 and 520.1 µs of tick work. Session
reads exceeded 20 µs 15 and 11 times respectively, peaking at 29.8 and 72.2 µs.
Stock Back again cleared the card. Neither preview interval carried queue
work over. The room saw two joins and no checks or deliveries.

**Restoration.** Returned to the title, chose Offline and quit normally
(exit 0). With the game gone, restored the original 384 entries under
`Saved` and the deployment. Both the desktop and the remote shell verified
the full backup, the separate seven-entry SaveGames backup and the restored
files. Compared pre-run and final audits from both channels, including
`Saved`, scripts, loader DLL and log, crash dumps, deployment metadata and
the game executable. All four audit extracts were byte-identical (SHA-256
`455bbac466e475b219f954f9fa444acbee5794800a29772582ab8204ab239014`).
Steam Cloud stayed disabled at both checks.

This verifies only a passive, explicit Online snapshot at the tested resolution.
Test smaller viewports, long names, other statuses, child transitions, tab
changes, travel, unload with a mounted card and overlapping notices separately.
Check dismissal on stock Down, field exit, same-slot replacement and a
second request. Check other scales, oversized Unicode and damaged bindings.
The clickable strip and dimmed dialog still need input isolation, focus and
teardown proof.

### Steam idle clock

**Steam 1.53.93354, static check plus desktop observations.** The title trial
showed repeated idle resets with the cursor parked. The Windows idle counter
alone cannot distinguish the player's input from input sent by software.

Find the UTF-16 string `ScreenSaverInhibitor` used to name the worker. Follow the
worker table to its run loop. The loop signature on this build is
`31 DB 80 7F 08 00 74 0F 0F 28 C6 E8 ?? ?? ?? ?? FF C3 83 FB 32 7C EB E8`.
At offset 11 the call sleeps for 1.0 × 1000 ms. The loop at RVA `0x10033a51`
counts 50 sleeps while enabled. At offset 23 follow the call and jump to the
`SendInput` import. The function submits one 40-byte mouse input with zero
horizontal and vertical movement and the move flag. The loop repeats. Offline
checks rejected changes to the count, time multiplier, mouse flags or call.

The observed cadence is consistent with that path. There was no live tracing
of individual inputs. Check desktop availability before launch. During the game
keep the idle samples alongside the foreground window, cursor, visible menu and
selection. Stop on unexplained actions or any sign of another user.

## Controller Back and button prompts

**Status:** static, Steam 1.53.93354 SDK declarations. In the
[title and field packages](#title-and-field-dispatch), the following callbacks take a
`Key` of type `/Script/InputCore.Key`. Its `KeyName` identifies the physical input.
Observe a stock Cancel first on each surface, with no edit box, and retain only the
key name for the comparison. Avoid recording general keystrokes.

| Owner | Reflected callback |
|---|---|
| `WDT_FieldMenu_C` | `InpActEvt_Cancel_K2Node_InputActionEvent_40` |
| `WDT_TitleMenu_C` | `InpActEvt_Cancel_K2Node_InputActionEvent_28` |
| `WDT_SaveDataLoad_C` | `InpActEvt_Cancel_K2Node_InputActionEvent_12` |

`ActionPlayerController_C` derives from `/Script/Extensions.BaseInputController`.
Compare `GetInputController` with the widget's owning player. On a matching controller,
compare `IsKeyForActionPressed` and `WasKeyForActionJustPressed` for `Cancel` with
the physical key reads. Neither action query reports release. Test the observed key
with `/Script/Engine.PlayerController:WasInputKeyJustReleased` while editing.
A release without the opening control or after a mapping change is inconclusive.
Do not flush or retrigger the parent's action.

Prompt candidates under `/Script/Extensions` are
`InputDeviceManager:GetCurrentInputDeviceType` and
`PlatformManager:GetKeyImageDataForInputEvent` (world context, input event name,
positive direction, key type). The latter returns `STR_PlatformSpecificImage`.
Device type and key type are different enums. Check the prompt against the stock
glyph after switching devices and under both `ConfigurationUIComponent:GetDecideButtonType`
settings. The declarations alone establish neither the mapping nor a consumed Back.

## Back and teardown rehearsal

**Status:** offline simulation only (#97). The Steam 1.53.93354
[release trial](#cancel-on-the-escape-release-read) saw only the release. Its probe
actually removed on *any* of down, just pressed or just released. Holding Back could
therefore expose the parent before release. The probe also recorded a parent Cancel
without rejecting it immediately and accepted a release after focus loss.

Replayed the two-box probe with a fake object array, controller, menu and 16 ms tick.
After the opening Escape has been up for 300 ms, mount once, keep the owner active and
verify focus. Inject each of these independently while armed.

| Injection | Required result |
|---|---|
| Down and just pressed, held 700 ms | Stay mounted until just released with down false. Remove once on that tick. |
| Owner receives Cancel or Decide | Stop and remove. No successful Back verdict. |
| Neither child focused on release | Stop and remove. No successful Back verdict. |
| Owner closes or controller becomes stale | Stop. Remove only a still-live root. Never reactivate the owner. |

The held, leaked Cancel and lost-focus cases failed on the old probe. With the release
and focus conditions and a parent input guard, those three and nine controls passed
(owner close, normal return, second menu detected, no return, early Down, swallowed Escape,
missing opening control, held opener through the mount gate and stale controller).
The observer cannot consume a leaked action. Even a matching focus sample and clean removal
need a separate native input check. These results say nothing about Slate dispatch with
text, remapped controls, controller input or the cost of removal.

The [native dialog trial](native-ui.md#the-live-window) saw close alone for Cancel and
a decision followed by close for No. Test both paths separately on consent prompts. Never
treat closing a dialog as approval.

## Field identity

**Status:** portable tests only (#99), game-mod-libs `5aa6765`.
`ap::ReadMenuIdentity` is a read on demand for the attached Offline character.
`CharacterReady` checks attachment, session and native slot. Re-read the live progress
record because another character can occupy the same slot. Decode it with the existing
carrier and library readers. Require a 16-hex-digit save ID per the pinned specification.
Require the same ID, seed, AP player number and slot name as the attached binding.
Item progress can change without changing identity.

*   A complete bound match supplies the full seed and slot name together. Keep both
    read-only even disconnected. Only the endpoint and masked password are editable.
*   A matching fresh binding gives `Unbound`. The slot name is then an input.
*   Otherwise show `Unverified`. Neither absent nor damaged data proves `Non-AP`.
    Discard any previous pair. This includes a binding change awaiting matching evidence.

`tests/ap/connection_menu_test.cc` exercises the runtime with fake game memory, including a
long saved name with a different configured slot and an unavailable endpoint, a replacement
in the same native slot, a changed name, title and unload. Valid Unicode survives without
a config. Reject names that would change during conversion to native text. The reader
neither attaches nor writes. Only an explicit dev preview reads it for display.
It cannot establish which character a title row represents.

## Inventory pointer samples

Development only. Run `task host -- menu-pointer` in a quiet Offline field, immediately
after opening Stats, again after leaving the mouse idle, and after Back. Repeat after reload.
Record the elapsed time from opening. The command reads once on the game thread. It does
not acquire focus, inject events or change the input mode.

Steam SDK 1.53.93354. Read `BaseInputController.GetInputController(WorldContext)` on the
current game instance, then `PlayerController.bShowMouseCursor` and
`Controller.IsLookInputIgnored`. The former shares a byte with unrelated flags.
Resolve the named FieldMenu again. If present, report the active, visible, settled top
menu predicate from the Stats preview, `MenuBase.IsEnableMouseEvent`,
`IsEnableMouseEventBlocking`, `IsAlwaysShowMouseCursor` and `Widget.IsHovered`.
An absent menu has no readings. An unresolved or stale receiver fails the command.

These flags describe the stock objects at sample time. Verify the camera separately.
A hover on the root does not prove a specific child received a press or release.
The inventory must own the mouse throughout its open interval, including after idle.
On close, gameplay must regain control. Keep modal clicks away from the stock inventory.

## Inventory mouse policy

The target for #97 and #99 is a clickable AP strip below the map and its prompt. Measure
the icon, Settings and wrapped plain text in the same scaled coordinates as the map and
safe area. Preserve the full verified slot and seed. A string test cannot establish fit.
See the earlier [overlap](#field-menu-panel).

### Stock mouse evidence

Steam 1.53.93354, static only. Repeat the [dispatch probe](#reproduce-the-dispatch-probe)
on the effective menu packages and sidecars. Compare function exports, widget defaults
and the SDK declarations in Extensions. Numbers below are logical Kismet offsets within
the named widget's event graph unless marked serialized bytes. Account for widened
references and names and check jump targets against instruction boundaries.

*   At serialized byte 25 of `BP_FieldMenuUIComponent.Open`, `OpenTopMenu` requests
    `WDT_FieldMenu_C`, layer 6, with ShowCursor true. Left-click enters at 5905,
    selects a piece and reaches `SwitchToAnotherMenu` at 5946. Right-click at 5999
    reaches `Deactivate` at 5974. Mouse enter at 6403 can change selection at 6814.
    Prevent behind-dialog dispatch before these handlers, including hover and right-click.
*   `WDT_ConfigHeader` checks the Back subpiece at 417 and sends CloseMenu at 469.
    `WDT_ConfigNetworkPage` handles left-click at 2434. The branches at 2555 and 2945
    lead to password and code-name editing via separate `WDT_CommonMouseArea` targets.
    The boxes start read-only and hit-test invisible. Borrow the pattern with independent
    editors. `WDT_PasswordInputDialog` can write the game's matching password at 1194.
    Set the password mask before showing the box. See [dummy entry](#keyboard-back-with-dummy-text).
*   That dialog and `WDT_YesNoDialog` both default to `bEnableMouseEventBlocking`.
    Their LeaveDialog functions call EndListeningInput, DiscardActionInput and
    StartClosing at serialized bytes 0, 47 and 68. The SDK shows additional piece
    registration on MenuBase without an evident remove-one inverse. Verify top listener,
    blocking owner, capture, full-screen shield, caret and exact removal independently.
    A dim image and a detached widget alone prove none of these.

### Native mouse routing

Steam 1.53.93354, static. Compare the registered class constructors and virtual
tables with the UUserWidget wrappers for `/Script/UMG.UserWidget:OnMouseButtonUp`
and its down, preview and capture-loss counterparts. Start the blocking-owner
comparison at `/Script/Extensions.BaseInputController:GetMouseEventBlockingMenu`.
Follow the final table installed by the subclass. For example, DialogBase
installs its own table after the MenuBase constructor. The UMG bridge dispatches down, preview
down, up and capture loss through slots at byte offsets 0x350, 0x358, 0x360 and
0x3f0 respectively. These are observations on this executable only.

MenuBase, DialogBase, MenuPieceBase and ButtonPieceBase all route up to the
default reply at RVA `0xef7e80`. The menu and piece down paths compare the
current blocking menu with the owner at `0x71482e7` and `0x7148e3c`. On the
dispatch path the left, right and middle callbacks precede the consume flags.
Consuming a click there can be too late to prevent a selection or dismissal.

A new receiver must prevent stock dispatch before down, handle capture loss
and retain the matching release even if the pointer leaves the dialog. Prove
that it disconnects safely during paused unload. Neither the stock click
delegates nor a hit-test-invisible preview establish these properties.

### Native checkbox as a possible Settings control

**Static only, Steam 1.53.93354.** A private native checkbox could supply a
completed toggle without installing a callback into the mod. Start from
`/Script/UMG.CheckBox:GetCheckedState` and compare `IsPressed`. The first
reads the live Slate checked attribute if the child exists, otherwise the
stored state. The second reads a pressed bit and returns false without the
child. A false pressed bit alone cannot identify a click.

Follow the ASCII `SCheckBox` reference in the builder that reads the UMG
widget's style and focusability. The default arguments supply zero for
`EButtonClickMethod` (DownAndUp). Compare the left-button paths with
`/Script/UMG.WidgetBlueprintLibrary:CaptureMouse` and
`/Script/UMG.Widget:HasMouseCapture`. On this build the native down path
requests capture using the same function as CaptureMouse. The up path clears
the pressed bit, checks geometry and, in the default mode, requires capture
before taking the toggle path. The UMG callback stores the new value before
broadcasting the state change. Local instruction checks rejected six mutations
covering the default, pressed bit, capture gate and state write.

This is a candidate for **opening Settings only**. A sampled value is a
level, so two toggles can cancel between reads. It cannot identify a unique
press or prove that no other widget saw the gesture. Check the actual click
mode and focus, right-button routing, capture loss, mouse release outside,
stock selection and cleanup in isolation before considering it for display.
No connection action should follow from a polled state change.

### Read-only Settings probe

**Steam 1.53.93354, 2026-12-30, #97, #99.** The experimental build at
`1cd3549` (DLL SHA-256
`f04b657609a1c67be5397eec2c174648d85b659bb225f3d76e405af0a89ab690`)
rendered a Settings checkbox but did not report the expected hover. The
candidate omits that experiment. It retains the passive [Stats preview](#stats-preview).

The experiment placed a private Border and canvas above the highest slot on
the inventory canvas. It split the 680×84 footer into a 504×84 status card,
a 16-unit gap and a 160×84 CheckBox with a label using the FieldName font.
Only the checkbox and an open dimmer could take hits. The dimmer was a
Button with no action. The SDK exposes Widget.IsHovered, HasMouseCapture
and HasAnyUserFocus, and CheckBox.IsPressed and IsChecked. The probe required
a sampled press with capture and a hovered release before showing a read-only
dialog. No sample could authorize a connection request.

The disposable character joined as Vein in seed `85606265051996587371`.
The game stayed Offline. On 3840×2160 Stats at 2× scale, the label appeared
inside the reserved control rectangle below the map. Moving the Windows
cursor with `SetCursorPos` to (3340, 1932) produced no control hover marker
in either log sample. The trial stopped without a click. Explicit removal
succeeded and stock Back returned to the quiet field. No dialog, focus,
input isolation or reload result follows from this trial. All 32 declaration
groups resolved. The first tick took 43.0 ms. Across 1546 mounted ticks,
the longest panel step took 143.5 µs with no carry.

**Stock comparison.** After the [Steam reload](pickups.md#ground-rule-capacity)
in `508cc19`, with the experiment absent, one absolute `SendInput` mouse move
went from (1920, 1080) to (718, 602) on the first weapon slot in stock Stats.
Windows reported the target point and reset the input idle counter at the
move. The Status tab stayed selected. The slot's RGB bytes in the rectangle
[638, 797) × [522, 681) matched exactly before and after the move. No item
detail appeared. No mouse button was pressed.

These two runs used different inputs and targets. Neither establishes that
Slate saw the motion, that the weapon slot responds to hover alone or that
the checkbox was on the hit path. Before another private widget trial, find
a stock target with a known visible mouse-enter response and verify it
with the same input method.

**Standalone unload risk.** If game ticks stop through the shutdown timeout,
the host removes the hooks after the shutdown callback returns. A replacement
DLL can remove the recorded root, but without one an open dimmer can still
intercept input when the game resumes. Require game-thread removal before
unloading, including while paused, before introducing an interactive layer.
Sampling also misses short presses or intervening capture loss. Keep it out
of the [request adapter](#settings-requests-from-the-inventory).

### Stock cursor ownership

**Steam 1.53.93354 (exe SHA-256 `8fa550fe…0e172`), static only, 2026-12-31, #97, #99.**
Addresses are virtual at image base 0x140000000. This executable relocates function
bodies into `.code` behind `jmp` thunks. Each address below is the body. Offsets are
instruction reads in that body. The SDK supplies the field names.

**Finding the routines.** Start at each reflected function's native exec pointer
and follow jump stubs. Each offset below locates a call or jump in the named body.
The constructor signatures each matched once in executable sections. Resolve the
vtable address at the indicated instruction, then follow the named slot's stub.

| Body | Path |
|---|---|
| CreateMenu native `0x1470ef450` | `UIManagerComponent.CreateMenu` exec, body `0x1490d5a30`, +0x1DB |
| placement `0x14713cff0` (cited `0x14713d167` = +0x177) | CreateMenu native +0x45D |
| enable `0x14719e9a0` (cited `0x14719e9a6` = +0x6) | placement +0x1A8 |
| `bGamePadOnly` gate `0x1468e4370` | enable +0x1CC. The owner object (singleton +0xF8, byte +0x30) is still unproved |
| show `0x147196e80` | enable +0x4C3, tick +0x5DF |
| hide `0x147196cb0` | tick +0x5C2, close +0xDF |
| StartFinishing native `0x14719fdc0` | `MenuBase.StartFinishing` exec, body `0x1487c85a0`, +0xB8 |
| close `0x1470fe020` (cited `0x1470fe0c1` = +0xA1) | StartFinishing native +0x1A7 is `call [rax+0x548]`. MenuBase vtable +0x548 holds stub `0x14093cc50`, which leads here |
| top listener `0x146f33d70` | `BaseInputController.GetTopListenerObject` exec, body `0x147b4bd50`, +0x68, tick +0x2D8 |
| `SetTimeToHideMouseCursor` impl `0x14719a720` | its exec, body `0x149124530`, +0x6B. The impl is `movss [rcx+0x160], xmm1; ret`, which confirms TimeToHideMouseCursor = +0x160 |
| GameOnly applier `0x14d1e9af0` | `WidgetBlueprintLibrary.SetInputMode_GameOnly` exec, body `0x14d4a5210`, +0x60. The vtable `0x142d98940` is from its `lea` at +0x9 |
| GameAndUI applier `0x1418efe40` | `SetInputMode_GameAndUIEx` exec, body `0x14d4a4f20`, +0x121. The vtable `0x142d98930` is from its `lea` at +0x18 |
| hide and show mode structs | hide +0x129 `lea` → `0x142d98940`, show +0x12B `lea` → `0x142d98930` |
| `IsAlwaysShowMouseCursor` impl `0x14713e250` | its exec, body `0x1487b7630`, +0x1E. The impl is `movzx eax, byte [rcx+0x274]; ret` |
| `SetBoolPropertyByName` impl `0x141ec8080` | its exec, body `0x150b59950`, +0xE1 |
| FindField walk `0x14ee586d0` | setter impl +0x23 |

| Body | Signature (exactly one match in the executable sections) | Use |
|---|---|---|
| UIManagerComponent constructor `0x1470b0850` (cited `0x1470b08e9` = +0x99) | `40 53 48 83 EC 20 48 89 CB E8 ?? ?? ?? ?? 48 89 C2 48 89 D9 E8 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 03 48 8D 05 ?? ?? ?? ?? 48 89 43 28 48 8D 05 ?? ?? ?? ?? 48 89 83 F8 00 00 00 48 8D 05 ??` | +0x19 `lea` → vtable `0x142d9da80`. Slot +0x300 holds stub `0x14096f590`, which leads to tick `0x1471a5970` |
| MenuBase constructor `0x1470aed90` (cited `0x1470aee0d` = +0x7D) | `48 89 5C 24 08 57 48 83 EC 20 48 89 CB E8 ?? ?? ?? ?? 31 FF C6 83 58 02` | +0x1B `lea` → vtable `0x142d9aa40` (its +0x548 is the close entry above) |

**The stock owner.** `UIManagerComponent.CreateMenu` (body near `0x1470ef71d`) stores
its ShowCursor argument at MenuBase+0x2BD and sets +0x2BC. Both lie in the SDK's
`Pad_2B0`. The stack slot matches the eighth argument. When the menu is placed
(`0x14713d167`), the manager increments a cursor request count at UIManager+0x210
if both bytes are set. It then calls the enable function (`0x14719e9a6`). On close
(`0x1470fe0c1`), it decrements the count. At zero, with UIManager+0x214 set, it calls
hide and clears +0x214. `BP_FieldMenuUIComponent.Open` passes ShowCursor true for
`WDT_FieldMenu_C`, so the inventory owns one count from open to close.

**Enable** (`0x14719e9a6`) returns at once if +0x214 is already set. Otherwise it
needs the platform name `"Windows"` and a false byte at +0x30 of an object reached
from a singleton (`0x1468e4370`). That offset matches `UAppSettings.bGamePadOnly`.
The owner was not proved. No cooked `DefaultGame.ini` sets an AppSettings section.
If the cursor has been hidden for longer than `HiddenTimeToCenterMouse` (+0x164,
using the hide time at +0x228), it calls the viewport's vfunc +0xE0 with half the
viewport size, which centers the mouse. Then it sets +0x214 and calls show. W34b's
Stats park at (1920, 1080) on 3840×2160 matches this centering.

**Show and hide change the input mode.** Show (`0x147196e80`) sets
`APlayerController.bShowMouseCursor` (0x5B0 bit 0) and calls the controller's vfunc
+0xB18 with the struct vtable at `0x142d98930`. It records the show time at
UIManager+0x230. Hide (`0x147196cb0`) clears the bit, calls +0xB18 with the vtable at
`0x142d98940` and byte +8 = 1, and records +0x228. UMG's `SetInputMode_GameOnly`
body (`0x14d1e9af0`) builds the second struct the same way. `SetInputMode_GameAndUIEx`
(`0x1418efe40`) builds the first. So show applies GameAndUI with no focus widget,
DoNotLock and no hide-during-capture. Hide applies GameOnly with
bConsumeCaptureMouseDown.

**Auto-hide in the tick.** UIManager vtable `0x142d9da80`, slot 0x300 (`0x1471a5970`),
runs only while +0x214 is set. If the top input listener (`BaseInputController`+0x6E0,
`0x146f33d70`) is a MenuBase with `bAlwaysShowMouseCursor` (+0x274), it zeroes +0x220
and makes sure the cursor is shown. Otherwise it reads a Slate application time at
+0x4C0 and subtracts it from the current time. The +0x4C0 field is probably the last
user interaction, which is unverified. If that idle time reaches
`TimeToHideMouseCursor` (+0x160), and the cursor has been shown longer than +0x160
(using +0x230), it calls hide. If the idle time is below the threshold and the cursor
is hidden, it calls show. The UIManager constructor (`0x1470b08e9`) sets both
timeouts to 3.0 s. `SetTimeToHideMouseCursor` only writes +0x160. Neither field is
in a cooked asset (both Transient).

**Who keeps the cursor.** The MenuBase constructor (`0x1470aee0d`) sets
`bEnableMouseEvent` 1, `bEnableMouseEventBlocking` 0 and `bAlwaysShowMouseCursor` 0.
In UserInterface packages only `WDT_PageSkin` and `WDT_TitleLicensePage` name
`bAlwaysShowMouseCursor`. `WDT_FieldMenu` names only `bConsumeLeftClickEvent`, so it
keeps the defaults and is subject to the 3 s hide. `WDT_FieldMenu` calls
`BeginListeningInput(3, MaskAnalog false, MaskButton true)` at ubergraph 1993 and 2413.
The cooked input maps MouseX/MouseY to `Turn`/`LookUp`. Capture is
`CapturePermanently_IncludingInitialMouseDown` with `LockOnCapture`.

**A possible cause of the W34b result (unproved).** Stats was open for 67 s with no
mouse input before the first move, and 100 s before the return. If the tick hid the
cursor as read above, the manager had applied GameOnly before either move. A
captured move in GameOnly would reach the viewport as MouseX/MouseY. The field menu
leaves analog unmasked, so that move could turn the camera without any widget
hover. This would fit the camera turn on the return and no hover on the forward
move. It was not observed. Neither the cursor state nor the input mode at each move
was recorded. The result also does not show that the weapon slot lacks a hover
response. The hover frame shows no cursor, but captures may omit the hardware
cursor. Whether GameAndUI deltas reach the look axes is engine behavior and was not
read here.

**Consequences.**

*   Ownership: the stock count already pairs inventory open with show and close
    with hide, and hide applies GameOnly for gameplay. A second owner that calls
    SetInputMode or SetShowMouseCursor, or changes the timeouts or the count, would
    unbalance the count or fight the tick.
*   Observation: the states that matter are `bShowMouseCursor`, IgnoreLookInput, the
    manager's request count and enabled flag, both timeouts and timestamps, the top
    listener's class and its MenuBase mouse flags. Compare them on open, after 3 s
    idle, after one wake and on close. The offsets above locate these fields in this
    executable only. They do not specify how to read them.
    `InputDeviceManager.GetCurrentInputDeviceType` reads the manager's +0x100. It is
    not one of the cursor gates read here.
*   Trials: if the hide path is real, a move made while `bShowMouseCursor` is 0 may
    go to the camera, not to widgets. Confirm the cursor is shown before targeting
    and, on the stock timeout, keep within the 3 s window.
*   Camera isolation: the tick keeps the cursor shown while the top listener is a
    MenuBase with `bAlwaysShowMouseCursor`. Analog masking on the listener is the
    other stock mechanism. The [Steam trial](#steam-inventory-cursor-trial)
    tested only the cursor exemption.
*   Stock target (one movement sample): `WDT_FieldMenu.OnMouseEnterMenuPiece`
    (6403) can change selection (6814). If the top tab row consists of its menu pieces,
    hovering the tab next to Status while the cursor is shown should move the visible
    selection frame without a click. That frame is visible around Status in
    w34b-hover. The weapon slot belongs to a page, not to the field menu.
*   Open: identify Slate +0x4C0 and the `bGamePadOnly` owner, read whether the hover
    path in `MenuBase` and `MenuPieceBase` gates on `bEnableMouseEvent` or the
    blocking menu, and check camera input under GameAndUI in the game.

#### Stock readings on Steam 1.53.93354

At `262d87a`, the controller reported the cursor hidden in the field, the inventory
absent, and look input allowed. The first automatic sample after Escape was missed
because the harness compared Windows line endings literally. Two later reads
found a settled field menu, mouse enabled, blocking and always-show off, and the
cursor hidden. After a closed-menu reload the early sample succeeded. The cursor
was visible when Escape returned and hidden 17 and 19 seconds later with the
same menu flags. No pointer motion or clicks. The game-test run passed 16/16.
First ticks took 43.0 and 32.1 ms. These samples show the transition, without
measuring the exact hide delay or establishing where motion would go.

### Automatic inventory cursor

`auto-stats 1` in the development build follows the stock inventory before testing
the selected tab, caption or viewport. While the settled field menu is the top
input listener, request its native exemption from cursor hiding. Check the
listener with `BaseInputController.GetTopListenerObject`. Leave the manager's
request count, timeouts, camera settings and input modes alone. A child or dialog
that takes input has its own policy. Explicit `preview-stats` stays passive.

Steam 1.53.93354. Follow the exec thunks for `MenuBase.IsAlwaysShowMouseCursor`
and `KismetSystemLibrary.SetBoolPropertyByName` to the bodies at virtual addresses
`0x14713e250` and `0x141ec8080`. The getter reads the same byte as the manager.
The setter finds the first matching bool in the receiver's class or its bases.
It can return silently without changing anything. Require the actual field on
`MenuBase`, one native bool with no shadow on the concrete class. Use its own
name and compare field and getter before and after the call. Reject disagreement.

Record an override only for a previously false flag. Retain the menu slot,
address and name as plain host data before the write, including if readback fails.
The flag follows the menu across a widget tree rebuild. A busy slot stays pending
for cleanup. A fresh opt-in finishes any prior restoration before accepting the
same owner again. The setter might have cleared the flag before readback failed.
This recovery is covered by a fake game-thread test after the Steam trial below.
The game thread retries independently of the card and opt-in, with
at most one job outstanding. Never write through a different slot occupant. Back, ownership loss,
departure, disable and shutdown end the request. If the game thread stops through
the shutdown timeout, a subsequent development load can finish cleanup. Without
another load a surviving menu may keep its cursor until it is destroyed. The
stock close path still releases its own request. No mod callback is installed in
a widget.

**Final development unload (#97).** Close the inventory before unloading. The
two-second game-thread wait cannot force a busy menu to become writable. The
surviving-menu test in `tests/cv/inventory_cursor_test.cc` checks both an available
menu and one still busy during the last callback, with no subsequent tick or load.
In the second case only the native preference and plain cleanup record survive.
Before shipping, require an acknowledged game-thread release before final unload
or use a stock owner whose lifetime ends with the menu.

#### Steam inventory cursor trial

On 2026-12-31, Steam 1.53.93354, development revision `16416e1` (DLL SHA-256
`02adbf7c54c89e1db5626d9e04de601972d050f5dff18a2d0f10574ebc53452e`).
Offline, disposable slot 1 in the isolated five-check room, Underground Entrance,
3840 × 2160 at scale 2. Used `auto-stats 1` once from the closed field in each
load. Sampled settled menus, without measuring the first frame or the precise
timeout. Seconds below start at the return of the Escape command or the disable reply.

| Observation | Cursor | Always show | Top listener | Hovered |
|---|---|---|---|---|
| Inventory closed | hidden | absent | absent | absent |
| Stats at 18.7 and 21.8 s | shown | yes | yes | no |
| Back before and after reload | hidden | absent | absent | absent |
| Closed-menu reload, fresh opt-in, Stats at 14.7 and 17.8 s | shown | yes | yes | no |
| Pointer moved onto the second tab | shown | yes | yes | yes |
| Disabled while open, 27.5 and 30.6 s later | hidden | no | yes | yes |

The two Stats views showed the green Online card, slot Vein and the full seed.
One mouse move from (1920, 1080) to (776, 392) moved the white frame from Stats
to Inventory, changed the heading and hid the card. The equipment and map
remained on screen. This shows a stock response to movement. It leaves open
whether the stock selection changed with the hover. Stopped movement there.
No mouse buttons, return movement, custom click handling or modal were tested.
The player stayed at (-15840.7, -4968.5, 38371.8), yaw −180°. The controller's
ignore-look flag stayed false, so that flag alone cannot diagnose camera movement.

No visible camera shift between the settled frame and the hover frame. Compared
three background regions left of the menu, below the equipment and right of the
map. The lowest mean absolute grayscale difference at sampled high-contrast
points was at (0, 0) in all three searches over ±12 pixels in each direction.
A six-pixel horizontal shift of the reference returned (6, 0) in each control.
This compares endpoints only. The screenshot does not establish pointer capture.

The one closed-menu `task game-test` passed 16/16. Both loads resolved 34 groups
without errors. First ticks were 42.6 and 31.9 ms. The longest panel steps in
the two open intervals were 656.2 and 899.0 µs with no queue carry. Session
reads averaged 6.9 and 7.6 µs, with 10 and 30 over 20 µs. Startup included a
9.3 ms Archipelago events step. The suite interval included a 215.1 ms queue
tick, 28 ticks carrying work and a 3.8 ms character save hooks step. These
intervals include setup and test work. No unload or reload with the menu open.
Two connections, one bind, no checks or deliveries. Normal Offline exit, code 0.

#### Re-enabling the cursor on an open inventory

Same Steam build, room setup and scale, fresh disposable character on 2026-12-31.
Development revision `57f8963`, DLL SHA-256
`d61d7debb4b757ccc02f6c8291a1c119f338b5afbb798aa926c85e28f846396e`.
Opened Stats from the field with automatic display enabled. With Stats still
open, sent `auto-stats 0` and then `auto-stats 1` once before and once after
a closed-menu reload. In each pair the second request started 1 ms after the
first successful reply. No mouse motion, clicks or forced game faults.

| Observation | First load | After reload |
|---|---|---|
| Seconds after Escape returned, before toggling | 12.588, 15.707 | 11.805, 14.921 |
| Seconds after the new on reply | 24.777, 27.894 | 21.013, 24.127 |
| Longest panel step in the open interval | 795.9 µs | 473.2 µs |
| Session read mean and count over 20 µs | 7.2 µs, 24 of 9325 | 6.7 µs, 33 of 7223 |
| First tick | 42.4 ms | 33.1 ms |

One passive pre-toggle sample came 195 ms before the planned 12 s minimum.
Kept it as early evidence. All four post-toggle samples exceeded 20 s.
The settled inventory was the top listener with the controller cursor shown and
always-show true at all eight readings. The card was visible after each pair.
Back removed the menu and hid the cursor both times. The exit plan inherited
a no-card expectation from the previous run. This run ended with automatic
display enabled, so reopening Stats for normal exit showed the card as designed.
Neither open interval carried queued work forward. The commands and samples do not measure
intermediate frames or prove that a failed readback occurred in the game.

One `task game-test` passed 16/16. Both loads resolved 34 groups with zero
errors. The host restored the slot 1 binding and reconnected. Startup included
an 8.3 ms Archipelago events step. During the suite the worst queue tick was
215.2 ms, with 28 ticks carrying work and a longest step of 3.9 ms in character
save hooks. The host log through the second toggle had no errors or warnings.
The failed-readback case remains a fake game-thread test.

### Settings control

**Development only, offline so far (#97, #99).** This revives the [read-only probe](#read-only-settings-probe)
under the [automatic inventory cursor](#automatic-inventory-cursor). The probe's missing hover
fits the stock 3 s cursor hide; this has not been tested. Explicit opt-in:

1.  `task host -- auto-stats 1` in a quiet Offline field.
2.  `task host -- settings-control 1` while no card is shown (inventory closed or not on Stats).
    It refuses without automatic Stats or the `Settings control` declarations.
3.  Open Stats at 3840×2160, 2× scale. The footer becomes a 504×84 status strip, a 16-unit
    gap and a 160×84 native `CheckBox` labeled Settings, all in design units.
4.  `settings-control 0` disarms immediately. A busy panel can still block clicks until
    removal completes. If removal is pending, wait for `settings-pointer` to confirm
    absence. `auto-stats 0`, field exit, reload and shutdown also end the opt-in.

`task host -- settings-pointer` reads the control once: hovered, captured, pressed, checked,
focused, dimmer hovered, whether the view is open, and the control's and dialog's bounds in
viewport pixels. The bounds come from `Widget.GetCachedGeometry` through
`SlateBlueprintLibrary.LocalToViewport` at the local origin and at `GetLocalSize`. Steam SDK
`FGeometry` is opaque, 0x38 bytes, and Resolve checks the size. The command prints no caption
text, values or addresses. The bounds are the last arranged geometry. A hidden dialog's
bounds may be stale.

**Receiver.** The spawned checkbox has `IsFocusable` cleared before its Slate widget exists.
From the [static routing](#native-checkbox-as-a-possible-settings-control), only its own left
down and up inside its bounds, with capture, can toggle it. The default DownAndUp mode makes
the toggle a completed native click. No delegate, hook or mod pointer lives in a widget.
While a card is shown, the panel queues one inspection on every tick it isn't already
pending (`PreviewTick` clears the six-tick spacing). That is the spacing used to look for
a new Stats owner. Each inspection rechecks the stock owner, tree, Status selection and
caption lifecycle (stale), then samples the control. `SettingsWatch` in
`cv/connection_panel.h` then decides:

*   A held press (pressed with capture) defers the decision until release. A drag off the
    control and a double click between samples change nothing.
*   The view follows the checked level only after the control logged `Settings control
    hovered` since the last open, close or dimmer crossing. Every open and close, and every
    sample over the dimmer, clears that hover, whether or not it was logged. Each crossing
    back to the control is logged again, so every close click needs a fresh hover.
*   Focus on either private widget, pressed without capture or capture without a press, or
    a hover on a hidden dimmer or on both widgets at once retires the panel. The cursor is
    restored and automatic Stats ends. The full identity check (`current`) runs again on
    every open and close.

The view is a full-screen inert `Button` dimmer (alpha 0.76, not focusable) under the control,
plus a hit-test-invisible dialog showing the same verified caption. It is read only, its
actions marked disabled, and cannot reach the
[request adapter](#settings-adapter-on-matched-edges). Closing is a second click on Settings.
Stock Back, a selection change or owner loss removes the whole panel. In-game,
`cv::PointerReceiver` is still unwired. It stays the boundary for a future event-driven receiver.
These samples are levels, not events.

**Offline evidence.** Six watch tests failed 15 assertions against an inert stub. They cover
short clicks, a held press, a double click, drag-off, the hover gate, retirement and fit.
Against `01f9438`, a test of repeated crossings and of closing without a fresh hover failed
seven assertions in two cases, then passed. The automatic-lifetime test failed in two
mutants: one assertion when `SetSettings` ignored automatic Stats, and two when
`SetAutomatic` kept Settings across departure. None of these tests exercises Slate routing.

**Unload.** Every widget hangs from one recorded root `Border` in the menu's own tree.
Removal runs on the game thread at shutdown, and the next load of either build removes a
recorded root left behind. If the load guard holds back the root or its tree (its slot
still holds it), the record stays. Removal is retried every six ticks while no card is
shown, and before any new mount, which waits for it. While a retired root is still
recorded, disabling the control or asking for its pointer state reports
`Settings panel removal pending`. Wait for an absent reading before testing stock input.
A slot that holds another object, or
nothing, ends the record without touching that object. If shutdown cannot reach the game
thread (paused or stalled) and no further load follows, the widgets survive with the menu.
A closed view leaves only a check box that flips its mark and takes left clicks inside its
160×84 bounds. An open view leaves the inert dimmer taking left clicks over the whole
inventory until the menu goes.
Close the view and the inventory before any final unload. This is under the
`hot-reload until #97` exception on `RemoveConnectionPanel`.

**Not established.** Whether the control captured the pointer during the click, whether
`WDT_FieldMenu` or a piece sees a preview down or the left click, and right and middle
clicks. `SCheckBox` and `SButton` handle only the left button, so the others presumably
bubble to the menu, where right-click reaches `Deactivate`. Also unproved: keyboard input
behind the dimmer, and Back with the view open.

**Further tests.** Repeat the [first click](#settings-on-steam) before testing input behind
the dimmer. Use the disposable slot and the room, scale and
restore rules of the [cursor trial](#steam-inventory-cursor-trial). Run `menu-pointer` and
`settings-pointer` after each step and take a screenshot with each.

1.  Enable as above, then open Stats. Require the card and control, `view false` and the
    cursor shown. Record the control's pixel bounds. Record `perf` for the open interval:
    the inspection runs on every visible tick, so its longest step and queue carry need
    measuring.
2.  Make one absolute move to the centre of the measured control. Require `hovered true` and
    a `Settings control hovered` log line. Without both, stop and send no click.
3.  Send one left click. Require `checked true`, `view true`, the dimmer and dialog in the
    screenshot, the selected tab still Status (white frame unchanged) and no menu switch,
    item detail or camera turn.
4.  Move to a stock tab behind the dimmer without clicking. Require no selection change and
    `dimmer hovered true`. Left-click there once. Require no selection change.
5.  Move back to the control. Require a new `Settings control hovered` line, then click.
    Require `view false` and the dimmer gone. Click the second tab once and require one
    stock selection change, which removes the card.
6.  Separately, with the view open: Escape once (inventory closes, panel removed, cursor
    hidden). Then `settings-control 0` with the view open (panel removed, menu still open).
    Then a closed-menu reload. Leave right and middle clicks until left isolation holds.

### Settings on Steam

Steam 1.53.93354, 2026-12-31, development build `f2a0656`, DLL SHA-256
`fc7b4895f253a386311cbbf9657f1b53d113d3aa1bcd73f695c8a2c405668a71`. This was an assisted
Offline test with a disposable character, the isolated room95 and one teleport from the
tutorial to the Underground Entrance Mistle. It did not test the route to Oliver.

*   Before reload, disabling and re-enabling automatic Stats in the open menu left the
    cursor and card present after 20 seconds. Back closed the inventory.
*   One closed-menu `task game-test` passed 16/16. First ticks took 49.1 ms cold and
    34.4 ms on reload. Both loads resolved 35 groups without errors. The suite's longest
    queue tick was 220.2 ms with 28 ticks carrying work over. The longest step took 3.7 ms
    in character save hooks. After reload, settled play peaked at 344.5 µs per queue tick.
    Before reload the re-arm interval peaked at 458.5 µs, including a 456.7 µs panel step.
    These measurements exclude the click and dimmed dialog.
*   After reload and one reconnect, enabled automatic Stats and the read-only control.
    At 3840 × 2160 the checkbox occupied [3228, 3548) × [1848, 2016). The card showed
    Online in green, slot Vein and seed 85606265051996587371 below the map. Two settled
    samples followed the 12-second wait. An earlier read at 11.46 seconds was excluded.
*   One absolute move to (3388, 1932) produced one hover log line and two positive
    samples. One left click opened the view. The log recorded one new hover after the
    view opened. The dialog occupied [1240, 2600) × [820, 1340). The two samples showed
    checked, hovered and visible, with no press, capture, focus or dimmer hover remaining.
    The stock Status tab and camera looked unchanged.
*   `settings-control 0` removed the panel, confirmed by the absent reply and frames.
    The inventory stayed open. Back returned to play. The last frame before Back was
    about 25 seconds old. The first attempt to capture a pre-reload frame had omitted
    required arguments and produced no image. No gameplay input was repeated.

The button opened a read-only view. These samples cannot establish who saw the original
down or capture during the click. The trial did not click behind the dimmer, click again
to close, press Back while dimmed, edit settings or test disconnection. The next trial measured the
visible control and dimmer separately.

The first local stage check reported a mismatch for `global.ini`. Both deployment checks
verified all six files before launch. The retrieved `global.ini` also matched the verified
digest. After reload two quiet checks used the old expected connection count. Checking the
two joins and checking the transcript after exit confirmed no checks or deliveries. The game
exited normally. Both channels verified all 384 original Saved entries and the deployment
after restoration. This trial preceded the separate collected-trigger retry correction.

### Settings timing on Steam

Steam 1.53.93354, 2026-12-31, development build `41aa6b7`, DLL SHA-256
`8c3019ba62fb1d84a0ec632a23b0b7c6809d0ab0e9491baaaa8592279e7b0105`, with the
[required icon package](native-ui.md#required-pak-on-steam).

The first launch ended at the title. Two Enter taps did not advance Press Any Key.
After the idle movie, Space reached the network choice. The remaining time was too short
for the measurements. Quit via Offline without Continue. No room join or timing sample.
Both channels verified restoration of the deployment, ten stock paks and 384 Saved entries.

The second launch used a fresh backup, disposable character and isolated room95.
Waited through the title movie and used Space on the settled title. One teleport from
the tutorial to the Underground Entrance Mistle. Each `perf` read reset the counters.
After settling, took two reads with 12 seconds of no input or other commands between
them. The first two samples preceded the closed-menu reload. The others followed it.

Times in µs. Tick includes all mod work. Queue peak is the worst queue tick. The last
column identifies the longest individual job step. A progress step there only bounds
the panel steps from above.

| State | Ticks | Tick mean | Tick peak | Queue peak | Longest step |
| --- | ---: | ---: | ---: | ---: | --- |
| Field, closed | 724 | 27.1 | 427.6 | 399.9 | 125.0 progress |
| Passive card | 724 | 92.4 | 417.0 | 390.1 | 112.9 panel |
| Settings enabled | 724 | 114.6 | 461.3 | 434.5 | 127.6 panel |
| Hover | 723 | 108.2 | 456.5 | 413.9 | 135.8 panel |
| Dimmed dialog | 724 | 115.2 | 439.3 | 412.4 | 192.7 panel |
| Control off, Stats still open | 724 | 36.9 | 360.0 | 334.3 | 96.6 progress |
| After Back and disarm | 724 | 27.6 | 365.3 | 340.1 | 94.6 progress |

No tick exceeded 2 ms in these samples and no work carried over. These are different
menu states across two loads, without a paired control for every operation. They do
not measure an individual lookup or the time from click to paint.

*   Opening Stats with the control enabled also had a separate interval with diagnostic
    reads. The worst tick took 951.1 µs, the queue peaked at 924.9 µs and the longest
    step was the connection panel at 922.7 µs. The interval including the click had a
    184.5 µs longest step (panel). Neither interval carried work to the next tick.
*   One move to (3388, 1932) after confirming the checkbox on 3840 × 2160 Stats.
    Hover held through the idle interval. One left click opened the read-only dialog.
    Checked, hovered and visible after settling. The card showed green Online,
    Vein and 85606265051996587371. `settings-control 0` replied off and two reads
    found the control absent. The card, dialog and dimmer cleared. Stats remained
    selected. Stock Back closed the inventory and the cursor disappeared.
*   `task game-test` exited 0, 16/16. Both loads resolved 36 groups without errors.
    First ticks took 49.4 and 38.2 ms. Outside the Settings samples, the interval from
    startup through travel included three ticks over 2 ms, a 55.9 ms tick peak and
    a longest step of 6.0 ms (Archipelago events). During the suite the queue peaked
    at 228.4 ms, carried work over on 28 ticks and had one step over budget
    (character save hooks, 4.5 ms).

No second click, click behind the dialog, edit, capture loss, busy-root removal or
unload while open. The off command tested normal removal only. The dialog remains
development-only.

The log recorded one hover before the click and another after the view opened.
The room saw one join on each load and no checks or deliveries. Normal exit, code 0.
Both channels verified the 384 original Saved entries, backup, deployment and ten
stock paks after restoration. No new crash report.

### Offline policy and integration boundary

`ap/inventory_menu.h` and `tests/ap/inventory_menu_test.cc` model one owner at a time.
Supply a unique nonzero generation for every root or attachment replacement. Use
`ReadMenuIdentity` and refresh before input, handoff and completion. Losing the owner
or changing even the opaque token retires the model. Carry capture through the final
release even then. Preserve both halves of stock gestures begun outside Settings.
Restore the original selection and actual focus only after revalidating both targets.

Use `MenuServerStatus` for the AP label. Connected is green Online, Connecting or a
known retry gap yellow Connecting, refused or known stopped red Offline. The library
can be disconnected between attempts. Without retry evidence keep that case neutral
and unavailable. Never infer retry or success from a request. Keep verified identity
visible even when controls are disabled. When Disconnected has unknown retry status,
keep the sent request or its matching error on the same verified owner. Freeze edits until
status returns. Back can still dismiss it. The matching password or seed error may
arrive before the drop, during the gap or after the refusal. All three orders passed
in the offline policy tests. The original policy lost the ticket and the error when
the socket dropped. During the gap, ignore endpoint presence updates too. A stale
update used to enable Connect immediately on refusal without a fresh edit.

Prefill only a separately verified bare host or ws/wss host with optional numeric port.
Unsupported forms require entry. Keep drafts in native editors. Supply only endpoint
presence to the policy and freeze edits while a ticket is pending. Disconnect opens
Yes/No with No selected. Only a fresh Yes click queues intent. Take a matching ticket
once, hand the original snapshot and any edits directly to the [request APIs](#field-connection-requests)
and clear drafts even on failure. Those APIs retain authority. Back cancels queued work
and discards late replies. It cannot retract a sent request. Only correlate a result
with independent evidence. Never surface raw errors or the character token.

The policy itself performs no client actions. Mouse blocking, original focus, actual
release, resize, travel, unload and reload remain unproved. Unbound permits server,
masked password and slot drafts but cannot submit a request. First connect needs separate
review of exact unbound attachment, session eligibility, library proposal consent and
persistence before submission can be enabled.

### Settings requests from the inventory

The development-only `cv::PointerReceiver` pairs mouse edges before they reach the
menu policy. Give each enabled control a stable nonzero ID. Zero is a stock hit
outside the dialog and a blocked background inside it. Keep the original selection
and focus separate. A stock drag retains its release. Losing capture, changing owners
or stopping cancels activation. Keep routing held releases even after retirement.
Restore focus only after revalidating the original owner and both targets.

Offline tests drove a fake hit and capture through this receiver, the real policy
and the request adapter. Inert input failed eight receiver cases. Mixed buttons and
a stale hit on the dimmer also exposed errors in early versions. There is no live
mouse listener. A native implementation still needs exclusive handling before stock
dispatch, release observation independent of capture and safe removal during a pause.

Development builds have a game-thread adapter for one inventory owner. It records the
attachment generation and original identity on open. Before handling input, refresh
the policy with the current owner and independently established retry state. Do this
on discrete actions only. The carrier lookup scans the progress table.

On a matched release, pass the ticket and current editor values to `InventoryDialog::Submit`.
It checks the owner, attachment, character and link again before taking the ticket.
The existing request API checks the original displayed character before changing the
connection. Discard the editor contents on handoff, invalidation or error. Show only
the policy's fixed rejection message. The caller receives the underlying error.
Completion here means local handoff only. A later refusal needs independent correlation
before we can attribute it to a dialog.

The loopback test uses a fake game and two real local endpoints. The inert adapter
left the original connection open after Yes. With dispatch enabled the test checks
the second handshake's bound slot and password, an unchanged save, duplicate tickets,
bad edits, busy sessions, replaced owners and a reload of the very same character.
The test supplies stopped retry evidence after observing the manual disconnect.

### Settings adapter on matched edges

**Development adapter (#97, #99).** `ap::SettingsSession::Button` accepts the standard Unreal
`DownAndUp` sequence on private Connect, Reconnect, Disconnect, Yes and No buttons.
Slate owns capture. Only Clicked can activate a button. Pressed records the enabled
action, owner, control ID for this mount, status and closed mouse gate. Released and
Clicked must see the same state and arrive in the same game-thread queue drain.
The caller must deliver each drain with a fresh nonzero ID and discard pending events
on deactivation or capture loss. A drain alone cannot establish the native call stack.
The [Steam button path](#native-source-for-the-adapter) supplies the ordering.
Each click consumes the press before handing the pair to the existing policy and ticket
path. Capture loss, a different control or teardown cancels it. Loopback cases cover
one draft handoff, a duplicate click, missing or misordered events, a disabled control,
a replacement, owner and gate changes, loss, teardown and declining a disconnect.

The separate raw pointer path in `ap::SettingsSession` (`ap/connection_panel.h`) joins one
`cv::PointerReceiver` to one `InventoryDialog`. The receiver pairs each down with its release
before the policy sees either. A stock press stays stock through its release, so dragging it
onto a control activates nothing. A press on the dimmer, a release off the pressed control,
capture loss and a mixed gesture end with no activation. An edge from another owner retires
the session. The dialog refreshes on the press and the release only, and never per frame.
`Submit` revalidates owner, attachment, binding and status again at dispatch. Requests carry
the bound slot name and the drafts below. The password is never logged or shown.
The library's `ConnectionState::kDisconnected` covers both retrying and stopped.
Only `Client::IsDisconnected()` establishes a completed stop with no pending request.
Without it, a disconnected link stays `Unavailable` and Connect stays off.

The loopback test in `tests/ap/delivery_test.cc` drives independent edges against a real
server. It covers a drag from stock onto Settings, a dimmer press released on Disconnect,
another owner's edge, a busy session refusing the confirmed disconnect and a second release
of one press. It also covers Connect refused while retry evidence is unknown and accepted with
stopped evidence. The second handshake carries the bound name and the configured password, and
the log never does. Two mutants turned it red: ignoring the edge's owner (two assertions),
and inferring a stopped retry from the confirmed click on every edge (two). Inferring it in the
refresh alone, or only on the release, stayed green, because the next honest refresh or
`Submit` reset the dialog. Swapping the stock release for the target stayed green too, because
the policy keeps its own record of the press.

Each edge returns the receiver's full reply: consume, capture acquisition and release, and
the action. `Up` keeps them even when the request API refuses, and reports its error beside
them. `CaptureLost`, `Stop` and `CanDetach` pass the receiver's lifecycle through. Retirement
also retires the policy and still drains held ups. A second test drives a captured click,
capture loss during a press, a second button, `Stop` with a held press, and a release the
request API refuses (an endpoint with user info). Four mutants turned it red: dropping the
pointer effects on a refused request (3 assertions), ignoring capture loss (2), leaving the
policy open on `Stop` (1) and dropping the capture request from `Down` (8). A third test
reports another owner on a stock press and during a stock drag. Before the fix the receiver
retired but the policy stayed live (4 assertions red). Now the policy retires too, and the
stock release stays stock.

The session drives the [private editors](#text-entry-and-ownership) as the policy's effects ask, at
edges only. The caller's `MakeEditor` makes and mounts them once per opening of the credentials,
mounting only a successful `Create`. Editing is allowed only while the view's `edit_credentials`
holds and reading is available; reading lost after the make only leaves them read-only. Every
`clear_drafts` (Back, a Disconnect, a reset by status, the handoff) and retirement clears them. A
busy box keeps the editor, reported on each edge, and `CanDetach` false until a later edge or `Stop`
clears it. The drafts are taken once, only on a matched Connect or Reconnect release, never for a
Disconnect or a drag-off. The session uses the configured endpoint in two cases. The caller deliberately
omits the editor factory, or a working editor returns two empty fields. The request API
rejects a password submitted without a server.

If creating, enabling or reading the editors fails, Connect and Reconnect return a fixed
rejection and preserve the pointer reply. Only a later opening with fresh editors clears
the failure. A busy box delays that recovery. Loopback tests caught a fallback to saved
credentials after mask or reader loss followed by failed replacement. Review found the same
fallback on the first opening. The new test reproduced it with a missing password box,
a missing mask and an unavailable reader. Each case now rejects two attempts without another
connection. A successful reopening with empty fields uses the configured endpoint again.

Live editors count as a present server. The adapter wipes, with volatile stores, every copy it
doesn't hand to the request API. Its UTF-8 conversion (`ue::ToUtf8`) grows its string, so freed
partial copies can stay in the heap, as the copies inside that API and the library do. Loopback
tests drive the real session and editor on `test::FakeNatives` against the loopback server. They
cover typed drafts reaching the Connect command and no log, the configured password without edits, a
lone password refused, a drag-off reading nothing, Back and a Disconnect detaching without reading
and reopening making fresh boxes, reading lost after the make, a drop with unknown retry that keeps
the error making them read-only, a failed `Allow` on the Reconnect press (lost mask; stale and busy
box, tried twice; busy through Back and a reopening) sending nothing, a failed first make (password
box, mask, unreadable natives) refusing two attempts until a successful opening, no factory using
the configured endpoint, a busy box through `Stop`, and another owner's edge. Eleven mutants each
turned them red: ignoring the drafts (7 assertions), falling back when only the server is empty (2),
ignoring `clear_drafts` (10), making editors on every edge (3), keeping them through retirement (8),
detaching with an editor left (1), allowing editing regardless of reading (2), skipping the lost
check (2), not marking a failed `Allow` lost (2), taking a retired editor's place with the
configured endpoint (2) and never clearing the mark (2).

### First binding on Steam

On January 1, 2027, development `16bdfc6a` ran on Steam 1.53.93354, game Offline,
3840×2160. A disposable profile started with no character files. The local v3 server
used generator seed 140114. After native New Game the mod verified the first normal
save in game slot 0. Stats showed Unbound after `auto-stats 1` and `settings-actions 1`.
No credentials were editable.

Moving directly onto Settings and clicking immediately retired the panel once with
`ambiguous Settings gesture or focus change`. Waiting for hover before clicking worked.
Dragging off Connect and backing out sent no request. Reopening and clicking Connect
showed seed 33583080539547898152, slot Vein and zero checks to merge. All three lines
were readable but overlapped the stock Stats area. Choosing **No** disconnected once and left the
character unbound. A fresh Connect showed the same values. **Yes** produced one binding to
AP slot 1 with zero checks merged. The dialog disappeared before the success message
could be verified. Reopening Stats showed the expected Online identity. Tracker reads
for both players showed zero checks and receipts before and after both decisions.

The first save had a 106-byte unbound record. Confirmation changed the live character.
The character file still had its original hash until a normal rest at the tutorial
Mistle at 05:01:38. The stock pause-menu quit left that second hash unchanged.
The Load list showed only the test character with that timestamp. Native Load and
Continue after a full game restart each restored 128 bytes from game slot 0,
connected once as AP slot 1 and showed the same pair on Stats. Neither repeated
the binding. The tutorial restarted its movement lesson on Load. These results
cover AP identity, not persistence of tutorial progress or collected items.

With the bound character, disabling read-only Settings restored the menu's mouse
flag. In action mode a left click over a weapon behind the dimmer left the dialog
open. Dragging onto or off Reconnect caused no handshake. Choosing **No** at
Disconnect stayed online. **Yes** disconnected once. Reopening Stats showed Offline
with the same pair. Connect and Reconnect each added one handshake. The old status
remained visible alongside “Request queued” until reopening. Hot reload with the
dialog open removed it, restored stock mouse dispatch and hid the cursor. Both
reloads recovered the binding. No checks or receipts appeared through teardown.
Capture loss, other mouse buttons and an interrupted server remain untested here.

The in-game runner passed 15 of 16 suites, including performance and reload. It
exited nonzero because no boss arena was loaded. The short button samples peaked
at 1.5 µs, with too few calls for a budget verdict. The longest connection panel
step in the interval containing confirmation was **5.3 ms**. The character save
hooks step reached **5.6 ms** in the cold startup interval and **3.8 ms** after
the second reload. These exceeded 2 ms. Other intervals also had session reads
over 20 µs. The measurements do not isolate the cause within each step.

After this trial the development dialog positions the measured offer immediately
above Settings, aligned left for short text and centered for wider names. The
binding question and queued result direct the player to reopen Stats. A binding
changes the identity generation and retires the old view. Do not depend on its
last message staying visible. [The follow-up](#settings-follow-up-on-steam) checked the short slot name.

### Settings follow-up on Steam

On 2027-01-01, Steam 1.53.93354 with development build `3e2a393`, the
offer for seed 33583080539547898152, Vein and zero checks appeared above
the dialog. All three lines were visible at 3840×2160. Choosing **No** left the character
unbound. Connect offered the same room again. Yes removed the preview.
Reopening Stats showed the bound green card. The disconnect confirmation
and subsequent Connect both left the old color with the queued message
until Stats reopened, first red and then green. The read-only view showed
actions disabled. This used configured credentials. Wider names, other
resolutions and editable fields remain open.

A second run at `406d7a5` with the same development DLL measured the revised
offer on the same Steam build. Between `perf` samples bracketing Connect and
the visible three lines, the longest queue step was the connection panel at
321.7 µs over 202 ticks. The worst queue tick took 411.3 µs. Total mod tick
work peaked at 2.4 ms, once over 2 ms. With the offer held for another 169
ticks, the panel peaked at 138.8 µs and total tick work at 166.2 µs.
These are interval maxima. They do not isolate the layout call. Choosing
**No** left the character unbound.

### Configured Settings buttons

**Experimental, development only (#97, #99).** With automatic Stats enabled and the
inventory closed, `settings-actions 1` enables private buttons on Stats.

For an eligible unbound character after the first verified save, Load or Continue,
Connect submits the configured server, slot and password through `BindPrompt`.
While waiting, No cancels. A current offer shows the full seed, slot name and count
of unbound checks to merge. A Yes must still match that offer and its character.
No leaves the character unbound. Reopen Settings to submit a fresh request.
When a room lacks compatible slot data, the runtime disconnects once. The
dialog can still show the refusal and offer Connect again.
Test rejection, cancellation, retry, a changed proposal during a press and a
character change before testing Yes. Verify that no checks or rewards occur
before consent. Save normally after binding and verify the pair on cold Continue.

**Offline evidence.** The development dialog checks for a changed proposal every
six ticks while the player waits or reviews an offer. Input takes priority. The
panel measures the offer before revealing Yes and checks its fit again on input.
Loopback tests using the delivery rig and a generated-room fixture exercise the
caption callback. They cover cancellation, retry, and a replacement proposal
arriving during a press. If a lost connection hides Yes before release or during
release, discard the rest of the gesture and keep the dialog waiting. The same
words on screen can represent a new proposal and require a fresh press.
If invalidating the carrier fails before commitment, the save stays blocked and
the character stays unbound. A failed carrier write or readback after commitment
can leave the client bound. Both paths retire the matching request and disconnect
once, including when the dialog closes. The dialog then withholds Connect unless it can
verify the same unbound character. The tests simulate button events. Rendering,
glyph coverage, clipping and native input beyond the [first binding trial](#first-binding-on-steam)
remain open.

For a bound character, five buttons cover connection changes and confirmation.
The hover-gated checkbox only opens and closes Settings. The separate `settings-control 1`
mode remains read-only. The action mode supplies no editor factory, so Connect and Reconnect
use the configured server and password and the character's verified slot name.
Disconnect opens Yes and No. A successful queue request disables the choices until the
next opening. A queued request can still fail on the network. The dialog displays only
fixed status or result text. Real draft entry and the status dot remain open.

The command resolves three [Steam handlers](#native-source-for-the-adapter) off the game
thread. Pressed and Released pass the button in RCX and tail-call the multicast broadcast.
Clicked takes the button in RCX and the caller's reply storage in RDX. The original writes
the reply and returns that pointer in RAX. The observers leave all three calls intact.
A partial installation stays inert until reload. Each observer records only watched button
addresses on the game thread. An opening gets a new owner and a 16-event queue. Overflow
discards the batch and retires the view. The first click ends the drain to avoid dispatching
another event against newly revealed controls. Hiding forgets the watch, and shutdown
retires the observers before the host removes them.

At delivery the panel rechecks the mounted controls and the field menu's mouse gate.
The caption checks the attachment and character, and the policy checks status again
before submitting. A loopback test drives the caption through reconnect, duplicate click,
disconnect with No and Yes, fresh Connect after teardown and cancellation on hide, owner
change or an unreadable character. The observer tests exercise the queue separately.
The static Steam signatures each match once.
See the [Steam trial](#first-binding-on-steam) for the subset exercised.

For a disposable Steam trial, check the modal background and drag-off first, then No,
Yes and a fresh Connect. Check one reconnect per click, stock Back, lost capture, field
departure, removal and reload. Inspect the server's connection count and run the hook
budgets while armed. Leave credentials out of the evidence.

### Settings mouse gate

**Development only (#97).** The dimmed view switches the field menu's stock
mouse dispatch off while it is open, through `MenuBase.SetEnableMouseEvent` (the gate in
[Native source for the adapter](#native-source-for-the-adapter)). `cv::MenuMouseGate` keeps
the obligation as plain host state, as the [cursor](#automatic-inventory-cursor) does.

*   **Open.** On the view's show the gate reads `IsEnableMouseEvent` on the live field menu
    whose widget tree holds the panel. A menu that is already off is left alone and is
    never turned on later. Otherwise it records the menu (object, name, slot), then sets
    the flag false and reads it back. A failed readback keeps the obligation and retires
    the panel.
*   **Close.** A second Settings click, and every panel removal (Back, a selection change,
    owner loss, field exit, a failed inspection, disable, shutdown), restores the flag on the
    same menu and reads it back first. A replaced or renamed menu is forgotten unwritten. A
    busy one keeps the obligation, and the tick retries it every six ticks while no view is
    open. A later load does the same with an obligation left by an earlier one. A second
    view on another menu is refused while an obligation stands. Reopening the view on the
    held menu reads the flag again, because a restore whose readback failed may have left it
    on, and writes only if it is on. Every read or write first requires the title, panel and
    mouse declaration groups. An unresolved group keeps the obligation instead of failing
    the class check and passing for a replacement. After the setter the menu is rechecked
    before the readback.
*   **Tests.** Six cases in `tests/cv/connection_panel_test.cc`. Five run the gate against a
    fake per-menu flag: open and close, an initially disabled menu, a failed write and
    restore across a reload copy, reopening after a restore that left the flag on, and a
    replacement menu. One calls the real restore on a live fake menu with unresolved
    declarations, and requires the obligation to stay. Seven mutants each failed at least
    one case:
    *   writing without reading the original
    *   recording after the write
    *   accepting another menu
    *   dropping the obligation on a failed restore
    *   reopening the held menu without rereading the flag (the bug this fixes)
    *   rewriting on every reopen
    *   dropping the readiness check from the write path

    The owner recheck after the setter, the getter and setter themselves, and the show and
    hide wiring don't run in these tests.
*   **Not established.** Whether the setter only writes `+0x272`. Whether hover selection is
    among the gated handlers (the seven unmapped reads). What an unhandled right or middle
    click on the dimmer does past the menu: the empty reply is unhandled, so it bubbles on.
    Keyboard input and stock Back are unchanged. Back closes the inventory, and removal
    restores the flag first. A final unload that cannot reach the game thread leaves the flag
    off until the menu goes or a later load restores it, under the same `hot-reload until
    #97` exception as the cursor.

**Per-control completion without a delegate (static).** A completed `UButton` click leaves
no state of its own: in stock 4.18 the click handler only broadcasts `OnClicked` (unchecked
in this executable). `IsPressed` and the checkbox's checked state are levels. The game's
`TogglePieceBase` and `ButtonPieceBase` are menu pieces, so they dispatch through the owner
menu's Blueprint events, which the gate switches off. The SDK declares no click count or
last-click field on any of them. Observing a completion therefore still needs the
`OnClicked` invocation list, which needs an engine allocation, or a hook. Neither is done
here.

### Native source for the adapter

**Static only, Steam SDK dump 4.18.3 (`local/sdk/dump`), not checked in a disassembler.**
These are the candidates for feeding `SettingsSession` real edges, and what each lacks in
this checkout.

*   `WDT_FieldMenu_C` overrides `OnMouseLeftClickMenuPiece`, `OnMouseRightClickMenu` and the
    piece enter and leave events from `MenuBase`. Neither it nor `MenuBase` overrides UMG's
    `UserWidget.OnPreviewMouseButtonDown`, `OnMouseButtonUp` or `OnMouseCaptureLost`.
*   **Isolation (static, `llvm-objdump` of the Steam executable, 2026-12-31).** The MenuBase
    down handler (chunk at RVA `0x7148100`) first tests the menu's `+0x272`
    (`bEnableMouseEvent`). When it is clear the handler writes an empty `FReply` and returns,
    before the blocking-menu lookup (`0x14086dac0`, the routine the [routing
    addresses](#native-mouse-routing) compare against) and before the left, right and middle
    key branches and their callbacks. The piece down handler (`0x7148bc8`) tests the owning
    menu's `+0x272` at `0x147148d18` and jumps to its exit on clear, also before the blocking
    comparison at `0x7148e3c`. All ten `+0x272` and `+0x273` reads between RVA `0x7130000`
    and `0x7170000` have the same shape: test the gate first, then look up the blocking menu.
    Seven test an owner's flag (piece handlers), two test `this` and fill an empty reply
    (menu handlers), and one is the `+0x273` getter. Up needs no gate, because all four
    classes route up to the default reply. Not done: mapping each of the seven to a vtable
    slot: no data qword points at these chunks, so the tables presumably reach them through
    thunks. That leaves hover (`OnMouseEnterMenuPiece`) as the likeliest of the seven, unconfirmed.
    Clearing the flag on the field menu while modal, and restoring it like the [inventory
    cursor](#automatic-inventory-cursor), should stop stock left, right and middle dispatch
    and, if one of the seven is enter, hover selection. An unhandled right or middle click
    on the dimmer then bubbles past the menu to the viewport, and what the game does there
    is unread.
*   **Per-control button events (proposal only).** A private `UButton` with DownAndUp
    and keyboard focus disabled (SDK `ClickMethod` at `+0x370`, `IsFocusable` at `+0x372`,
    `OnClicked` at `+0x378`) might keep the left click inside the dialog. Verify the game's
    event order before using it. A click alone cannot establish which action was enabled
    at press time. Record the control and its owner, identity generation, target, status
    and closed mouse gate on `OnPressed`. Recheck them at completion and dispatch. Consume
    the press once. Invalidate it on capture loss, deactivation, a changed
    view or retirement. The Slate mouse path below releases before it clicks. Acting on
    release alone would accept cancellations. Discarding the snapshot on release would
    reject the following click.
*   **Slate mouse path (static, Steam 1.53.93354).** The `SButton.cpp` assertion strings
    and jumps from the vtable at `0x143142770` identify the handlers. With a mouse and
    `DownAndUp` (click method zero at `+0x860`), down (`0x14A6220D0`) checks enabled and
    the button global at `0x14429F738` (inferred primary), presses and requests capture.
    Press and release (vtable `+0x208` and `+0x210`) broadcast only on transitions of
    the widget's pressed bit (`+0x863`, mask 2).
    Up (`0x14A624830`) requires that bit and the same button. It calls release at
    `0x14A62499B`, then checks enabled, hover and apparent capture (`0x140F95B50`)
    before executing the click delegate at offset `+0x6F0` in the same call.
    A drag starting elsewhere cannot press this widget. Releasing outside cancels.
    Leaving and returning before release can still click once while capture holds.
    Double click routes through down again.
*   **Loss (partly inferred).** The presumed capture-loss and focus-loss slots
    (`+0x178` and `+0x18`) call release. Once that clears the bit, a later mouse up
    needs a fresh press to click. The slot names and delivery on window deactivation
    remain unverified.
*   **Binding and teardown (open).** The Steam SDK exposes no reflected function to add or
    remove a multicast button delegate. The single-cast input action helpers do not identify
    a completed click on a specific control. A weak delegate and an outer alone cannot keep a
    receiver alive. `ue::StillAt` checks a slot and object address without the weak serial.
*   **What a click must prove (#97).** One primary gesture must start and finish on
    the same enabled control for the same owner and action. Stock drags must stay paired
    and the dimmer must block background actions. The [menu scope](../docs/scope.md#connection-menus)
    does not require identifying the physical device behind a pointer event.
*   **UMG forwarding (static, Steam 1.53.93354).** `UButton::RebuildWidget`
    (`0x14D1278E0`) passes click method, touch method and focusability from offsets
    `+0x370`, `+0x371` and `+0x372` into Slate arguments at `+0x460`, `+0x464` and
    `+0x5F0`. `SButton::Construct` (`0x14A5AF120`) applies them and clears the pressed
    bit. Set and read back all three properties before mounting. The initial press method
    for keyboard activation stays at its default of zero. The weak callbacks for pressed,
    released and clicked (`0x14D292C70`, `0x14D292E40`, `0x14D292850`) each broadcast
    their corresponding UMG event. Clicked returns a handled reply. A successful mouse
    gesture therefore gives Pressed, Released, Clicked in that order.
*   **Mixed buttons (#97).** While the primary button is held, Slate leaves a secondary
    or middle down unhandled. The primary up can click while the other button is down.
    If the other up comes first and reaches this widget, the tail at `0x14A624C18` can
    request capture release on an unhandled reply. Whether Slate honors that request
    remains open. Neither handler checks the set of other held buttons.
    For private buttons accept Unreal's normal click in either order. There is no
    additional mixed-button cancellation rule. The separate raw `PointerReceiver`
    still cancels in both orders. Never route the same gesture to both paths.
    Check for actions behind the dimmer or after it closes, regardless of which buttons
    were held. Also test deactivation, loss followed by an unrelated up,
    a fresh click, touch and keyboard focus. The observers leave the delegates intact.
*   **Edges and capture.** In stock UE 4.18 source (unchecked here) `SCheckBox` takes Slate
    capture on down and releases it on up, so the up goes straight to it and never bubbles
    to the menu. A hook on the menu's widget path therefore cannot see the release. Preview
    down exists only for the down edge. Possible sources above widget routing include
    `FSlateApplication`'s mouse down, up and capture-release paths. Hits would come from the
    controls' cached geometry (already read by `settings-pointer`), and `captured` from the
    control's `HasMouseCapture` at the up.
*   **Missing seams.** `src/build` has no signatures for those `FSlateApplication`
    functions, and nothing in `ue/` declares the `FPointerEvent` fields needed (screen
    position, effecting button). Taking the edge inside widget routing would instead need a
    hook that replaces a non-void return (`FReply` through a hidden pointer), plus a way to
    build `Handled().CaptureMouse(...)` with engine shared references. `ue/hook.h`'s guarded
    hooks skip only void calls, and `RewritingNativeHook` rewrites arguments only. Window
    deactivation without a capture-loss call needs its own observer.

## Field connection requests

**Portable only (#99).** The field menu can pass its original bound snapshot to
`RequestMenuDisconnect` or `RequestMenuConnection`. Each re-reads the active character
and compares the opaque ID, seed, numeric slot and slot name. A stale panel or a busy session cannot
switch the connection. Only configured, eligible generated characters can use these
requests. The incompatible-room refusal stays in effect.

`MenuServerStatus` rechecks the numeric AP slot, name, seed and character ID on open or
refresh. It reports the library connection state. This does not authorize play or
prove the room matches. Stale snapshots show `Unavailable`.

A manual disconnect asks game-mod-libs to stop retrying and leaves the save attached.
A connection request uses the verified slot name with the new endpoint and password.
These actions do not edit the config or the character. The endpoint change lasts for
the session. A new load still uses the development config. The library handles drops
and reports connection failures asynchronously. A submitted request does not establish
that the server accepted the player.

The field menu test in `tests/ap/delivery_test.cc` uses two loopback servers. It checks
socket closure and the second handshake without reloading. A separate test sets the
configured slot to Script and verifies that the replacement server receives Vein, the
name bound to the character.
Changing the test carrier to Script makes the handshake assertion fail. Changing only
the name passed to Connect does not. The library chooses the bound name itself
(game-mod-libs archipelago/SPEC.md, "A bound save").
The [first binding trial](#first-binding-on-steam) exercised configured requests on Steam.

## Bounded Offline proof plan

**Pending authorization.** Use Steam 1.53.93354 Offline with Cloud off, disposable copies
and dummy text only. Check SHA-256 manifests of the original saves, backup, executable,
loader, deployment and config presence before staging, verify staged copies and compare
restored originals after exit. Stop on a mismatch, crash, duplicate menu, leaked action,
unexpected save or reward. Keep the last event, exit status and diagnostics without field
values. One trial per attachment, 240 s maximum, stop input at 200 s. No automatic retries.

1.  **Mouse ownership.** Record the selected inventory piece. Click Settings on the
    Archipelago strip below the map. Check that the map controls remain clear. Require
    one dialog over a dimmed inventory. Click the server field and type a dummy address.
    Click the password field and verify masking. Neither seed nor bound slot can be edited.
    Click a harmless inventory tab behind the dialog. Require no selection change,
    click-through, submitted draft or gameplay action.
2.  **Return and cleanup.** Click Back once. Clear drafts and deferred actions, remove
    the dialog once and verify that focus and selection return to the original piece.
    Click another inventory tab and require a single selection change. Close the menu
    and confirm normal gameplay with no replacement for 2 s. Independently close the
    owner during editing. Only after clean closure test title return, travel, unload
    and hot reload separately. Invalidate the draft on owner loss and verify no
    callbacks, focus or widgets survive.
3.  **New Game.** Leave a free slot beside occupied ones. Create and save normally with
    the server unavailable. Verify the new ID and unchanged occupied files. Test Cancel,
    invalid endpoint, refused slot and stale proposal. Require no binding, AP checks or
    rewards, then retry on the same unbound character. Repeat after Load and Continue.
    Confirm the current seed and slot and verify one binding to the same character.
    Reject a changed connection or proposal. Check native handling of a full save list.
4.  **Load and Continue.** Preserve all occupied cards, order and native prompts. Test Back,
    refresh, an empty list and a newer ineligible Continue target. After native load, verify
    eligibility and the actual character's binding before AP play. Test an unbound character,
    a damaged record and a config for another room. Show the verified seed and slot together
    even when disconnected. Explain ineligibility and return to selection without switching
    characters. Defer [save card labels](save.md#load-menu-labels) and identity previews
    before loading until after the MVP.
5.  **Field reconnect.** Keep the same pawn and attachment. Check status, offline play for
    a bound character, endpoint edit, wrong room, retry and manual disconnect. Verify
    library reconnect after a drop and no reconnect after deliberate disconnect. Inspect
    logs, displayed messages and saves for dummy password leakage. Network-dependent
    trials need a separately approved fixture.

## Open

*   Verify the strip and dialog with the mouse, including masking, cancellation,
    native styling, owner loss and removal on travel, title return and unload (#97).
    [Stock traversal](#stock-traversal) alone cannot prove mouse ownership.
*   No verified read-only link from a title card to a binding exists yet. Keep the
    [Load safeguards](save.md#load-menu-labels), including the ambiguous Continue index.
    Test a mixed list with an unbound mod character, a damaged-slot load and a list with
    no eligible characters. Never use `TempLoad` or a binding write to label a row.
*   Form registration, first-save proposal handoff, explicit rollback and re-sync decisions,
    and reconnect without reload remain open (#99).
