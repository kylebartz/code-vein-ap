# Native field HUD widgets

This study covers the field HUD on Steam 1.53.93354 (#90): passive Archipelago messages, a
feed of several lines, and an explicit decision. The [scope](../docs/scope.md#ui) asks for
Code Vein widgets first, then native Unreal Motion Graphics (UMG), and Dear ImGui only where
those fail. Earlier evidence reused here: the field indicator and its notices
([granting.md](granting.md)), the prompt study that saw `ShowPopupMessage` return false, and
nothing on screen, while a prompt was open
([pickup-ui.md](pickup-ui.md#the-award-and-its-notice-stay-native)), the
title label's mount and teardown ([connection-ui.md](connection-ui.md#title-screen-label)) and
the field menu's empty, single and two edit box probes ([connection-ui.md](connection-ui.md)).

## Player scenarios

| Scenario | Surface studied |
|---|---|
| A short Archipelago message appears while playing and leaves input alone. | the field indicator's popup message |
| Several recent messages stay readable together. | a composed UMG feed |
| The feed survives the field menu and native notices, and leaves at title return and unload. | the composed feed's lifetime |
| The mod asks the player for a yes or no decision. | the native Yes/No dialog |

## The field HUD's native surfaces

**Status:** static, from the effective cooked Blueprint packages and the SDK dump of Steam
1.53.93354. Reflection paths are given; the cooked calls were decoded with
`tools/story_audit_kismet.py`'s `Decoder` over every function export of the packages named.

*   **The owner.** `/Game/UserInterface/FieldIndicator/BP_FieldIndicatorUIComponent`
    (`BP_FieldIndicatorUIComponent_C`, native base `/Script/Extensions.FieldIndicatorUIComponent`)
    is the HUD's component, found with `Utility:GetHUD` and `Actor:GetComponentByClass` as the
    notices already are ([granting.md](granting.md)). Its top menu is `WDT_FieldIndicator_C`, a
    `MenuBase`, which implements `IF_FieldIndicator_C`: `NotifyItemGet`, `NotifyFieldMessage`,
    `ShowPopupMessage`, `ShowTutorialMessage`, `NotifyMissionAchieved` and others.
*   **Popup message.** `/Script/Extensions.UIHelper:ShowPopupMessage(WorldContext, Message,
    Duration, bPlaySound)` reaches the component's `ShowPopupMessage`. That function calls
    `BaseUIComponent:GetTopMenuName`, `UIManagerComponent:GetMenu` and
    `KismetSystemLibrary:IsValid` before forwarding to `WDT_FieldIndicator_C:ShowPopupMessage`,
    which calls `WDT_Message_C:SetMessageText(Message, Duration)` and plays UI sound 13 when
    asked. `WDT_Message_C` has one `T_Message` `TextBlock`, an in and out animation and a timer
    (`KickTimer`, `OnTimerFinished`); `IsShowingMessage` and `IsHiddenByOverlay` are reflected
    flags. One message shows at a time: a new `SetMessageText` replaces the text.
    `HidePopupMessage` is `ShowPopupMessage` with empty text and a duration of -1. The game's
    own callers are field triggers (`BP_FieldTriggerMessage_Mask_C`, `BP_LeverBase_C`) and
    base NPC menus. `NotifyFieldTriggerMessage` uses it with 2 s and no sound.
*   **The popup's answer** (Kismet bytecode of the Steam 1.53.93354 paks, read for #111; static,
    not exercised). The component's `ShowPopupMessage` passes on only when the menu named by its
    own `GetTopMenuName` is valid and casts to `IF_FieldIndicator_C`, and returns the widget's
    result. `WDT_FieldIndicator_C:ShowPopupMessage` calls `SetMessageText` with no condition.
    `SetMessageText`, for a duration of 0 or more, sets the text, makes the box visible
    (`SetVisibility(4)`), starts the timer and plays `MessageWindowIn` from the start; for a
    negative one it hides the message. Its `ReturnValue` is written only as false, so the popup
    answers false whether or not it showed the text: the answer can't tell a shown message from
    a refused one, and calling again restarts the window's animation.
*   **Other passive text.** `UIHelper` also has `ShowNetworkMessage(Message, InDulation)`,
    `ShowActiveUserMessage`, `ExplorationDialogShow(Speaker, Statement, Duration)` and
    `NotifyMissionAchieved(Message, Icon, GroupId)`. The last takes a `Texture2D`, which makes
    it a candidate surface for #107. None was exercised.
*   **Dialogs.** `UIHelper:OpenGeneralYesNoDialog(Caller, MenuName, Layer, LayerOffset, DispId,
    OptionTags)` opens `WDT_YesNoDialog_C`, a `DialogBase`. Every game call passes `self` as
    `Caller`, a menu name such as `GeneralYesNoDialog`, a layer of 5, 7, 8 or 12 and `DispId`
    `UnmaskAnalog`. The dialog's `SetupDefaultText` asks `DialogBase:GetDialogText` for
    `Index`, `Text`, `Yes` and `No` and hides a box whose text is empty. Its opening branches
    select `No` (`MenuBase:SetSelectedMenuPiece(No, ...)`), apart from the `ActiveUser` display,
    which selects `Yes`. The ubergraph calls `DialogBase:DecideSimpleOption` with 2 and with 3
    (`EN_Dialog_Option`: `Yes` 2, `No` 3) after comparing the selected piece's type with `Yes`
    and `No`, then `LeaveDialog` (`EndListeningInput`, `DiscardActionInput('AnyInput')`,
    `StartClosing`). The decoder lists calls, not branches, so which input reaches which
    option is left to the live run. The caller hears
    the result through `/Script/Extensions.DialogListenerInterface`: `OnGetDialogText`,
    `OnNotifyDecideSimpleOption`, `OnNotifyDecideNamedOption`, `OnNotifyCloseDialog` and
    `OnCheckDialogOpenProhibited`. `BP_FieldIndicatorUIComponent_C` implements them: its
    `OnGetDialogText` answers only `OKText` (for its `InstallInProgress` OK dialog), and
    `OnCheckDialogOpenProhibited` returns false. `OnNotifyDecideSimpleOption`,
    `OnNotifyDecideNamedOption` and `OnNotifyCloseDialog` (38 bytes each) copy their parameters
    into the ubergraph frame and call it at entry 25, 20 and 15. The ubergraph is 24 bytes
    (`4e 00 06 00 00 00 06 19 00 00 00 06 19 00 00 00 06 19 00 00 00 04 0b 53`): a computed
    jump whose entries 10, 15, 20 and 25 all reach `EX_Return`. The component is an existing
    listener whose decisions have no effect.

A decision therefore never needs a hook on `DialogBase`: the dialog reports to its caller.
The co-op mod's freeze came from hooking that decision path (scope). The open part is the
caller: a mod object has no class that implements `DialogListenerInterface`, so the dialog's
text and the reported option have to come through an existing listener or a new class.

## The live window

**Status:** verified live on Steam 1.53.93354, stock game (mod loader disabled), Offline, on a
disposable save in the prologue's first field, by a Frida probe that made every call from the
game thread (inside the engine tick) and logged the widgets' reflected events. One window,
2026-12-27; keyboard only. Times are the probe's milliseconds between logged events.

*   **Popup message.** `UIHelper:ShowPopupMessage` with custom text and a duration of 3 s showed
    it in the native `WDT_Message_C` box, with no prompt or menu open. A second, 104-character
    call 1.5 s later replaced the text while `IsShowingMessage` stayed true; the hide call
    (empty text, -1) cleared `IsShowingMessage` at once. `OnTimerFinished` still fired 3.0 s after
    the replacing call, after the hide, so a hide does not cancel the last show's timer; it
    changed nothing on screen. The replacement itself was not captured on screen, only in the
    flags.
*   **Popup over the field menu.** With the field menu open (`WDT_FieldMenu_C`), the popup showed
    above it, `OnTimerFinished` fired 3000 ms after the call, and the menu kept its focus and
    selected piece. This is the field menu, not a prompt: with a pickup prompt open,
    [pickup-ui.md](pickup-ui.md) saw nothing on screen, and #111's run saw only an empty box
    while the call was repeated every tick ([pickups.md](pickups.md#second-steam-run)). The
    popup's false answer is not a refusal (above).
*   **Popup over a pickup prompt** (#111, [notice runs](pickups.md#notice-runs)). A single call,
    on the tick after a refused release, showed its 93-character text over the reopened prompt
    for the whole 3 s timer in two runs: one under a passive probe, one at native speed with
    sampled screenshots. An earlier run showed an empty full-width box instead. The bytecode fits
    a hide after the show, but the cause is not confirmed.
*   **Composed feed.** A `UIBase` made with `WidgetBlueprintLibrary:Create`, a `VerticalBox`
    root and one `TextBlock` per line (font and colour copied from `WDT_Message_C.T_Message`),
    set `HitTestInvisible` and added with `AddToViewport` at Z-order 5, position (80, 360) and
    size (900, 240). It showed three lines in the native font. Sampled every tick, it never had
    user focus. Forward movement and the native "Rest at Mistle" prompt worked while it was
    up.
*   **Feed over the field menu.** The feed stayed drawn above the open field menu, and its
    lines overlapped the menu's first shortcut icon at that position: a placement to change, not
    a focus problem. The menu took input and closed with its own Cancel.
*   **Timed removal.** `RemoveFromParent` on the probe's timer took the feed off screen and out of
    the viewport after 20000 ms in the field and 25008 ms with the menu opened and closed in
    between; no focus at any sample.
*   **Decision.** `OpenGeneralYesNoDialog` with `BP_FieldIndicatorUIComponent_C` as caller opened
    `WDT_YesNoDialog_C` with an empty header, the stock Yes and No captions and No selected. The
    listener got `OnGetDialogText` four times about 40 ms after the call and
    `OnCheckDialogOpenProhibited` about 250 ms later. Cancel (`InpActEvt_Cancel`) closed the
    dialog with `OnNotifyCloseDialog` alone, 303 ms after the key, and no decision. Decide on No
    reported `OnNotifyDecideSimpleOption` with 3 (`No`) in the same tick as the key, then
    `OnNotifyCloseDialog` 306 ms later. Yes was never chosen on this dialog. The listener's
    empty handlers changed nothing; the empty header is the text this listener supplies (only
    `OKText`).
*   **The stock quit dialog** shows the same protocol from the game's side: its caller is
    `WDT_FieldMenu_C`, which answers `OnGetDialogText` four times with its own text and hears
    `OnNotifyDecideSimpleOption` with 2 on Yes before `OnNotifyCloseDialog`.
*   **One field indicator per session.** `WDT_FieldIndicator_C_0` was already alive at the title
    and stayed the same object into the field, through the field menu, both dialogs and the quit
    to the title. Neither `OnFinish` nor `Destruct` fired on it at either transition; quitting to
    the title only sent it `OnCloseExclusiveMenu`. There is no owner replacement to follow.
*   **The feed persists on the title.** After the stock quit to the title, the feed was still
    drawn on the "Press Any Key" screen, the Online/Offline choice and the title menu, where the
    probe stopped as designed ("Title opened with the feed mounted"). Viewport widgets added
    this way are not removed by the return to the title. The game then exited normally from the
    title's Quit Game with the feed still up.

Not tested in this window: the probe's unload (its tick-side `RemoveFromParent` with the feed
still up) never ran, because the probe stopped at the title first, and a DLL hot reload was
not attempted; [connection-ui.md](connection-ui.md#title-screen-label) verified unload and
reload only for its title label. Checkpoint travel, cutscenes, a death, acquisition dialogs
(no item was acquired, so feed and popup coexistence with them is unknown) and a controller
(no device on the test machine, as for #97) were not exercised.

## Outbound row (#107)

The target is one row on the [shared pickup page](#shared-pickup-page-90-107)
after a [confirmed local check](pickup-ui.md#outbound-notice-123).
The [Steam timing test](pickup-ui.md#confirmed-send-on-steam-2026-12-29) used the
temporary centered popup. The earlier text fixtures predate the approved design.

### Selection

**Status:** portable. `ap::SelectOutboundRow` takes the attached slot's `Lookup` result.
`tests/ap/outbound_row_test.cc` checks both games across flag masks 0 through 7,
long names, native receipts and missing details. Selection returns the item and
recipient names. The renderer puts both in the name field and may keep the
native count of one. It counts one send and says nothing about how many items
the recipient gains. A neutral game icon is sufficient until #135.

| Contents | Item | Compact label |
|---|---|---|
| Other game | Map Height | Script's Map Height |
| Another Code Vein slot | Awake MJ018 | Alice's Awake MJ018 |
| Own-world item, no scout, missing item name or missing recipient | No row | |

### Independent display probe (#90, #107)

**Historical experiment, retired.** This separate display cannot share the
game's queue. The Steam 1.53.93354 SDK and offline layout study informed the
[stock trials](#stock-renderer-trials-a-and-b), which verified the idle HUD. The game
crashed during the neutral text trial.
That historical layout anchored the right edge 2.9% in from the viewport, first row at
32.1% of its height and the next at 38.5%. The square icon cell is 3.3% of viewport
width, with the image at 86% of that size. The two text cells can grow leftward.

*   **Read the stack.** `WDT_FieldIndicator_C.WDT_NoticeGetItemPage` exposes
    `WDT_NoticeGetItemPage_C:GetVisibleItemCount` and `ItemVerticalBox`. The row class
    `WDT_NoticeGetItemParts_C` exposes `ItemIcon`, `ItemName`, `Number` and
    `PlayAnimationGetItem`. Its `SetItemInfo` takes an integer count and a `Texture2D`.
    The experiment considered a separate instance for animation. It left
    admission, slot selection and timing to an independent model.
*   **Limits.** The offline model put sends below native rows and hid them for a
    full or unreadable stack, menus and dialogs. It expired the group five seconds
    after the last send even if a busy stack hid it the entire time. This disagrees
    with [native overflow](pickup-ui.md#lifetime-and-stacking-of-the-item-notice).
*   **Source.** The approved icon and Archipelago
    [data/icon.png](https://github.com/ArchipelagoMW/Archipelago/blob/54803be064fc7e80c4628777ed0b46a9390f255f/data/icon.png)
    are byte-identical (512 × 512, SHA-256
    `55b8e964106cde2f52839e9bb5cdcceb95e427dce00a71892b116c91118e9273`).
    Checked the cached tree at that revision, including the
    [MIT license](https://github.com/ArchipelagoMW/Archipelago/blob/54803be064fc7e80c4628777ed0b46a9390f255f/LICENSE).
    No separate terms accompanied the app icon. Keep its source in `assets/README.md`
    and include the copyright and permission notice with any distribution. No asset
    is shipped here.
*   **Historical canvas study.** The SDK exposes
    `KismetRenderingLibrary:CreateRenderTarget2D`, `BeginDrawCanvasToRenderTarget`,
    `Canvas:K2_DrawTriangle` and `EndDrawCanvasToRenderTarget`.
    `CanvasUVTri` has three positions, UVs and linear colors (96 bytes total).
    An offline cost probe decoded the PNG with ImageMagick 7.1.2-37, at full size and
    with Lanczos resizing to 48 × 48, eight-bit RGBA. ImageMagick warned about a
    duplicate iCCP chunk. Group identical adjacent pixels horizontally, omit fully
    transparent runs and use two triangles per remaining run. Reconstructing the
    runs matched every alpha and every visible RGB byte in each decoded input.
    At full size this needs 12,716 triangles (1,220,736 bytes), at 48 pixels 1,912
    (183,552 bytes). This measures input size, **not** render cost or fidelity.
    A single batch would still need evidence of a white sample texture,
    linear conversion, transparent edges, blending, filtering and the result against
    the original PNG. Never rebuild it per frame or per row.
*   **Resource lifetime is unresolved.** `Image:SetBrush` accepts a `SlateBrush` with
    a reflected, protected `ResourceObject` of type `Object`. That makes a local
    brush with a render target a hypothesis only. The brush also has internal state
    (`bHasUObject`). A pointer alone proves neither Slate acceptance nor ownership
    through garbage collection. Avoid altering an existing brush or the radar
    material. Require a proven engine reference for the entire draw, pair every
    successful begin with end, release on the game thread and verify removal on a
    later tick. Reject the path on a stale resource, bad pixels or a budget overrun.
    No render-thread callback may survive unload.

#### Stock renderer trials A and B

**Verified live, Steam 1.53.93354, 2026-12-29.** Both trials used the disposable
unbound Underground Mistle save, Offline, loader disabled, no mod or AP connection.
The separate [send timing test](pickup-ui.md#confirmed-send-on-steam-2026-12-29)
used a centered popup. The earlier text fixtures used a different layout.

*   **A, inspection only.** At 3840 × 2160 and scale 2, the native queue was empty.
    All four children were collapsed. Cached row, box, name and count sizes were
    zero. The probe finished its three-tick cleanup check and detached at 45 ms.
    All 59 sampled frames retained game foreground. The local exit watcher wrapper
    returned 143 while the game was still responsive. That gives no game exit code.
    Testing stopped. The operator quit through the menus with Offline selected at
    both titles. HP, equipment and save hashes matched the baseline.
*   **B, inspection.** Explorer owned the foreground at the visible autosave prompt.
    One Enter there restored game focus. The same PID and start time were verified
    through preflight. All 60 inspection samples retained game foreground. The
    indicator was visible, 1920 × 1080 local units covering the full 3840 × 2160
    viewport. Inspection again found four collapsed rows and an empty queue,
    then detached cleanly at 45 ms. The proposed short row from (2765, 693) to
    (3729, 820) and wider trial starting at x = 2066 fit below the minimap in
    this scene. These are planned pixel bounds. Hidden geometry cannot establish
    native row alignment or clearance during a receipt.
*   **B, neutral text trial failed.** The last probe event was preflight at 27 ms.
    The tool then reported process termination. There was no mount, cleanup, end
    or detach record. No row was visible in the 30 game-owned samples. Explorer
    owned the remaining 50. The command returned zero, but no game exit status was
    captured. Windows Application Error event 1000 matched the game's PID and
    start time and reported exception `0xc0000005`, module unknown. The local
    dump recorded an execute access violation outside the listed modules.
    Neither source identifies the last call. The game was gone before the final
    Quit watcher or second title. Testing stopped without restarting. The icon
    and width phases never ran.
*   **Restoration.** Both trials left the disposable save files unchanged. After
    confirming process absence, each restoration verified the original 384-entry
    save tree and backup, deployment and loader. Two independent reads matched
    all 412 original manifest entries under lock. Cloud remained off.

**Verified offline in B's frozen probe.** The generator indexed reflected functions
by name alone. `Image:SetColorAndOpacity` replaced `TextBlock:SetColorAndOpacity`.
The label code therefore selected an image function for a text block. The Steam
SDK declares a 16-byte `FLinearColor` for the image and a 40-byte `FSlateColor` for
the text block. The preflight checked the surviving function's owner and shape
without checking each receiver against that owner. This is a definite probe defect.
There is no trace proving the trial reached that call or that it caused the fault.

**Decision.** Do not reuse this probe. Reflected calls need distinct owners, compatible
receivers and the correct parameter types. Raw copies of font and text parameters
do not establish ownership of their shared data. Object identity checks alone do
not keep a widget alive. The trial established no safe mount or teardown, focus
behavior, contrast, icon fidelity, Slate resource lifetime or collision behavior
for this design. No display code or icon from these trials ships in the mod.

### Shared pickup page (#90, #107)

**Offline after B.** The corrected local study keys each method by declaring class and
name and checks the color parameter type and size independently. The shared Frida helper
checks the receiver's class chain against the function's actual owner before dispatch.
A simulated call through the old helper accepted the image method on a text block. The
new helper rejects both cross-calls and accepts inherited widget methods. This guard
cannot establish object lifetime or validate a caller's parameter buffer. The frozen
trial remains retired. No corrected widget ran in Steam.

**Target.** Use the game's [pickup page](pickup-ui.md#lifetime-and-stacking-of-the-item-notice)
for real gains and confirmed sends. The independent display experiment above is historical.
A second stack would assign its own slots and expiry and could disagree with the game
when rows arrive together.

#### What the page accepts

**Static, Steam 1.53.93354.** Mount the stock paks in `story_audit_pak.pak_order`,
taking the last entry for each path. Under `CodeVein/Content/UserInterface/FieldIndicator/`,
read the effective `.uasset` and `.uexp` with `story_audit_kismet.Package`. Decode the
function exports with `Decoder`, keeping the branches, assignments and receivers as
well as calls. Compare the export owners and tagged defaults with the Dumper-7
classes, parameters and `STR_ItemGetNotifyEntry`. The following paths are in those
packages. No new in-game test ran.

1.  `WDT_FieldIndicator_C:NotifyItemGet` calls `IF_ItemIndicator_C:DisplayItemGet`
    on its `WDT_NoticeGetItemPage`. The page class default object stores
    `MaxDisplayNumber = 4`. Neither embedded page export in the field indicator
    serializes a different value. A live override remains possible.
    `BuildItemWidgets` creates that many collapsed `WDT_NoticeGetItemParts_C`
    children of `ItemVerticalBox`.
2.  When full, `WDT_NoticeGetItemPage_C:DisplayItemGet` appends a
    `STR_ItemGetNotifyEntry` to `NotifyItemQueue` and returns true before resolving
    anything. Its four fields are an `ArticleObject` (`UObject` reference),
    `ArticleCount`, `DegenerationType` and `Grind`. No label or texture is stored.
    This branch skips the timer reset. At overflow drain, `DisplayQueuedItem` reads
    from the tail, calls `DisplayItemGet` again and removes the entry without
    checking its result.
3.  With space, the page signals the UI manager on an empty stack, starts showing
    and rearms its one-shot timer. It calls `AddSingleItem` and sets its own result
    true without testing the returned result. The cast chain accepts
    `ItemArticleBase`, `WeaponArticleBase`, `JinkakuArticleBase` or
    `KetsugiArticleBase`. Only a successful branch reaches the common row path.
    **True cannot prove that a send painted.** An arbitrary object could consume
    overflow work, affect the timer and disappear without showing a row.
4.  `AddVisibleItem` uses the visible count as the next child index. The page calls
    `PlayAnimationGetItem` before `SetItemInfo`. The latter writes `ItemName`,
    builds a brush around a `Texture2D` with the existing brush's size and tint,
    formats `Count` as `x {0}` into `Number` and shows or collapses the secondary
    image according to `SubTexture`. `HideAllItem` collapses the children. It
    neither destroys them nor clears their labels and brushes.

The row's cooked `HorizontalIconName` has a 48 × 48 icon box, a name box with
width override about 266.87 and a down-only scale box, then the right-aligned
`Number` directly in the third slot. The name's scaling gives no assurance that
`Bartholomew_1234's Hookshot` fits. Measure the complete pair together through the
animation, including long UTF-8 names, at supported scales. Preserve the right
edge and row height. An AP-specific layout can grow left within verified clear
space. Clipping, truncation, illegible scaling or overlap fails the design.

#### Reusing a stock article loses the recipient

**Steam 1.53.93354, offline test (#107).** In the page above, follow
`DisplayQueuedItem` from the array read at disk byte 364 through the call
at 399 and removal at 454. Grind reaches `AddSingleItem`, but the Item branch
calls `SetItemInfo` at byte 278 with only name, icon, count and secondary
texture. This is a Blueprint event. Its first instruction calls
`ItemName.SetText`. Neither call exposes a unique send identity.

Replay the [8 and 12 admissions](pickup-ui.md#mixed-page-regression) with
four visible gains, then use the same Chemical Light article
and count one throughout the overflow. Designate
two different overflow occurrences as sends to Alice and Bob. Moving those
two labels among the four or eight queued positions gives 12 or 56 required
outputs with identical stock queue snapshots and row arguments. Two drains
can also reuse the same positions. A control supplying the original admission
indices of both sends could distinguish all assignments. That information
was supplied by the fixture. A hook at the final text setter alone cannot
recover it. No stock label was modified.

#### Queue indices can change owners

**Static, Steam 1.53.93354 (#107).** Reward, inventory, shortcut and palette
paths inspected here read existing articles. In one snapshot all 1,160 objects
across six article classes were defaults or had `DA_` paths. This does not
exclude temporary instances elsewhere.

The page stores the append index in a local at disk byte 211 and never reads it.
The drain walks backwards and removes the saved index after synchronous display,
even if display fails. None of the 16 page functions exposed an event identifying
that occurrence. After a drain, an identical gain can occupy the send's old index
at the same queue depth. Removing by snapshot could delete the gain.

Native array removal preserves survivor order but can move storage. The wildcard
Remove thunk at Steam RVA `1091A370` needs a property descriptor. The inspected
out-parameter path without bytecode supplies the address alone and takes the
error branch at `1091A457`. The SDK integer array signature therefore supplies
no verified erase operation for this queue. The offline audit rejected changes
to append index use, removal index, branching on the display result and an extra
queue clear. No game call or removal was attempted.

#### How the HUD binds the pickup page

**Static, Steam 1.53.93354.** The [package read](#what-the-page-accepts) above
selected the last version of each header and export file across ten stock archives.
The main HUD, component, indicator and row came from the chunk 0 patch. The page
came from base chunk 0. An ASCII name search across 81,277 effective asset headers
and 797 map headers found 18 matches for the HUD, component, indicator, pickup
page, row and Ketsugi control names. Checking class imports and superclasses in
those packages found no derived indicator, pickup page or pickup row. This search
can miss references in native code, other data and names constructed at run time.

*   **HUD.** Under `/Game/Modes`, the `BP_AppGameMode_C` default sets `HUDClass`
    to `BP_AppHUD_C`. The HUD defaults reference `BP_FieldIndicatorUIComponent_C`
    in `UIsPlayer[1]` and `UIsTitleState[2]` (zero-based). The component is absent
    from `UIsFieldState` and the main HUD's construction script. The Dev,
    Dev_Tutorial and TestPlay game modes override the HUD class with
    `BP_AppHUD_Dev_C`. That subclass adds a construction-script component whose
    template has no tagged overrides. Its HUD default overrides only
    `UIsAnytimeState`. The dev node cannot establish when the main HUD attaches
    the component.
*   **Whole menu.** The component default sets the native
    `FieldIndicatorUIComponent.FieldIndicatorClass` to `WDT_FieldIndicator_C`.
    The SDK declares this field as a protected, Blueprint-read-only
    `TSubclassOf<UMenuBase>`.
    The component's `ReceiveBeginPlay` graph returns without opening a menu.
    How native code consumes that default and whether another class could be
    selected remain unverified. `NotifyItemGet` looks up the existing top menu by
    name and forwards through `IF_FieldIndicator_C`.
*   **Page.** Follow the indicator's generated class `WidgetTree` and its
    `TemplateAsset` (`WidgetArchetype`). In both trees the root scale box leads
    through a size box and `CanvasPanel_2.CanvasPanelSlot_11` to a collapsed
    `WDT_NoticeGetItemPage_C` with the same class default as template. The
    archetype already contains the nested page tree and animation references.
    Its `WDT_NoticeGetItemPage` member points to that embedded child. The SDK
    and the cooked object property agree on the concrete page type.
    `NotifyItemGet` reads that member before casting to `IF_ItemIndicator_C`.
    The interface dispatch therefore supplies no choice of child class.
*   **Rows.** The two standalone page trees and the embedded archetype tree
    reach a native `VerticalBox` named `ItemVerticalBox` through `Border_NoticeCtrl`.
    None serializes child slots. `Construct` enters the graph that calls
    `BuildItemWidgets`. Its `WidgetBlueprintLibrary.Create` takes a literal
    `WDT_NoticeGetItemParts_C` class. `AddVisibleItem` casts the selected child
    to that same type. The archived SDK object dump shows the component under
    the main HUD, the page under the transient indicator, four slots under its
    box and four part instances under the game instance. Outer paths alone
    establish neither slot contents nor which tree the engine used.

**Negative control.** The neighboring `NotifyKetsugiMastered` path also has a
page with `BuildItemWidgets`. Following the member operand and archetype value
instead leads through `CanvasPanelSlot_2` to `WDT_NoticeGetKetsugiPage_C` and
its literal `WDT_NoticeGetKetsugiParts_C` class. The pickup class-pair check
rejected that pair and each pair with only one class swapped.

**Candidate dispatch.** The page's `DisplayQueuedItem` calls `DisplayItemGet`
by name. The visible branch calls `AddSingleItem` by name on both immediate
and drained entries. Both calls use opcode `0x1B` with the corresponding
`FName`, and the SDK lists both callees as `BlueprintEvent`. A derived page
would have to receive both paths through the same override. Neither the opcode
nor the SDK flags prove override support or a way to bind that page. Even a
working `AddSingleItem` override runs after the timer starts and cannot make
the caller check its result or prevent unconditional overflow removal.

#### What offline widget checks establish

**Parsing (Steam 1.53.93354, #90, #107, #123, #127).** With `GAME_CodeVein`,
CUE4Parse read nine selected `UFunction` bodies across the pickup page, row
and Ketsugi page. The scripts matched the separate package reader's slices
and ended at their declared disk and VM lengths. Each function belonged to
the expected generated class and its child fields pointed back to it.
Both `BuildItemWidgets` functions had eight fields, 266 serialized script
bytes and a VM length of 418. To distinguish them, check the indicator
member's qualified class against its embedded child and the builder's
owner. Compare the local row and result types with the `Create` target.

**Ownership.** An isolated original page-to-row call decoded with two text
inputs, a `Texture2D` and an output flag. Independent checks rejected eight
script mutations and eleven changes to owners, types, parameters or operands.
Even moving both the receiver type and method to the same sibling failed
the expected class check. These checks used class symbols without class
bodies. They establish neither engine linking nor inherited dispatch.
The inspected provider's `SavePackage` extracts existing bytes. No matching
[cooker or complete writer](#pickup-texture-inputs) was found.

**Traversal.** The existing `FindWidget` template ran with offline panel
accessors backed by serialized slot links and SDK ancestry. It found the
page from the indicator root. A panel search stops at a nested `UserWidget`,
so finding `ItemVerticalBox` required restarting at the page's own root.
The other four successes (`ItemName`, `Number`, `ItemIcon`, `Image_alterate`)
started separately at the row archetype. Searches rejected a sibling page,
a wrong tree, a single pass to the box and an image sought as text.
The offline checks supplied exact class identities. The field `GetMenu` key
and the live link from each slot to its row remain unverified.

**Limits.** Before pursuing a separately authored class, show how both
indicator trees could select the page and its factory could create compatible
rows without rewriting stock packages. Then demonstrate loading the original
class, defaults, tree, functions and texture on this build. For an existing
instance, require a typed operation that owns admission and rebinding on
both immediate display and overflow drain without changing shared definitions.
No such operation surfaced in the inspected bindings. `SetText` alone can
overwrite a real gain's label while leaving its icon and count in place.
The next native bind can replace the text, and clearing a reused row can
erase a later pickup. Both routes must preserve the
[recorded pickup order](pickup-ui.md#mixed-page-regression).

#### Native expiry after submission

Check the attachment, confirmation and both names before submission. Discard
work still in the mod on detach. After submission leave the row and overflow
entirely to the game. A confirmed send may still appear after a disconnect,
character switch or hot reload if the game keeps that page. If the game
destroys it, let the notice go. Never resubmit to compensate.

**Offline, Steam 1.53.93354, #90, #107, #123.** A bounded branch walk of the
[retained page trace](#what-the-page-accepts) resolved jump targets against
expression boundaries and followed the execution stack with supplied predicates.
`HideIndication` enters the page graph at VM offset 339 and jumps to 10.
It collapses all rows, then drains a nonempty queue or requests `StartHiding`.
The drain counts up to a literal four, reads from the tail and removes each
entry after re-entry even if binding failed. `OnHide` (185) reports the end of
the exclusive effect. Neither branch of `OnAnimationFinished` (282) drains.
These are graph paths. Callback delivery and what a player sees remain open.

Removing a middle row would leave a hole. The next gain uses the visible count
as its index and could overwrite another gain. Compacting the page would let a
later pickup display early and reset the timer. Leave the game's rows, queue
indices and timer untouched. No attachment bookkeeping is needed inside the page.

#### Smallest design and gates

**Prologue experiment (#107, #123).** Test the stock item branch first, without
a pak. For each confirmed send, construct one temporary `ItemArticleBase` compatible
with a harmless consumable. Give it a neutral stock icon and its own complete
name, such as `Alice's Hookshot`. Pass a count of one. The game's `×1`
can stay permanently. Only the icon changes after the MVP (#135).

Before admission, prove that the game reads the name from the instance both now
and at overflow drain. A shared lookup that replaces the name would block this
approach. Require engine-owned construction and references. Never shallow-copy
an object, edit a template, grant an item or change inventory, storage or saves.

Fill the four visible slots, then queue two sends with different recipients and
two gains. Check the recorded [eight-item order](pickup-ui.md#mixed-page-regression)
through garbage collection and row reuse. Record each submission independently
of its icon and count for the test. Verify full names and natural expiry on a
surviving page after detach. Construction, lifetime and live fit remain unproven.

##### Temporary item evidence

**Steam 1.53.93354, offline only.** Follow the native thunks from the SDK and
decode the [page functions](#what-the-page-accepts) from the effective packages.
The Item branch of `AddSingleItem` asks for the icon and `GetArticleName(null)`.
The ordinary `ItemArticleBase` constructor (RVA `0x85a5d80`) installs the interface
table at `0x2e9dd88`. The name getter at `0x630b7a0` copies the instance text
directly. The context test belongs to a different getter at `0x630b9b0`.
Both paths read the instance icon. Neither looked the name up by article ID.

The shipped `UIHelper.DebugCreateItemList` thunk at `0x908a6a0` leads to a loop
that constructs a new object for each supplied item context. Context assignment
at `0x62df4a0` copies the icon and handles references to all three texts. The
loop showed no explicit grant or storage operation. Its name and presence in
the executable do not establish safe construction or cleanup.

Seven local checks passed against the executable and decoded script paths.
In the overflow example, fill four rows with gains, then submit Hookshot for
Alice, Regen Inducer ×7 and Boomerang for Bob. Supply expiry. The row calls
showed Bob's send ×1, the gain ×7 and Alice's send ×1 in that order. Another
expiry requested hide and the next gain reused slot zero. Sharing the two
send objects, dropping an entry, draining oldest first or forcing every count
to one broke the comparison. A Chemical Light fixture shared the test icon
without sharing a label. The icon choice is provisional. External calls and
expiry used supplied values. No game code ran.

To check the handoff, follow the Steam thunks through the first caller-visible
store. Start at `/Script/Extensions.UIHelper:DebugCreateItemList` and
`/Script/Engine.GameplayStatics:SpawnObject`. The helper assigns the context
at RVA `0x72fb951` and can grow a private
array before publishing the result. Protecting the caller's empty array cannot
cover that work. The shorter `GameplayStatics.SpawnObject` path uses the same
builder. On the successful return, twelve instructions restore registers, unwind
two frames and store the result at `0x106c4ee1`. Inserting a call at any of the
twelve positions broke the static comparison. The successful return has no
ordinary synchronous call that could start collection on the same thread.
Earlier, the fresh allocation path can notify object-array listeners after
index assignment and before the class constructor (virtual call at RVA
`0x9f6d3d0`). We did not establish which listeners run or observe any nested
collection.

`ItemArticleBase` accepts an Object outer. That permits a GameInstance by type,
but supplies no demonstrated reference from it to the article. The guard examined skips
locking on the game thread. Neither the full nor the try path established an
exclusive game-thread guarantee in the code examined.
The standalone native collector examined traces replication records. Its append
path checks `CPF_Net`. Both single-slot collectors examined were embedded in
other owners. No independently scoped article owner was identified.

In an offline weak-reference model, forcing collection immediately before the
first traced store lost the item. Forcing it just after that store retained it.
This identifies where protection must begin if collection is possible. It does
not establish when Steam can collect or whether the factory is safe.

##### Direct item assignment

**Steam 1.53.93354, static evidence and fake operations only (#107).**
A shorter path after successful construction would change just the display
name and icon on a fresh private article. Resolve
`/Script/Extensions.ItemArticleBase:ArticleContext` and check the nested
`ItemContext` owner, `Name` text property and `Icon` object property targeting
Texture2D. Keep every other constructor default. Never change a shared item.

Follow the text property implementation from the Steam property table.
Initialization and destruction use virtual offsets `+0x2d8` and `+0x2d0`.
The non-POD copy path goes from `+0x2a8` to `+0x298`, reaching the same text
assignment as `DebugCreateItemList`. Compare the object property setter at
`+0x328` with the call from `SetObjectPropertyByName`. A private fixture used
the client's typed struct lookup and a single parameter block for the
borrowed string and owned `Conv_StringToText` result. Fake value operations
destroyed the temporary once even on failure. The six cases passed. Replacing
the owner with a sibling, accepting the wrong texture property, allowing
address wrap, using a retired owner or omitting cleanup each broke a test.
No article was submitted. The native calling conventions remain untested.

The development preview now checks this path on the unmodified stock item.
Compare the Steam 1.53.93354 SDK `Extensions_classes.hpp` and
`Extensions_structs.hpp` with reflection. The 248-byte item holds the
144-byte context at byte 104. Its text starts at zero and its icon at 48.
Require the exact field owners and struct identity, a single context and
text without the plain-data or no-destructor flags. In `CoreUObject_classes.hpp`,
`UObjectPropertyBase.PropertyClass` follows the 112-byte property header.
Require Texture2D there. Check that the live icon returned by `GetIcon`
equals the one read through the nested field. This reads neither the
contents of the text nor its reference count. The fake creation path checks
both the source and the initialized article before submission.

After the first Steam check below, the development declarations moved
layout validation to resolution. `DirectField` checks the reflected bounds,
alignment, direct owner and separation from siblings. Object and struct
targets must match their resolved types. The Steam positions above are
fixture inputs only. Moving the fake icon by eight bytes still works.
Overlapping the name or moving the icon past the context refuses the group.
The stock source and the new article still have to agree with their getters.

**Read-only Steam check, 2026-12-30.** On 1.53.93354 development build
`9057a37`, use a disposable Offline character at the Underground Entrance
Mistle without AP configuration. Run `preview-pickup 1` with the menu
closed. After expiry, run `task game-test` once and check the field again
before `preview-pickup 2`. Both loads resolved 31 groups without errors.
Both commands passed the context checks and matched the live texture to
`GetIcon`. The native rows showed Chemical Light ×1 and ×2 respectively.
Both expired. The reload sample was clear, and all four inventory readings
showed zero carried and zero stored. No new article was created or renamed.

The suite passed 16/16. First ticks took 39.6 ms cold and 30.5 ms on reload.
Before the first preview, 73 settled ticks averaged 25.7 µs (worst 375.1 µs).
The 720 ticks including the preview averaged 19.9 µs (worst 1.4 ms). After
reload the 494 baseline ticks averaged 17.9 µs (worst 335.9 µs), then 648
ticks including the second preview averaged 19.2 µs (worst 472.1 µs).
These intervals include inventory reads and had no queue carryover. The
suite itself had 25 ticks with carryover, a 214.8 ms worst queue tick and
a 3.9 ms longest step in character save hooks.

**Repeat after moving field validation to startup.** On Steam 1.53.93354
at `57e399b`, all 31 declaration groups resolved without errors on both
loads. The same Offline trial showed Chemical Light ×1 before reload and
×2 afterwards. Both rows expired. Carried and stored counts stayed at zero
in all four readings. This exercised the shipped layout. Only the offline
fixtures moved fields. Both audits matched the original 384 Saved entries
and deployment after normal exit and restoration.

The suite passed 16/16. First ticks took 38.0 ms cold and 34.2 ms on reload.
Before the first preview, 73 ticks averaged 26.8 µs (worst 348.7 µs).
The 484 ticks including the preview averaged 20.1 µs (worst 849.8 µs).
After reload, 415 baseline ticks averaged 20.3 µs (worst 448.7 µs), then
509 ticks including the second preview averaged 21.5 µs (worst 827.3 µs).
These intervals included inventory reads and had no queue carryover. The
suite had 25 ticks with carryover, a 214.2 ms worst queue tick and a
4.7 ms longest step in character save hooks.

**Protection during creation remains unresolved.** Find the ASCII diagnostic
`PersistentFrameReferenceCollectorArchive == nullptr`. From its reference at
RVA `0x9f75fd8` follow the table load at +0x4b and the jump at slot +0x28 to
the visitor at `0x9f638e0`. Its slot read at +15 matches
`48 8B 02 48 89 D7 48 89 CB 48 85 C0 74 6D 8B 40 08 C1 E8 18 A8 01 75 49`.
The branch at signature offset 12 skips null before testing
`StrongRefOnFrame`. A populated slot can reach the collector. This does
not register the caller's return buffer.

Find the initial mark pass by
`F7 C1 00 00 00 0E 75 17 45 85 ED 0F 84 F8 01 00 00 48 8B 45 D7`.
The branch at offset 11 (RVA `0x9c0260e`) tests for a zero keep mask.
For an ordinary unclustered object without root or internal keep flags it
skips the public flag test. Later traversal can still find the object.
Fresh index flags are cleared before creation listeners and computed flags
applied afterward. No collection during construction was observed. None of
these paths establishes protection through the first reachable store.

The list factory would also require scoped initialization and destruction
of the context, texts and input and output arrays even on failure. The page queue has
a reflected object reference. Verify reachability through handoff and overflow,
then let the engine reclaim the object when it drops its last reference.
Rows can retain text and textures after the article is gone. Those resources
must also outlive the mod. Verify [natural expiry](#native-expiry-after-submission)
and full label fit.

##### Checking construction alone

**Development command, Steam 1.53.93354 (#107).** `check-display-item`
uses the grant readiness checks and reads the current game instance. It calls
`GameplayStatics.SpawnObject` once with the item class and that instance as
outer. On return it checks the instance again and requires a live, non-template
object of the exact class with the expected outer. It drops the reference
without calling a getter, assigning text, submitting a notice or granting
anything. The outer alone provides no lifetime guarantee.

Run the two `test_cv --test-case='display item construction*'` cases.
An inert implementation missed the spawn. Omitting the initial outer check
allowed three invalid calls. The fake rejects an asset from another outer,
a subclass, a template and a null result. It counts icon and indicator calls.

**Observed on Steam, 2026-12-30.** The strict development DLL from
`59e9435` matched the test-only follow-up `648ce71` byte for byte
(SHA-256 `a31cca9b8e13975df260183af32a1700a95df1e0858602170b057b87125b908c`).
Use a disposable Offline character without Archipelago configuration.
At the Underground Entrance Mistle, wait for two stable position and quiet
session readings. With all menus closed, run `task host -- check-display-item`
once. Compare the readings below, run `task game-test` once, then repeat
the check only after a clean reload and fresh readiness checks.

Both commands returned `display item construction checked`. The host log
showed 31 declaration groups and zero errors in generations 0 and 1 of
the same process. All 16 suites passed, including performance and reload.
First ticks took 41.0 and 31.4 ms. The suite's worst frame was 223.2 ms,
its worst queue tick 218.6 ms and its longest job step 3.7 ms (character
save hooks). Work carried over on 25 ticks during the suite.

| Generation | Worst frame before / during check interval | Worst tick work before / during |
|---|---|---|
| 0 | 16.7 / 16.7 ms | 574.8 / 341.7 µs |
| 1 | 16.8 / 16.8 ms | 401.4 / 419.2 µs |

These are consecutive `perf` windows including diagnostic reads. They
cannot isolate the duration of the synchronous factory call. Neither
check interval had a tick over 2 ms or queue work carried over.

*   `player` reported zero grants and deaths. `inventory` for Chemical Light
    stayed at zero carried and zero stored. The sampled HUD showed 845 HP,
    the Mistle prompt and no pickup row. Position and session were unchanged.
*   `flags` held at 186 writes around the first check and 2,000 around the
    second. The suite rewrote unchanged values. Neither check interval
    recorded a progress setter, gain, Save or SaveASync call. The two save
    files, Steam metadata and unbound checks file had identical hashes
    across all four readings. Opening the exit menu later showed the stock
    voiced phrase notice and logged CountedVoiceNum changing from 0 to 15.
*   Normal exit returned zero. Two independent audits matched the original
    saves, deployment, logs and crash files after restoration.

This confirms the returned class and outer in these two calls. No collection
was forced. Protection across another engine call, live label assignment,
handoff to the page and delayed display remain unverified.

##### Label assignment check

**Development command, Steam 1.53.93354 (#107).** `check-pickup-label` checks the
stock Chemical Light icon against GetIcon. It now converts “Alice's Hookshot”
before creating the temporary item, then checks the source, texture, fresh class
and outer again. Only the private item receives the name and icon. The command
reads back the two text pointers, flags and texture address. It skips trailing
text padding. No further ProcessEvent runs on the private item, and the command
does not grant it or submit it to the pickup page.

The Steam SDK and executable give these byte offsets and RVAs. The development
resolver scans for each body before installing the finder, outside the game
tick. Each match must be unique and agree with the entry after following
its jump stub. The signatures cover the property loops, copy branch and
text assignment stride. The four-byte object store and return need the
following twelve bytes of breakpoint padding for identification. The
command rechecks the reflected table, entries and jump targets on use.
It calls through the checked entries. A different build or target fails closed.

| Property table RVA | Offset | Entry RVA | Operation |
|---|---|---|---|
| UTextProperty 0x3108cf0 | 0x2d8 | 0xec4750 | Initialize via 0x9f8d830 |
| UTextProperty 0x3108cf0 | 0x2d0 | 0xeb7890 | Destroy via 0x9f771e0 |
| UTextProperty 0x3108cf0 | 0x2a8 | 0xe96960 | Copy one value |
| UTextProperty 0x3108cf0 | 0x298 | 0xeb5d70 | Nontrivial copy via 0x9f74650 |
| UObjectProperty 0x30e26c0 | 0x328 | 0xea10b0 | Assign object pointer |

On Win64 RCX holds the property, RDX the destination. Copy takes its source
address in R8 and passes a count of one in R9 to the nontrivial operation.
The icon setter takes the texture itself in R8. The lifetime operations use
ArrayDim and ElementSize. The Steam KismetTextLibrary `Conv_StringToText`
frame has a borrowed 16-byte string at zero and one owned 24-byte text at
16. The caller initializes that return before the thunk exchanges references
and destroys it once on exit, including failure after conversion. The item's
own initialized text receives a reference through the native copy operation.

The fake engine checks operation order, unchanged stock bytes, absence of
submission and cleanup on stale or failed results. Four cases passed 332
assertions. Removing the nontrivial return guard admitted a trivial return
in the negative control. Reversing name and icon assignment still passed,
while omitting cleanup failed. Offline verification of the live build passed, including
all 28 Steam signatures, 142 tool tests and both six-suite sanitizer runs.
The release stage matched the packaged DLL and lacked the command, its
help text and success reply.

**Live, Steam 1.53.93354, 2026-12-30 (local game time).** Development build
`c576f08`, DLL SHA-256
`e21ce053bfdbd6c873181e97e99753b46a30f340d21c9838a1da4b2c9527a2ac`.
Use a disposable character, no config, Cloud disabled and Offline selected.
At the Underground Entrance Mistle, with the field quiet and menus closed,
run `task host -- check-pickup-label` once, then `task game-test` once.
After a successful reload, verify the same conditions and run the label
command once more. Compare player, session, position, inventory, flags,
save hashes, HUD and performance readings around each command.

Both commands returned `display item label and texture checked`. The host
log showed the five expected signature targets in both generations, 31
declaration groups with zero errors and the same process through reload.
Chemical Light stayed at zero carried and zero stored, with zero observed
item grants and no save calls in either command interval. HP stayed 845/845.
The four save and check file hashes matched throughout the field samples.
The journal recorded no additional writes across either check. The suite
itself recorded 2,000 same-value writes. The later voiced phrase on opening
the quit menu followed both checks. No pickup row appeared in the field
captures. Normal exit returned zero and two independent audits matched all
384 original Saved entries, deployment, logs and prior crash files.

First ticks took 40.5 and 30.4 ms. Each baseline ends at the last perf
reading before the check. All four intervals had zero carry. The intervals
include diagnostic reads and differ in length, so they do not isolate
command cost.

| Load | Interval | Ticks | Worst frame | Mean tick work | Worst tick work |
|---|---|---|---|---|---|
| Cold | Quiet baseline | 213 | 16.7 ms | 23.8 µs | 725.4 µs |
| Cold | Includes label check | 1,149 | 16.7 ms | 20.3 µs | 1.3 ms |
| Reload | Quiet baseline | 360 | 16.7 ms | 19.3 µs | 348.8 µs |
| Reload | Includes label check | 866 | 16.7 ms | 20.9 µs | 1.3 ms |

The reload suite passed 16/16. During the suite the worst frame took
220.3 ms and the worst queue tick took 215.6 ms, with 25 ticks carrying
work and a longest step of 4.0 ms for character save hooks.

This checks assignment and return through cleanup. Live reference counts,
collection, native queue submission, rendered labels and delayed use remain
unverified. The next isolated test should submit one private item to the
stock page, confirm the exact label and count, observe expiry and repeat
the same no-grant comparisons.

##### Recipient-first previews

**Development only (#107, #123).** Use the
[quiet Offline setup](#single-label-preview) for each command. Run
`task host -- preview-send "Progressive Hookshot" "Alice Smith"` to show
`Alice Smith's Progressive Hookshot`. The host client replaces spaces
inside names with ASCII US, a reserved control byte. Both names then fit
the 1,024-byte line in game-mod-libs hot-reload host Serve. Each argument is limited
to 256 UTF-8 bytes for this diagnostic. This is not a native row limit.

Use `preview-lengths` for eight one-count sends. The inputs include
sixteen narrow i's and sixteen wide W's, a Unicode alias and a 62-character
label. Compare font size, glyphs and clipping on both pages. The cooked
width of 266.87 units gives roughly 534 pixels at 2×. In the Steam Latin
UI General Bold face, relative advances calibrated to about 440 pixels
for the old sample predict about 282 for `Alice's Hookshot` and 489 for
`Alice's Progressive Hookshot`. These estimates exclude fallback fonts,
hinting and animation. Never cut the names at a fixed character count.

Use `preview-burst 8` or `preview-burst 12` for alternating Chemical Light
counts (one through four or six) and sample sends. Positions two and eight
both send Hookshot to Alice. Compare all rows with the
[recorded page order](pickup-ui.md#mixed-page-regression). The stock
rows exercise display without grants. The command waits for each handoff
and stops at the first error. Earlier rows stay with the game. No retry.

The [Dark Souls III randomizer](https://github.com/nex3/SoulsRandomizers/blob/c084ece335158847dfdaa16beb6e433fb9f55c85/RandomizerCommon/ArchipelagoForm.cs#L564-L583)
uses a possessive and shortens aliases under pressure. We use the possessive
but keep both names intact. The older Steam runs below used the longer
item-first wording.

**Steam 1.53.93354, 2026-12-30 (Babylon local time).** Development build
`3a021fb`, DLL SHA-256
`8bbeac33b7de24f04d2854e48548fa463ae0dbca8da79f2f313b0a9f1c5337d2`.
In one disposable Offline session without a config, reach Underground
Entrance from the tutorial and record the quiet field by the Mistle.
Run each of the four commands above once after the previous stack clears.
Check the reply and compare full 3840×2160 captures against the inputs.
The indicator accepted 1, 8, 12 and 8 submissions. All 29 were accounted
for across the sampled pages, including both identical Hookshots per burst.

*   The single row read `Alice Smith's Progressive Hookshot` with count one.
*   The eight-row mix showed 1–4, then 8, 7, 6, 5. The twelve-row mix
    showed 1–4, then 12, 11, 10, 9, then 8, 7, 6, 5. Stock counts ran from
    one through four or six by submission. Each send had count one.
*   The length series followed the eight-row order. Éva in the bursts and
    雪 in the length series rendered. No sampled label wrapped or clipped.
    Measure the name ink below 36% gray inside the text cell, excluding
    the icon and count. `Alice's Hookshot` spanned 281 pixels. The narrow
    and wide 16-letter aliases plus possessive and Hookshot produced text
    31 and 22 pixels high respectively. The full 62-character bow label
    spanned 527 × 18 pixels. The native scaling preserved the string but
    made that row hard to read. Ink bounds depend on the glyphs.
*   Relative to each first capture, page samples started at about 1.9,
    6.1 and (for twelve) 11.1 seconds. The stacks were clear at 9.3,
    14.3, 19.3 and 14.3 seconds respectively. These are observations,
    not exact transition times.

| Interval | Frames | Max frame (ms) | Mean tick work (µs) | Worst tick work (µs) |
|---|---:|---:|---:|---:|
| Settled before | 214 | 16.7 | 20.0 | 312.2 |
| Single | 1656 | 17.9 | 19.8 | 1500 |
| Mixed 8 | 1969 | 16.8 | 21.3 | 994.7 |
| Mixed 12 | 2290 | 16.7 | 21.9 | 1000 |
| Lengths | 1939 | 16.8 | 23.0 | 1100 |

The intervals include diagnostic reads. No queue carry or tick work above
2 ms during previews. Each comparison matched session, position, player,
journal (apart from pass count) and save hashes. No gain or save hook fired
and Chemical Light stayed at zero carried and stored. The stock voiced
phrase and CountedVoiceNum change appeared later on opening the quit menu.

One closed-field `task game-test` passed 16/16. First ticks measured 42.4 ms
cold and 31.2 ms on reload. Both loads resolved 31 groups with zero errors.
The suite separately recorded a worst queue tick of 216.7 ms, 25 ticks with
carry and one over-budget step (character save hooks, 3.7 ms). No repeat
or grant appeared in the post-reload sample. Exit was normal and both
audits matched the original saves and deployment after restoration.

No actual awards, AP traffic, forced collection or reload during display.
Real confirmations interleaved with grants, alternate resolutions and the
lifetime of a temporary object across collection remain open.

##### Single label preview

**Development command (#107).** At an idle Mistle with a disposable Offline
character and no config, wait for a clear field HUD. Record the session,
position, player, inventory and storage for Chemical Light, flags, save
hashes and perf. Run `task host -- preview-pickup-label` once. Capture the
right-hand stack during display and after natural expiry. Expect one
“Alice's Hookshot” with the Chemical Light icon and count one.
Compare all controls and run one closed-field game-test reload after expiry.
Check for replay and a quiet session. Never retry an uncertain submission.

The command uses the stock preview's player checks, then the verified
[private assignment](#label-assignment-check) on the game thread. It checks
the item's class, outer, stock source and texture after conversion and
construction. The field indicator must still be live at handoff. The next
engine event after creation is the same `NotifyItemGet` as a gain. No pointer
is retained by the mod. A refusal ends the attempt. The game owns display,
overflow and expiry. The fake indicator checks the private item, text, icon,
count, degeneration and grind at submission, including refusal. A failed
assignment or expired indicator must produce no submission.

**Steam 1.53.93354, 2026-12-30 (Babylon local time).** Development build
`8d262fe`, DLL SHA-256
`199aa20acca4d82101e8911cbbb7635f8597dda0857828368e14d934a5046df8`.
After one travel from the tutorial to the Underground Entrance Mistle, the
indicator accepted one submission. Three 3840×2160 captures showed one
right-hand row below the minimap with the stock Chemical Light icon, full
“Hookshot — Sent to Alice” and stock “x 1”. Capture starts were about 0,
1.2 and 2.7 seconds relative to the first. The stack was clear at 10.2
seconds without intervention. The exact animation duration is unknown.

The session stayed quiet. Position and player readings matched, Chemical
Light stayed at zero carried and stored, and the gain and save hooks saw
no calls during the sample. The journal found no changes. Save hashes
matched through reload. Opening Quit later produced the usual voiced
phrase and CountedVoiceNum change.

Before submission, 213 frames peaked at 16.7 ms and tick work averaged
21.8 µs (worst 387.6 µs). Across the preview interval, 2,120 frames peaked
at 20.1 ms and tick work averaged 19.6 µs (worst 1.9 ms). No queue carry.
These readings include other work during each interval.

One `task game-test` passed 16/16. First ticks were 42.9 ms cold and 30.6 ms
on reload, with 31 declaration groups and zero errors each time. During
the suite, the worst queue tick was 219.4 ms with 25 ticks carrying work
and one over-budget step (character save hooks, 3.9 ms). The post-reload
sample showed no repeat or grant. Normal exit returned zero. Both audits
matched the original deployment and saves after restoration.

This trial assumes synchronous game-thread creation and handoff. It installs
no root and forces no collection. For later mixed bursts and long labels see the
[recipient-first previews](#recipient-first-previews). At the time of that trial, confirmed
sends still used the centered popup. See the [current path](pickup-ui.md#outbound-notice-123).

##### Display item handoff

**Offline development fixture only (#107, #123).** Run the native
`test_cv --test-case='display item*'` cases. The fake engine supplies the
Steam SDK shapes for `GameplayStatics.SpawnObject` (class, outer and
result at bytes 0, 8 and 16), `ItemArticleBase.GetIcon` (texture result at
0) and `FieldIndicatorUIComponentIF.NotifyItemGet` (item, count,
degeneration, grind and result at 0, 8, 12, 16 and 20). Compare the
GameplayStatics and Extensions parameter dumps and the item branch above.

The fixture resolves the typed declarations, supplies a stock icon source
and returns a separate item for each send. Only an exact, live, non-template
item with the supplied game instance as outer can reach initialization.
The initializer stands in for native name and texture assignment. The
caller reads the icon back and checks the targets again before invoking the
same indicator event as a gain, with count one, no degeneration and zero
grind. A refusal ends the attempt. The fixture inspects the two submitted
objects in reverse order to check that each still has its own recipient.

Run `test_ap --test-case='native send labels*'` in a development build
to start with Archipelago `LocationContents`. Use `SelectOutboundRow` and
`SubmitOutboundPickup` for eight Hookshots. Drop each input after submission.
Read the names back in the order seen in the [stock
burst](#stock-display-control), including identical sends and recipients
named Éva and 雪. All eight had separate objects and the expected labels.
The fixture supplies this read order. It does not run the page.
An item-only label failed the check. Invalid UTF-8, embedded nulls and
line breaks in either name fail before creation. A long name reached the
indicator intact even when the fake declined the one attempt.

**Offline mixed replay, 2026-12-30.** Take the eight UTF-16 names on the
fake articles in submission order. Pass each to the [page replay](#when-the-page-reads-a-temporary-item)
on a separate simulated item with the Chemical Light icon and count one.
For each subset of the eight positions, substitute stock Chemical Light ×7
at those positions. Then insert four such gains among all eight sends in
every possible set of four slots out of twelve. Supply an expiry after
each page. Use the four [queue words](#how-collection-can-reach-the-queued-article)
from the second Steam capture to check the simulated references at each
append and around removal.

Compare every row's name and count with the original recipients in
the [recorded display order](pickup-ui.md#mixed-page-regression).
All 256 eight-row and 495 twelve-row arrangements matched and cleared.
Swapping the last two names, sharing the last name across all overflow
entries or omitting recipients each failed. This exercises decoded script
branches with supplied getters and expiry events. It does not measure fit.

The fake owns the objects and stores labels separately. It cannot demonstrate
real text ownership, GC safety, queue admission, delayed paint or expiry.
Development builds register the declarations for the stock icon check.
The [construction](#checking-construction-alone) and [label](#label-assignment-check) checks
can request a temporary item in game. Before connecting it to confirmed sends, prove
protection through construction and handoff and establish that the page retains
the article through delayed use. Leave submitted notices to the game.

##### Who keeps the pickup label

**Steam 1.53.93354, static trace and offline model (#107).** The text block
can retain the label independently of the article. The development
[handoff](#display-item-handoff) still needs a protected object and real
text operations. These checks assume successful creation.

1.  From the SDK mapping for `KismetTextLibrary.Conv_StringToText`, follow
    the call at RVA `0x10b91a34` through `0xee88479`. The nonempty path
    copies twice the string element count in bytes (`memcpy` at `0x945b24b`).
    The thunk moves the result into the caller's slot at `0x10b91a3f`.
    Find the exchange at `0x93e79b0` with
    `48 8B 02 4C 8B 01 48 89 01 4C 89 02 48 8B 42 08 4C 8B 41 08 48 89 41 08 4C 89 42 08`.
    The old reference goes back into the thunk temporary. Its decrement
    at `0x10b91a54` explains why the caller must initialize the slot.
2.  Compare the [text property copy](#direct-item-assignment) at
    `0x9f74677`, the factory's context copy at `0x62df4b0` and the
    `UTextBlock` assignment at `0xd28b9de`. All reach `0x93e7ae0`.
    Follow its call at +24 to the shared reference assignment. Find
    `48 8B 32 48 89 CF 48 3B 31 74 54 48 89 5C 24 30 48 85 F6 74 04 F0 FF 46 08`
    at `0x5b99c6a`. Equal references skip the exchange. Otherwise it retains
    the new non-null reference before releasing the previous one. That
    permits destruction of the conversion result after copying into the
    article. The text property destructor decrements at `0x9f77218`.
3.  The [item getter](#temporary-item-evidence) at `0x630b7b0` and the
    `UTextBlock.SetText` thunk at `0xd3f2060` both copy through
    `0x93d1d10`. The latter dispatches through slot +0x278. On the stock
    text block the assignment above targets +0x120. Check the separate
    decrements at `0xd28bae2` and `0xd3f2081`. The article destructor
    releases its own name through `0x80f5ecd`. Hiding the page need not
    release the row text. The decoded `HideAllItem` sets visibility at
    disk byte 110 and contains no text setter.

Repeat the 256 and 495 mixes above with distinct backing values even for
identical sends. Model the conversion result, initialized article name,
getter and setter arguments and four row names. Collapse intermediate script
copies. At each submission and page boundary drop all articles outside
the simulated queue and compare reference counts with the surviving owners.
Keep hidden row names until replacement, reuse all four rows for the stock
gain, then release the rows. All 751 runs balanced. Omitting either the
article or row retain, or any of eight modeled releases, failed the check.
These counts cover the model only. Actual object collection, Slate references,
native call compatibility and on-screen fit remain unmeasured.

##### When the page reads a temporary item

**Steam 1.53.93354, offline replay (#107).** The immediate path can ask for the
icon and name before any queue entry exists. On overflow the page keeps the
entry through the row call. In the cooked `DisplayQueuedItem` body, disk offsets
364, 399 and 454 read the entry, re-enter `DisplayItemGet` and remove that same
index, respectively. The re-entry is synchronous. The SDK and cooked exports
agree that `NotifyItemQueue` is an array of `STR_ItemGetNotifyEntry` and its
article field is an object property.

To reproduce, replay the [page branches](#what-the-page-accepts) with four
slots. Give two distinct temporary items the same icon and count one, naming
Alice and Bob as recipients. Place them at every ordered pair of positions
among eight or twelve submissions. Fill other positions with Chemical Light
×7. At each getter and `SetItemInfo`, require the exact temporary object either
in the current outer notification call or in a still-present queue entry.
End caller protection on return and supply the recorded hide callback until
the queue empties. Compare all labels, icons and counts with the
[recorded order](pickup-ui.md#mixed-page-regression).

All 56 eight-item and 132 twelve-item placements passed. Removing caller
protection failed the immediate getter. Treating the queue as weak failed
the delayed getter. Dropping the entry before row binding failed the row
check. These checks assume a reachable page with a traced reference. The
replay cannot establish that Unreal visits the reference during collection
or that the factory protects the object before it returns. No cancellation
or extra reference after submission is part of the proposed mod.

##### How collection can reach the queued article

**Steam 1.53.93354, static analysis and offline replay (#107).** A reachable
pickup page can keep a delayed article alive through the ordinary reflected
array path. The expected reference stream visits the object in each occupied
entry. This narrows the question after submission. It gives no protection
during [creation](#direct-item-assignment) or immediate display.

1.  Follow `WDT_NoticeGetItemPage_C.NotifyItemQueue` in the cooked page and
    SDK. The array at byte 856 contains 24-byte `STR_ItemGetNotifyEntry`
    structs. The first field, `ArticleObject_11_…`, is an ObjectProperty
    targeting Object. The count, degeneration and grind fields add no object
    references. Check the SDK property tables at virtual byte offset
    `0x2f8`. ObjectProperty returns true and WeakObjectProperty returns false.
2.  Find the class field loop with
    `48 8B 07 4C 8D 4C 24 30 45 31 C0 48 89 DA 48 89 F9 FF 90 08 03 00 00`.
    The call at +17 dispatches through slot `0x308`. Follow ArrayProperty
    (RVA `0x9be2140`) through the inner reference test and StructProperty
    class check. It emits an array token, the inner stride and a skip word,
    then passes offset zero to the inner emitter. On the ordinary field path
    of StructProperty (`0x9be3b55`), follow the property chain at +88 and
    next links at +80. ObjectProperty (`0x9be2d80`) emits a single reference
    here. WeakObjectProperty returns without emitting it.
3.  For a single array with no enclosing loop, predict these four 32-bit
    words in hex: `00358400 00000018 00000200 00000101`. The first token
    packs the page offset above bit 11 and kind 4 at bit 8. The skip word
    advances two words from its own index for an empty array. The last token
    reads an object at offset zero (kind 1) and returns one loop level.
    See the return increment at `0x9be3faa` and skip patch at `0x9c3647a`.
4.  Find the reader with
    `8B 1C 88 89 D8 C1 E8 08 83 E0 0F FF C8 83 F8 0A 0F 87 EB 3D 00 00`.
    The table at RVA `0xe42a58` dispatches kind 4 to `0x9c0ad3a` and kind 1
    to `0x9c089e7`. The first reads data and count, skipping empty arrays.
    The loop advances by the recorded stride at `0x9c08912`. For an ordinary
    valid unreachable object, the second can clear bit 28 in the object
    entry at `0x9c08b14`, the bit set by the initial mark at `0x9c02810`.

Repeat the mixed orders above with only the article pointer at byte zero
of each simulated queue record. Use the predicted words to find queued
references at each getter and row bind. Compare the visited identities
with all occupied entries on append and before and after removal. All 188
placements passed, including empty queues and depths up to eight. A missing
reference, 16-byte stride, offset eight, lost loop return, one-word skip or
wrong page offset each broke the check.

Steam 1.53.93354, 2026-12-30, development build `57e399b`. In two
disposable Offline sessions with no AP configuration, an external read-only
observer found the live `WDT_NoticeGetItemPage_C` at the Underground Entrance
Mistle. Follow its outer chain to the field indicator and game instance.
Check that the indicator's member at +0x350 points back to that page.
Read the class stream at +0x1b0 twice around an empty queue sample.

Both runs gave 36 words. Walk from word zero, counting kinds 1–3 as single
words. Each kind 4 here has a stride, a skip and one object reference with
one return. At word 8 the array is at +392 with stride 16 and reference at
+8. At word 27 the four predicted words match exactly. Kind 7 follows at
31 with a two-word pointer, then kinds 10 and 11. Flipping any one bit in
words 27–30 failed the offline layout check on each capture.

The first run timed out with no submission because the readiness line was
buffered. In the second we submitted stock Chemical Light counts 1–8 once
each after readiness. Screenshots showed 1–4 then 8–5 from top to bottom,
then a clear page. Carried and stored counts stayed zero. First ticks took
43.9 and 43.7 ms respectively. During the second run's burst interval the
worst queue tick took 786.8 µs with no carryover. Neither run included a
reload or game-test. Both exited normally and the original saves and
deployment matched after restoration.

The observer saw a nonempty queue but stopped at the first combined stock
name and class check before recording counts. It omitted the numeric part
of the object name. As in `ue::Name`, number 2 adds the suffix `_1`.
A corrected offline check accepted that form and a literal suffixed name
with number zero, and rejected five invalid cases. The log cannot identify
which comparison failed. The class stream describes the references available
to collection. We have yet to observe collection during overflow, release
after drain or the lifetime of a newly created article.

##### Stock display control

The development command `preview-pickup <count>` submits the stock Chemical
Light article directly to the current field indicator. It accepts counts 1–8
to identify individual rows in the [eight-item
burst](pickup-ui.md#mixed-page-regression). It checks the settled Offline
field before loading the asset and checks the same player again afterward.
It calls neither an inventory operation nor the temporary item factory.
Each command makes one attempt. Never repeat an uncertain submission.

Steam 1.53.93354, 2026-12-30, development build `e57e70a`. On a disposable
Offline character at the Underground Entrance Mistle with no AP configuration,
the menu closed and the page empty, we submitted counts 1 through 8 once each.
All eight replies arrived within 1.11 s of the first request. Two full-size
captures show Chemical Light ×1, ×2, ×3, ×4 top to bottom, then ×8, ×7, ×6, ×5.
The game handled overflow and expiry without mod intervention. A separate
100-frame sample (maximum gap 315 ms) showed the rows clear between pages and
after the second page. Carried and stored counts were both zero before the
burst, after expiry and after hot reload. No rows appeared in the reload
capture. This tests a stock article only. It leaves temporary article
ownership, recipient text and interleaving with real gains open.

`task game-test` passed 16/16. First ticks took 39.9 ms cold and 30.1 ms on
reload with 30 declaration groups and zero errors each. At the same settled
Mistle, tick work before the burst averaged 18.2 µs over 132 ticks with a
47.8 µs maximum. Across 1,629 ticks including the burst and inventory reads,
it averaged 21.5 µs with a 784.9 µs maximum. The worst queue tick rose from
30.2 to 769.7 µs. Neither interval carried work over. These intervals do
not isolate the cost of a single notice.

The suite itself recorded a 216.6 ms worst queue tick and 25 ticks
with work carried over. Its longest step was 4.1 ms in character save hooks.

##### Alternative if the stock branch fails

A cooked extension could give the existing page and row
a dedicated send operation. It would take two owned texts from
[selection](#selection) and a distinct page-owned display object per confirmation.
Keep the stock queue element layout. The object reference can carry a typed
non-article payload if the extension recognizes it before article resolution,
including on re-entry from overflow. Give that operation an explicit admission
result. Keep the native article branch intact. No dummy acquisition, borrowed
article, encoded count, widget field patch or change to inventory or saves.

Use the same visible slot allocation, show and hide paths, animation, exclusive
effect and timer. Bind both names, the send icon and the native count.
Omit the secondary icon. Bind all of them afresh on reuse. Preserve the original receipt branch,
including its sound request. Never invoke the acquisition notification to
announce a send. The [mixed fixture](pickup-ui.md#mixed-page-regression)
is the acceptance order. A second queue or timer cannot satisfy it.

| Candidate | Evidence needed before implementation |
|---|---|
| Runtime binding | Prove a supported way to admit a non-article and resolve it both immediately and from the page's internal Blueprint calls. Observing an outer reflected call misses the distinction. Prove typed text construction and destruction, a safe texture upload and native expiry without editing shared fields. No such binding was found. |
| Cooked extension | Prove the field indicator actually instantiates the extended page and that the row branch runs at both resolutions. A standalone texture or sibling widget cannot change the page's cast chain. A new cooked `Texture2D` from the [approved PNG](#independent-display-probe-90-107) fits the stock brush type. Check load, tint, alpha and release. This is a dependency of this candidate, not proof that every runtime approach is impossible. |

Under the [asset rules](../docs/scope.md#native-assets-run-time-first-pak-where-needed),
original extension source, build instructions and the MIT app icon with source,
copyright and permission notice are distribution candidates. A new texture made
only from those sources can be built independently. Keep game widgets, fonts,
animations, dumps and any rebuilt vanilla package out of the repository and
release. If integrating the extension needs a stock asset, the user would have
to build that change locally from their own install. No pak was built or approved.

##### Stop conditions before adoption

*   Resolve on the game thread for the current field and attachment. Verify the
    page, child count, row classes and resources before admission. A menu,
    dialog or unsafe field holds new work. No new timing policy for rows already
    admitted. Keep [confirmation and lookup](pickup-ui.md#outbound-notice-123)
    unchanged. The preview and confirmed send now share the stock indicator call.
*   Check the declaring class, receiver ancestry and parameter types, offsets,
    directions and sizes per call. The offline Node receiver test and the
    owner-qualified SDK audit passed again, including both sibling rejections.
    Name checks alone miss swapped functions with the same argument name.
    An independent check matched all 43 function indices to their qualified
    owners and names in the Steam object dump and both color layouts to
    `UMG_parameters.hpp`. Substituting the image function index or its parameter
    size for the text block's failed separately. None of this proves a live
    receiver, a valid parameter buffer or safe ownership.
*   Require engine-traced references through queuing, rendering and animation.
    Prove text, texture and brush lifetimes across GC and reuse. A pointer,
    an outer or a copied struct alone proves none of these. Require no callbacks
    into unloaded code. All text and resources needed at drain must already be
    available to the game without a client, active character or loaded mod.
*   Verify [native expiry](#native-expiry-after-submission) across detach, unload
    and field exit. Check native order, animation and balanced exclusive effects
    even when only sends remain.
*   A later cleared test needs cold entry, travel, death, cutscene, title,
    controller and keyboard focus, an acquisition dialog, reload and shutdown.
    Compare actual admission, queue drain, paint, sound, final hide, reference
    release, inventory and check deltas against controls. Trial B stays retired.

#### Pickup texture inputs

**Offline, Steam 1.53.93354, #90, #107, #123.** The SDK identifies
`4.18.3-0+Shift-310DEV`. The Wave 13 page trace above used the version 4 pak
reader and separate package and export files. The SDK's
`WDT_NoticeGetItemParts_C:SetItemInfo` takes two `Texture2D` references and
an integer count. Its brush path motivates one original texture input.
The SDK enums include `PF_B8G8R8A8`, `TC_EditorIcon`, `TEXTUREGROUP_UI`,
`TMGS_NoMipmaps` and `TA_Clamp`. These are candidate settings. Their presence
does not establish the cooked pixel format or the game's package compatibility.

**Format evidence.** Of 4,307 effective `Texture2D` exports under
`UserInterface` paths including localized ones, 105 combined `TEXTUREGROUP_UI`,
`TC_EditorIcon` and one `PF_B8G8R8A8` mip. For each, the platform name matched
the format string, the inline data length was width × height × 4, and the
payload offset, trailing dimensions and platform end agreed. One example is
`Common/Textures/T_Radar_HiliteFocused`. None of the 105 was 512 × 512.
The 393 textures under `Common/Textures/ItemIcon` used BC7 or DXT5.
These observations give a future texture writer structural checks. They cannot
establish engine loading or brush fidelity. `SetItemInfo` replaces the brush
resource from the supplied texture and formats the count. A texture alone
provides neither a send payload nor a path past the page's article checks.

The offline development shell had Python and .NET. No UE4Editor, UE4Editor-Cmd,
RunUAT, UnrealPak or Unreal project was found in the shell, local project trees,
system add-ons or Nix store. The existing package readers can inspect cooked data.
They cannot compile the page's Blueprint or demonstrate compatibility with Shift's
engine changes. Stock UE 4.18 compatibility remains unknown. A matching cooker or
independently validated writer would still need a way for the field indicator to
instantiate the extended page. Neither prerequisite has been demonstrated.

[Source preparation](../assets/README.md) builds and checks one uncompressed
surface against an independent decode. Before adopting an importer, compare its
output dimensions, channels, alpha, color space and sampling with that reference.
Verify the actual brush at 48 × 48 through motion and tint. No cooked asset,
package, new runtime path or live result comes from this step.

**Proposed boundary.** Validate the attachment and resolve both names before
submission. Hand the page a self-contained display object. The stock drain
removes even a failed entry, so verify both immediate and delayed binding with
[mixed bursts](pickup-ui.md#mixed-page-regression). Keep the native timer,
gain icons and counts. The [adoption gates](#stop-conditions-before-adoption)
still apply. Leave `Pick Up`, `Open`, real acquisitions and replay handling alone.

### Rendering and the icon

**Status:** static, from the SDK dump and the effective cooked packages of Steam 1.53.93354 (every
function export decoded with `tools/story_audit_kismet.py`'s `Decoder`, none failing). Not run.

*   **Historical row proposal.** The [live feed](#the-live-window) used one `TextBlock` per
    row styled from `WDT_Message_C.T_Message`. The proposal was to add an `Image` beside it.
*   **A texture of the mod's own.** The texture-specific brush setters take a `Texture2D`
    (`Image:SetBrushFromTexture`, `WidgetBlueprintLibrary:MakeBrushFromTexture`,
    `SetBrushResourceToTexture`) or a `Texture2DDynamic` (`Image:SetBrushFromTextureDynamic`, whose
    only reflected source is `AsyncTaskDownloadImage:DownloadImage`, an HTTP download). The dump
    lists no reflected call that makes either from pixels: `KismetRenderingLibrary` has no
    `ImportFileAsTexture2D` or `ImportBufferAsTexture2D`, and `Texture2D` reflects only
    `Blueprint_GetSizeX` and `Blueprint_GetSizeY`.
*   **A render target.** `TextureRenderTarget2D` derives from `TextureRenderTarget` and `Texture`,
    not `Texture2D` or `Texture2DDynamic`, so those setters cannot take it. One route
    in is a material: `Image:GetDynamicMaterial` (or `SetBrushFromMaterial`) and
    `MaterialInstanceDynamic:SetTextureParameterValue(Name, Texture)`. The game does exactly this
    for its radar: `WDT_Radar_C:SetRadarNoiseStrength` and `WDT_FieldMenu_C`'s ubergraph pass
    `RadarSceneBlueprintLibrary:GetRadarImage` (a `TextureRenderTarget2D`) as `RadarImage`. That
    material is the radar's (it also takes `NoiseStrength`); no UI material with a plain texture
    parameter was found: the only other `SetTextureParameterValue` calls are a god-ray actor's
    `Mask`. No cooked package calls `CreateRenderTarget2D` or
    `BeginDrawCanvasToRenderTarget`. The canvas has no direct PNG upload. The
    [offline probe](#independent-display-probe-90-107) represents decoded pixels as
    colored triangles. Rendering those through a local `SlateBrush` still requires live
    checks of pixel fidelity, resource ownership and cleanup.
*   **The game's own icons.** The game sets icons with `Image:SetBrushFromTexture` on a `Texture2D`
    (131 calls, for example `WDT_PageAttachAdvance_C` and the shop menu), which remains the
    path for actual local gains.

*   **A native upload.** Static, from the strings of the Steam 1.53.93354 executable, without
    disassembly. The engine's ImageWrapper module and its PNG decoder (libpng) are linked in,
    reachable only through the module manager and its interface, not reflection. The executable
    has the warning text of `UTexture2DDynamic::Create` and of
    `UTexture2D::UpdateTextureRegions`, but no `CreateTransient` text and no
    `ImportFileAsTexture2D` or `ImportBufferAsTexture2D`. The one place the engine fills a
    `Texture2DDynamic` with pixels is inside `AsyncTaskDownloadImage`'s HTTP handler, as a render
    command that locks the texture; `UpdateTextureRegions` needs a `Texture2D` whose platform data
    already exists. Strings and the SDK cannot prove that a function is absent or that an
    implementation is unique.

No supported PNG upload path was identified. The historical canvas study
left brush ownership unresolved. See the [asset decision](#smallest-design-and-gates).

#### A game-owned Texture2D (#135)

**Static only, Steam 1.53.93354, 2026-12-31.** These findings come from `llvm-objdump` of the
executable and from string and rip-relative reference scans, checked against the SDK dump.
Nothing ran in the game. The `.xtls` section is a table of `jmp` stubs into `.code`.
Some `.code` bodies are obfuscated after their `ret`. The RVAs below are stub or body
starts. None of them is a signature yet.

*   **Page type.** The article's `ItemContext.Icon` property is a `Texture2D`, and
    `Image:SetBrushFromTexture` takes one. A `Texture2DDynamic` from
    `UTexture2DDynamic::Create` is a sibling class with no `PlatformData`. The
    `Blueprint_GetSizeX` thunk reads `PlatformData` without any type check, so the page
    needs a real `UTexture2D`.
*   **Platform data.** `Texture2D.Blueprint_GetSizeX` (exec `0x240caf0`) calls the stub
    `0x2227bc0`, whose body at `0xfee94f0` reads `PlatformData` at `UTexture2D + 0xF8`
    and `SizeX` at offset 0. `Blueprint_GetSizeY` (`0xfee98b0`) reads `SizeY` at offset 4.
    That puts `PlatformData` in the SDK's `Pad_F2` gap.
*   **UpdateResource.** The body of `UTexture2DDynamic::Create` is at `0xfef1730`, found from
    its warning `Invalid parameters specified for UTexture2DDynamic::Create()`. It calls
    `GetTransientPackage` (stub `0xe73810`) and `NewObject<UTexture2DDynamic>` (stub
    `0x22207e0`, which calls `StaticConstructObject_Internal`, stub `0xed1150`) with
    `RF_Transient` (`0x40`). It inlines `Init`, which writes the size and format at
    `0xC8`–`0xD8`, then calls vtable slot `+0x230`. In 4.18 that is
    `UTexture::UpdateResource`. That `UTexture2D` keeps the same slot is a deduction that
    has not been checked against its vtable.
*   **CreateTransient.** The 4.18 warning text of `UTexture2D::CreateTransient`,
    `Invalid parameters specified for UTexture2D::Create()`, is at `0x36f9410` among the
    `Texture2D.cpp` strings. No direct rip-relative or absolute reference to it was found
    in `.xtls`, `.code` or `.xdata`. Neither the 237 callers of `GetTransientPackage` nor
    the three callers near the `Texture2D.cpp` bodies show its shape. The function may be
    unreferenced and stripped, or its reference may be obfuscated. This is the first blocker.
*   **Bulk data.** Checks are compiled in, and `BulkData.cpp` asserts identify the mip
    data's functions. `FUntypedBulkData::Realloc` (body `0x9a52a50`, line 544) requires
    `LockStatus` 2 at `+0x40`. It stores the element count at `+0xC`, gets the element
    size from vtable `+0x8`, reallocates the data pointer at `+0x20` with the alignment
    at `+0x1C` through `FMemory::Realloc` (stub `0xbecaa0`), and sets the flag at `+0x28`.
    Lock is near `0x9a4d9f0` (line 485, read-write sets status 2, read-only 1). A function
    that checks `Unlocked` at line 135, near `0x9989220`, and frees through `FMemory::Free`
    (stub `0xbdf9b0`) is probably the destructor. Its constructor, vtable,
    `FTexturePlatformData` and `FTexture2DMipMap` were not found.
*   **Settings.** `SRGB`, `NeverStream`, `CompressionSettings`, `Filter`, `LODGroup`,
    `AddressX` and `AddressY` are reflected (`Texture` `0x48`–`0x6A`, `Texture2D`
    `0xF0`–`0xF1`). They can be set through declared fields before the resource is
    created.

**Superseded** by [a texture package](#a-texture-package-135), which needs no new engine
call. **Smallest engine path, unproven.** Find `CreateTransient`, or build what it builds: a
`Texture2D` from `NewObject`, `FTexturePlatformData` with one `FTexture2DMipMap`, and
`PF_B8G8R8A8` bulk data in engine memory. Use the engine allocator and engine constructors,
so the engine's own destruction frees everything and nothing the DLL owns outlives it.
Copy the [staged surface](../assets/README.md) under Lock, then Unlock. Set
`NeverStream`, `TEXTUREGROUP_UI`, `TC_EditorIcon`, no sRGB change and clamp addressing
before `UpdateResource`. Keep the texture alive with a root while the mod is loaded. On
shutdown, remove the root. Rows hold the texture through reflected references (article
context, brush), so collection reclaims it after the last row expires. Create one texture
per load and reuse it for every send. If any step is missing, keep the Chemical Light icon.

**Blockers before any live trial.** Each of these must be met.

1.  `CreateTransient`'s body, or the constructors and layouts of `FTexturePlatformData`,
    `FTexture2DMipMap` and `FByteBulkData` (vtable, flags, lock), as unique signatures.
2.  `UpdateResource`'s slot in `UTexture2D`'s own vtable, and what the 4.18
    `FTexture2DResource` path reads from the mip (`BULKDATA_SingleUse`, discard on upload).
3.  Root and unroot natives (`AddToRoot` and `RemoveFromRoot` are not reflected), or
    another reference that holds the texture from creation through handoff. The article's
    [creation protection](#direct-item-assignment) is open for the same reason.
4.  A live check of pixel fidelity at 48 × 48 (alpha, no sRGB shift, no mips), of release
    after the last row with no leak across 20 sends, of hot reload with a row on screen, and
    of travel.

#### A texture package (#135)

**Static and offline only, Steam 1.53.93354, 2026-12-31.** This route replaces the manual
assembly above. It needs no new engine call. An original writer builds a cooked texture-only
package in a pak of the mod's own, and the shipped loader loads it by name.

*   **Loading.** The send path already loads its stock article through the reflected
    `AssetRegistryHelpers.GetAsset` with an `FAssetData` holding only `ObjectPath`
    (`cv/inventory.cc`, `LoadArticle`), and that path has been seen working live. Its native
    (stub `0x488be0`, body `0x5e18690`) matches 4.18's `FAssetData::GetAsset`: `None`
    returns null. Otherwise it calls `StaticFindObject(UObject, nullptr, path)` and then
    `StaticLoadObject(UObject, nullptr, path, nullptr, LOAD_None, nullptr, true)`. The asset
    registry is not consulted, so a package outside the cooked registry can still load.
*   **Mounting.** The pak layer carries stock 4.18's strings: `*.pak`, `%sPaks/`, `_P.pak`,
    `signedpak`, and the index CRC and hash-mismatch errors. The game's ten paks are
    unencrypted v4 with no `.sig` files. A pak with its own name in `Content/Paks/` should
    therefore mount at startup beside them. This has not been checked in the game.
*   **Format.** All 105 stock one-mip `PF_B8G8R8A8` / `TC_EditorIcon` / UI textures share one
    layout:
    *   unversioned (`FileVersionUE4` 0, no custom versions) with `PKG_FilterEditorOnly`;
    *   three imports (`Texture2D`, `/Script/Engine`, `Default__Texture2D`) and one export
        with two preload dependencies;
    *   tagged properties;
    *   strip flags (1, 0) twice and `bCooked`;
    *   the format name and a skip offset to the end of the platform data;
    *   one inline mip with bulk flags `0x48` (`SingleUse`, `ForceInlinePayload`) at an
        absolute offset;
    *   a `None` terminator.

    Name tables store `Strihash_DEPRECATED` over ANSI bytes and `StrCrc32` over four-byte
    characters, both truncated to 16 bits. Both matched all 31 names of
    `T_Radar_HiliteFocused`. Most stock UI textures, item icons included, have one mip.
    Item icons are 100 × 100 BC7, and the row draws its icon in a 48 × 48 `SizeBox`
    through a brush that `SetItemInfo` builds itself.
*   **Writer.** `tools/pickup_texture.py` is original code written from the format, with no
    game input. From the checked surface it writes
    `/Game/CodeVeinAP/T_Archipelago.T_Archipelago` (512 × 512, `NeverStream`, clamp,
    `TC_EditorIcon`, UI group, sRGB default) into `local/pickup-texture/`, as a stored v4 pak
    with entry and index SHA-1s and the MIT license beside it. Before it writes anything it
    checks the staged surface and the staged notice against their pinned SHA-256s, then writes
    the checked notice bytes. A missing or altered notice, a missing stage or an unwritable
    output is reported as a command-line error, with no output written for a bad input. Two
    runs produced identical bytes. Its tests use the repository's own pak and package readers
    and a structural checker of their own. The checker accepted all 105 stock textures and the
    written package. It rejected a moved payload, a wrong count, wrong flags, a wrong format string,
    a wrong trailing size and a broken tail tag. Moving the payload by four bytes in the
    writer turned the tests red. The successful build stages the repository's licensed inputs
    through `pickup_icon.stage` and compares the written mip with the manifest's digest, so a
    wrong surface pin in the writer turns it red. It expects the pak's file name from the
    install steps below, and renaming it in the writer turned it red. Each of these writer
    changes, alone, turned its test red: the non-case hash without upper-casing, the case hash
    without its final inversion, no surface size guard, a wrong entry SHA-1 and a wrong index
    SHA-1.
*   **Independent reader.** CUE4Parse 1.2.2.202612 with the census's lock and `GAME_CodeVein`
    read the pak, alone and beside every stock pak, as a `UTexture2D`. Its mip 0 equaled the
    libpng surface (`9f80e79a…`). CUE4Parse ignored bulk offsets, counts, format strings and
    trailing sizes in negative cases, so it cannot stand in for the structural checker.

**Lifetime.** The mod holds no reference. It calls `GetAsset` before `SpawnObject`, on the
same game-thread stack, where the stock icon is read today. The texture then reaches the
article's `ItemContext.Icon`, the page queue and the row brush, all reflected references. The
stock article is loaded and held the same way, so this adds no lifetime assumption the
shipped path does not already make: no collection between the load and the first reachable
store ([creation protection](#direct-item-assignment) is still open). Once the last row
releases it, collection may unload the package; `RF_Standalone` does not keep it alive in the
game. The next send loads it again. Nothing remains to undo on unload or hot reload. Label
rows require the texture (below).

**Development command (#135).** `pickup-texture` runs after the grant readiness gate (an Offline
host field, a live player past the prologue, no menu, dialog or cutscene). It calls `LoadAsset` once
for `CodeVein/Content/CodeVeinAP/T_Archipelago` through the shipped `GetAsset` declaration and times
only that call. It requires a live, non-template object of exactly `Texture2D` named
`T_Archipelago`, whose outer is the top-level package `/Game/CodeVeinAP/T_Archipelago` and of the
resolved `Package` class. Only then does it read `Blueprint_GetSizeX` and `Blueprint_GetSizeY`,
which return 0 without platform data. It checks liveness again after each read, so an object that
expired in the width getter is never passed to the height getter, and it requires 512 × 512.
`LoadArticle` and `LoadAsset` share one `GetAsset` call; `LoadArticle`'s classification is
unchanged. It reports plain data and keeps no reference. A null lookup reports "not found". Nothing
displays, grants, writes or retries. In
`test_cv --test-case='pickup texture*'` the fake engine accepts the written texture. It rejects
another name, a subclass, a class default object, an object still loading, another or nested
package, a non-package outer (nested or top-level), a wrong size, zero size and expiry during either
size read. The expected lookup path is written out in the test, not taken from the mod's constant.
Removing any one of nine guards (template, exact class, name, package name, nested package, recheck,
size, identity before the size reads, absence) turned the tests red, and so did the earlier single
recheck after both reads, a removed package class check, a changed lookup path and a failed
lookup reported as "not found". No game code ran.

To try it in a live window, `task deploy` into a disposable copy installs the pak in
`CodeVein/Content/Paks/`, then start the game. In a quiet Offline field run
`task host -- pickup-texture` twice: the first run times the load, the second a resident
lookup.

**Packaging (#135).** The build writes the pak and `THIRD-PARTY-NOTICES.txt` at configure time
(`tools/pickup_texture.py --assets`) and installs them into the stage: the pak in
`CodeVein/Content/Paks/`, the notices beside the DLL in `CodeVein/Binaries/Win64/scripts/`. The
notices open with the icon's MIT notice, then the license of each library `code-vein-ap.dll` links
(game-mod-libs, apclientpp, JSON for Modern C++, IXWebSocket, Mbed TLS, zlib), read at configure
time from their fetched, hash-pinned sources. CMake writes LF on both platforms. Replacing
LF with CRLF reproduced all eight notice failures from the Windows package job at
`8828030`. The release ZIP holds those three files, and
`tools/release.py check` refuses one without the pak or the notices, with a pak that differs from
a rebuild from the checkout, or with notices that don't open with the checkout's icon notice or
lack one of the libraries. It also checks the complete notices file against a reviewed digest.
A release test with every heading intact and the license bodies removed passed preflight
before that check. Recheck the license texts when the dependencies change. The pak built
this way is the same `70a7036a…` as before.

**Label rows (#135, offline only, 2026-12-31).** Confirmed sends and the label samples and
previews (`preview-pickup-label`, `preview-send`, `preview-burst` and `preview-lengths`) all go
through `ShowPickupLabel`, which shows the texture. It is required: there is no fallback to
Chemical Light's icon, and a row without it fails like any other row, logged once where the send
or command handles its error. In order: the grant target, then Chemical Light's load (both as
before), then `PickupTexture`, then the player check that covers both loads. `PickupTexture`
runs the development command's checks (identity, then each size getter followed by a liveness
check, 512 × 512) on a fresh lookup for every row, and the mod keeps nothing between rows.
`PrepareLabel` still reads and checks the stock article's icon through `GetIcon`, so a stock
source that expired during the lookup stops the row. It refuses a label texture that is not a
live `Texture2D` before conversion and checks it again with the stock source after conversion,
after the spawn and after the assignment, whose read-back confirms the icon. A texture that
expires there drops the row with no submission and no retry. The row otherwise stays as it was:
count 1, the label, the recipient, the order and the stock article untouched. Native gains,
award notices and the stock count preview `PreviewPickup` neither look the texture up nor change.
The declaration group (`Texture2D`, its two getters and `Package`) resolves on the first tick in
release builds too. The mod does not start without the pak:
`build::FindPickupTexturePak` looks for `CodeVein/Content/Paks/CodeVeinAP-WindowsNoEditor.pak`
beside the Steam exe's folders, and `Start` returns its error before anything else, logged once
as the init failure, with no title label. It proves the file, not that the game mounted it; the
game mounts paks only at its own start, so the per-row lookup remains the proof. Development
builds need it too; `task deploy` installs it.

In `test_cv --test-case='pickup texture*,display label*'` the fake engine shows the texture
through one submission of count 1 with the stock article's bytes unchanged. It refuses another
class and an object still loading before conversion, drops the row on expiry during conversion,
spawn or assignment, and stops when the stock source expired. `PickupTexture` returns the texture
on two lookups and fails each row it cannot check (not installed, a failed lookup, another
object, another size, expiry in a getter), looking it up again for the next. Each of these
changes alone turned a test red: the stock icon shown in place of the texture, no label texture
check, no late texture check, the stock check skipped, a null lookup accepted, no size check, no
expiry check and a kept lookup result. The order in `ShowPickupLabel` has no fake of its own. No
game code ran.

#### Steam notification stack with the packaged icon (#135)

On 2026-12-31, Steam 1.53.93354, development build `cca1aa6` (DLL SHA-256
`5cecba706336692e5fecebd2b3bea501d2aaebd584c85d8ef6a2ec306c80e210`).
The installed pak and MIT notice matched both entries in the checked release ZIP.
Offline, disposable slot 1, no AP configuration or room. One teleport to the Underground
Entrance Mistle. The display tests used the same `ShowPickupLabel` as confirmed sends.
The Chemical Light controls went through `PreviewPickup`. All were display-only.

*   The first `pickup-texture` found the expected 512 × 512 object in 1,625 µs. Another
    lookup took 23 µs, as did one after expiry. These times cover `LoadAsset` alone.
*   The first single send returned success. Its capture finished before submission and a
    later capture showed no row. It was not resubmitted. Triggering the remaining commands
    after the first frame put the following displays inside the capture intervals.
*   In `preview-burst 8`, the first page showed Chemical Light ×1, Alice's Hookshot ×1,
    Chemical Light ×2 and Bob's Bow ×1. The second showed Alice's Hookshot ×1, Chemical
    Light ×4, Éva's Titanite Shard ×1 and Chemical Light ×3 (8, 7, 6, 5). All four sends
    showed the coloured Archipelago icon. The four stock icons were unchanged, including
    on reused rows. The backdrop was visible around the lobes, with no visible opaque
    square at 3840 × 2160. The stack cleared naturally.
*   Closed-menu `task game-test` passed 16/16, exit 0. Both loads resolved 36 groups
    with zero errors. First ticks were 45.8 and 31.5 ms. Settled tick work peaked at
    360.5 µs before the lookups and 1.8 ms around them. The interval including both
    displays peaked at 3.1 ms (one tick over 2 ms, queue 3.0 ms, longest job step
    131.7 µs). This interval includes diagnostic calls. The suite itself reached a
    218.6 ms queue tick. Settled again after reload, tick work peaked at 386.1 µs.
*   After reload two lookups took 30 and 23 µs. They started 102 ms apart, short of the
    planned five seconds. They do not establish a fresh disk load or collection. A new
    `preview-send` showed Alice Smith's Progressive Hookshot ×1 with the Archipelago
    icon and expired. All five Chemical Light samples were 0 carried and 0 stored.

The game log recorded the mount. No fallback or failed submission appeared in the host log.
Normal exit returned 0. Both independent audits matched after restoration, including 384
Saved entries, the development deployment, previous crashes and the ten stock paks.
The trial installed the same pak as the required version, but its DLL supported an optional
stock fallback and its standalone license was beside the pak. It did not test the later
startup requirement or combined notices in `scripts`.

#### Required pak on Steam

On 2026-12-31 the development build at `1fb4a30` (DLL SHA-256
`76fd08564a33604828eacc010d055958ecc718919fb30ddb2ae3849a640ff7b3`) ran on Steam
1.53.93354. The six development files in `scripts` included the combined notices.
Only `CodeVeinAP-WindowsNoEditor.pak` was added under `Content/Paks`. The notices and
pak matched the checked mod ZIP. The release DLL itself was not run. Offline, disposable
slot 1, no config or room, one teleport to the Underground Entrance Mistle.

*   Startup passed the file check. Both loads resolved 36 declaration groups with no
    errors. `pickup-texture` found the expected 512 × 512 texture. The first two lookups
    took 1,333 and 21 µs. A third after expiry took 23 µs. After a closed-menu reload,
    two lookups 5.1 seconds apart took 28 and 22 µs. This does not prove collection.
*   In the 3840 × 2160 captures, `preview-send "Progressive Hookshot" "Alice Smith"`
    showed one complete row with the Archipelago icon and ×1. `preview-burst 8` showed
    the same two pages as the earlier trial (1–4 then 8–5). Both Hookshots, Bow and
    Titanite Shard used the Archipelago icon. The four Chemical Light controls kept
    their own icon and counts. A fresh single send after reload matched the first.
    All three series showed expiry. All five inventory samples had zero Chemical Lights
    carried and stored. These are display calls without grants or AP traffic.
*   `task game-test` exited 0, 16/16. First ticks took 41.5 and 32.8 ms. Before the
    display commands, tick work peaked at 339.8 µs in the settled field and 1.7 ms
    around the first lookups. The interval containing both display commands and
    diagnostic reads included one 2.7 ms tick over the 2 ms target, with no work
    carried over and no job step above 135.2 µs. The suite recorded a 216.8 ms
    queue tick and a 3.9 ms character save hook step. After settling again, tick work
    peaked at 388.2 µs and then 509.5 µs around the post-reload lookups.

Normal exit returned 0. The log showed the mount at startup and no texture refusal.
The 25 captured frames matched the copies pulled after exit. Both channels verified
the restored deployment, original 384 Saved entries, stock pak set and backups.
Sorting the desktop manifest by ordinal path resolved an ordering difference.

**Limits.** An isolated filesystem exercise ran the extracted startup check with
simulated Windows executable paths and build detection. Missing, misplaced and
directory-only packages stopped initialization before engine lookup. A regular file
passed regardless of content. Steam with the pak missing remains untested. A confirmed
room send on this build, real gains mixed with sends, travel or reload with rows
outstanding, cost after collection, the release first tick and other resolutions
remain open. A release still needs its player loader (#139).

### On screen (live, text only)

These historical text fixtures used a separate feed. They establish no behavior
for sends on the pickup page.

**Status:** verified live on Steam 1.53.93354, stock game (mod loader disabled), Offline, on a
disposable copy of #9's fresh save in the prologue's first field, by a Frida probe that made
every call from the game thread. Two windows, 2026-12-28; keyboard only. The rows were fixtures
(layout evidence, not Archipelago output), mounted on an operator command, with no pickup,
grant or notice. The first window's findings are kept below; the retest after them.

*   **Six rows** as [the live window](#the-live-window)'s composed feed, at (80, 160), styled
    from the field indicator's own `WDT_Message.T_Message` (read by reflection, the popup not
    shown): `Hookshot for Alice`, `Queen Iron for Bob`, the 64-character
    `Progressive Bow of Light and Shadow Upgrade for Bartholomew_1234`,
    `Item details pending for Alice`, `Item details pending`, and a sample alternative with the
    game, `Hookshot for Alice (A Link to the Past)`. All were legible on one line each.
*   **Telling them apart.** The long row and both pending rows read differently from the
    others; the row for another game and the row for a Code Vein player look alike, as the
    default text is meant to (the game is in the row's data, and the icon is parked). The text
    stays short for now.
*   **Play and the field menu.** Walking forward with the rows up was normal, and they never
    took focus (sampled every tick). The field menu opened on Stats and closed with its own
    Escape; the rows stayed, but at (80, 160) they lie under the menu's tab bar and icon row,
    which cover part of the long row.
*   **The quit to the title.** The rows stayed on "Press Any Key" and the Online/Offline choice,
    as the feed did. `WDT_TitleMenu_C:OnOpen` fires only after Offline is chosen, so it is too
    late to remove them by. There, `RemoveFromParent` cleared them from the screen, but
    `IsInViewport` read true in the same call, so the probe stopped; whether the widget had
    left the viewport is inconclusive, and the probe's unload did not run.

**The retest** (same save and rows, second window). The probe now follows the field menu and the
flow. It hid the rows at `WDT_FieldMenu_C`'s `OnActivate`, before the menu was drawn, so none
showed over it, and showed them again after `Destruct`. On the quit it removed them on the
first tick the flow left `FieldAsHost` ([engine.md](engine.md), "Loads: the flow"). The removal
was confirmed a tick later, while the widget was still a live object: not in the viewport,
no focus. That was before "Press Any Key", which showed no rows. The probe's unload ran
cleanly. A first attempt at this retest stopped before attaching, because the title had come
up in Online Mode: the pointer was resting over Online.

This is fixture layout only. Nothing in the mod shows the row yet. Not tested: rows from
Archipelago contents after a real pickup, the native notice beside the row, checkpoint travel,
cutscenes, death, a DLL hot reload and a controller.

## What the HUD work should do

These general messages and decisions are separate from the
[shared pickup page](#shared-pickup-page-90-107).

*   A single passive message uses the native popup. It shows over the field menu, holds one
    message at a time and replaces it, so a burst needs a queue on the mod's side. Call it once
    per message: its answer is always false, and a repeated call restarts the box's animation.
    Whether it shows over a pickup prompt is #111's to verify ([pickups.md](pickups.md)).
*   The prologue drops the passive feed. Its [title leak](#the-live-window) still matters
    for connection controls. Remove owned widgets and callbacks on field exit, title return
    and unload. The field indicator lives for the session, so its lifetime cannot signal
    when to remove the controls. Verify that repeated entry never duplicates them.
*   A decision uses `OpenGeneralYesNoDialog`; the result arrives on the caller's
    `DialogListenerInterface`, so no hook on `DialogBase` is needed.

## Open

*   Who supplies a decision's text and receives its result: an existing listener answers with
    its own text (empty here), so the mod needs its own `DialogListenerInterface` implementer
    or another listener whose text it can set.
*   The signal for leaving and entering the field that the feed's mount and removal follow, and
    a live check that removal at the title, at unload and after a DLL hot reload leaves no feed.
*   The feed and the popup next to acquisition dialogs, checkpoint travel, cutscenes and death.
*   Controller input on the dialog and the field menu with the feed up.
*   The [historical text fixtures](#on-screen-live-text-only) left the shared
    page untested. Check a real confirmed send interleaved with pickups, including
    overflow, natural expiry and hot reload (#107, #123).
*   The source of the Archipelago icon's `Texture2D`: no simple supported upload path was
    identified in the inspected build. The [texture package](#a-texture-package-135) route
    loads one through the shipped `GetAsset` path; its open items are listed there (#135).
