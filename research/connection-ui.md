# Archipelago connection menus

This study covers the Offline title menu and field menu on Steam 1.53.93354 (#97). The
[scope](../docs/scope.md) calls for the server, slot and password fields and a reconnect action.
The [save study](save.md) covers the binding carrier. The [boot trace](engine.md#boot-path) covers
the existing native Continue sequence.

## Title and field dispatch

**Status:** static, from the effective cooked Blueprint packages on Steam 1.53.93354. The
table names the owner and function from reflection (Blueprint classes in their corresponding
`/Game/UserInterface/Title` or `/Game/UserInterface/FieldMenu` package). Calls inside the same
ubergraph can belong to different branches.

| Surface | Evidence | Candidate insertion point |
|---|---|---|
| New Game | `WDT_TitleMenu_C` dispatches the highlighted piece through `DecideMenu`. The package calls `TitleMenuUIComponent:AssignNewSaveSlot` and `BP_TitleMenuUIComponent_C:StartAvatarCustomize`. The latter also calls `AssignNewSaveSlot`. | Open before either call can run. A hook at character creation would miss an assignment if the title branch already ran it. Live ordering is open. |
| Load Game | The title menu calls `MenuBase:OpenAnotherMenu` with `SaveDataMenu` and `WDT_SaveDataLoad_C`. The slot menu calls `RequestLoad(GetSaveInfos()[GetCurrentActualIndex()].SlotId)`. `BP_TitleMenuUIComponent_C:LoadGame` calls `/Script/Extensions.AppSaveManager:Load(self, Slot)`. | Capture the selected save's actual `SlotId` while its menu still owns input. Resume through native Load dispatch. The slot menu also calls `StartClosing`, so test intercepting before it begins dispatch. |
| Continue | `WDT_TitleMenu_C` calls `RequestContinue`. The component eventually calls `ContinueGame`, which calls `AppSaveManager:Load(self, -1)`. The stock boot probe reads `GetContinueSlotIndex` first. | Resolve the native Continue target for display and recheck its identity and eligibility on confirmation. If they differ, return to explicit Load instead of calling stock Continue. Keep the normal Continue callbacks when the native target still matches. |
| Field | `WDT_FieldMenu_C:SwitchToMainMenuByEditionMain` uses `MenuBase:OpenAnotherMenu` for Status, Inventory and Matching. `WDT_FieldMenu_C:Finish` calls `MenuBase:EndListeningInput`. | Test an AP-owned child of the field menu and return through its menu stack. Reconnect operates on the current attached save. |

`WDT_SaveDataLoad_C:DecideToDialog` also calls `TitleMenuUIComponent:RemoveSaveSlot`
with the selected `SlotId`. Identify the original action before capturing the slot. Avoid
sharing a deferred Continue or Load action with the delete path. Read the menu's save-info
list for display and let the native New Game flow choose a free slot at confirmation. If
the selection or owner changes while the form is open, discard the deferred action.

The decoded `StartAvatarCustomize` also calls `AppSaveManager:ClearSaveData` and requests
the `Title` to `AvatarCreation` transition. `RequestContinue` and `RequestLoad` request a
solid fade. `ContinueGame` and `LoadGame` check save-load success and save-data version and
request `DecidedSavedataToLoad` from `Title` to `FieldAsHost`. These calls make the
component's full dispatch the candidate resume path.

The effective cooked packages contain two literal requests for
`StartGameWithNewlySavedata`, both from `AvatarCreation` to `FieldAsHost`.
`MainGame_C:ExecuteUbergraph_MainGame` in `/Game/Maps/MainGame` makes one.
`BP_AvatarCustomizeUIComponent_C:DecideFinalConfirmation` in the corresponding Blueprint
package under `/Game/UserInterface/AvatarCustomize` makes the other. Both requests occur
after the proposed title form. The first-save lifecycle is studied in #96.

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

## Archipelago boundary

The pinned client contract supports connecting before creating a save, and an attached, bound
binding supplies the slot name and excludes different seeds. Its
`Connect(server, slot_name, password)` supports supplying a new endpoint. Code Vein's
integration consumes its configuration at initialization and calls `ConnectAttached` after
attachment and log validation. The title preflight needs a path to submit the draft and
poll a sanitized result while the cold title is still open. The ordinary game-thread queue
can drive this step: the engine ticks at the cold title, 60 times a second on the game thread
([engine.md](engine.md#game-thread-at-the-cold-title), #102). Actual binding still waits on
attachment and the library proposal. The selected save row alone cannot establish eligibility or consent.
Use the saved slot as read-only only when `SaveBinding::Bound()` is true. An attached
unbound save still needs an editable slot and the applicable binding proposal. Implementation and
connection timing belong to #99 and #96.

At game-mod-libs pin `83c54b8`, the local fake-server test
`fake_automatic_binding_recovers_from_a_precommit_failure` passed its
`connection before save` subcase (seven assertions). It observes `Connected` before
calling `LoadSave`. Four other fake-server cases passed (46 assertions): bound save seed
and slot mismatches, an answer after a room change, and save attachment while the old
connection retires. These check the library ordering on loopback. Title-screen polling
and the saved identity handoff still need game-side evidence.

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

## Open

| Scenario | Remaining live evidence |
|---|---|
| New Game | Cancel before assignment with a vacant and an occupied slot present. Confirm stock character creation only after accepting the form. Verify the occupied save hash. |
| Load and Continue | Cancel and confirm each independently. Check the same intended character loads. Test refresh while the form is open and the case where native Continue targets an ineligible newer save. |
| Field reconnect | Retain the same pawn and save attachment while demonstrating endpoint edit, locked slot and return to play. |
| Form and teardown | Test dummy server, slot and masked password, invalid endpoint and error display, keyboard and controller navigation, cancel, title return and unload/reload. Verify restored originals and releases. |

For the next isolated Offline run, begin with passive menu lifetime, focus and process
diagnostics. Observe open and close events on each candidate owner and avoid an object
array scan during input. Mount and remove an empty probe on one surface with no input
and check that the native menu and focus recover. Repeat after a return to title before
adding fields. Add one input operation per run only after mount and teardown are repeatable.
Record the last successful operation and gather the process exit status and game diagnostics
if it terminates again. Test the remaining scenarios only after resolving that failure.
