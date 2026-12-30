# Archipelago chat

Partial (#92, #122). The portable filter accepts typed events and produces a short history
for one attached character. The AP runtime supplies the feed. Only tests drive its portable HUD.

## Which packets count

Checked the game-mod-libs archive pinned in `CMakeLists.txt` at `5aa6765`, its
`archipelago/SPEC.md`, `session.h`, `client.h` and `Session::Impl::OnPrint` in
`archipelago/src/session.cc`. The session preserves the fields below separately from
`parts`. The client passes `PrintJSON` through unfiltered. It offers items through
`PendingItems()` separately.

*   In Archipelago 0.6.8, `MultiServer.py`'s `ClientMessageProcessor.__call__` broadcasts
    `Chat` with team, slot and the raw `message`. This includes commands. The admin handler
    can also broadcast a version of a command. Accept the message from a positive slot on the
    connected team. Reject blank text, leading `!` or `/` even after whitespace, embedded
    controls and malformed UTF-8. Invisible prefixes can hide commands. Reject a marker
    immediately followed by an ASCII letter anywhere in speech, even at the cost of
    filtering wording like `and/or`. A line saying someone sent an item remains speech.
*   In the same version, `NetUtils.py`'s `Hint` emits `receiving`, `item` and `found`
    without a team. Require those fields and a positive finder, receiver and location.
    The finder is `item.player`. Keep the hint when this slot finds or receives the item.
    Reject a conflicting team if present. Retain the IDs for later name resolution.
    A repeated hint stays quiet while the same state remains visible. A change to found
    can appear separately.
*   Ignore other prints, including `ItemSend`, `ItemCheat`, `ServerChat` and command results.
    Use fixed connection statuses. The refusal caption is synthetic. Never forward raw refusal
    details, logs, slot data or formatted parts. Keep binding and rollback decisions outside the feed.
    The filter has no configuration input. It drops URL schemes, a colon followed later by an
    at sign, and common credential
    labels such as password, API key and bearer. It recognizes token assignments with
    `=` or `:` even with spaces or JSON quotes. This can hide innocent speech. A secret
    typed as ordinary prose cannot reliably be identified.

## Local evidence

*   Follow [the confirmed send](pickup-ui.md#outbound-notice-123). `CheckConfirmed` lacks a
    seed. Even a confirmed ID with both names cannot by itself establish a local action.
    `ConfirmOutbound` checks local eligibility and the attached log. `ShowOutbound` consumes
    a ready placement after the bound lookup and `SelectOutboundRow`. Pass that row once
    at consumption. Two separate sends can have identical labels. Chat has no send ledger,
    check queue or pickup popup. If a resolved label fails the text filter, chat keeps
    the confirmation with generic wording for that label alone. This can happen for
    innocent names like `Secret Key` or `Bearer`.
    Pending checks, approach and remote collections stay silent.
*   Follow [acquisition feedback](pickup-ui.md#acquisition-feedback-127). In `delivery.cc`,
    a successful report in `Record` covers both initial delivery and `RepeatReport`.
    Only then pass the outcome with its fixed hold reason or applied status. A held receipt
    may later apply. A matching `PickupsConfirmed` is silent. Keep the existing applied
    catch-up summary, including when index zero is the whole batch. Native notices and
    dialogs stay with the grant.
*   Repeated outcomes within history use the receipt index. A Found hold without an index
    can match its indexed retry by finder, positive location and item. This comparison only
    shapes visible history. The library decides what to grant. A missing Seal and confirmed
    goal have synthetic inputs. A queued goal alone cannot confirm completion.

## Portable fixture

Run `build/native/tests/test_ap --source-file='*chat_feed_test.cc'` after building the
native test target. The fixture uses the pinned event types and a supplied monotonic time.
For the red run, an observer that appended connected for every event and ignored all local
inputs failed all eleven cases.
Two more cases exposed an Arabic letter mark hiding an admin command and spaced or
colon-delimited token assignments in player speech. The filter now rejects those inputs.
A further case exposed commands after a soft hyphen, combining grapheme joiner, variation
selector or language tag. All four inputs added a line before the command check changed.
A copied JSON token and four other credential examples also entered history before
normalizing labels. The fixture checks that each leaves the connection entry alone.
Two consumed rows with rejected labels initially produced zero entries. The regression
case checks both remain visible with the safe half of each label pair unchanged.
Four invisible lines could exhaust the quota before visible speech arrived. Check
`Default_Ignorable_Code_Point` with Node's Unicode 17.0 property escape over code points
0 through 0x10FFFF. Skip those characters and the blank braille cell in the prefix check.
Keep variation selectors in the displayed text.
A scheme-less endpoint exposed user info until the filter checked it before folding labels.
An at sign just beyond byte 256 left a credential visible in speech and both send labels.
Withhold truncated text containing a colon because the endpoint may continue past the cut.
The native ASan and UBSan run passed all 18 cases and 146 assertions.

The prototype accepts four room messages per one-second window and keeps up to eight
among 32 entries. The burst test sends 1,000 messages at one instant. Four enter history.
Later messages replace old room traffic first. A full history of local events gives up
its oldest entry for new speech. Local events can evict the oldest entry at capacity.
Each speech or outbound label retains up to 256 UTF-8 bytes on a code point boundary.
The tests split two-, three- and four-byte characters at the limit. Reset clears the
history, connection and quota even when the next attachment has the same slot.

## Passive field HUD trial

Portable only (#92, #122). The [Steam 1.53.93354 trial](native-ui.md#the-live-window)
showed three native lines with no sampled focus, but the viewport widget overlapped
shortcuts and persisted on the title. Use one composed UMG `UIBase` with a
`VerticalBox` of plain `TextBlock` children, styled from `WDT_Message_C.T_Message`.
Keep the root `HitTestInvisible` (Steam SDK `ESlateVisibility`). Leave pickup notices,
icons, dialogs and the right-hand stack with their native owners. The dedicated
Archipelago menu owns history navigation, input, settings and decisions. No stock
renderer B, extra popup, focus changes or widget calls in this trial.

`ChatHud::Update` reads one feed on one thread. Supply monotonic time and every
visibility transition. Each accepted entry has an increasing ID within a generation.
When the feed evicts a room entry in the middle, the surviving IDs move with their
entries. Reset advances the generation even if the next slot and contents match.
Use the same feed across resets. A snapshot from an earlier generation yields no
rows after the presenter sees the reset. The caller must reject stale packets before
they enter the feed.

Each read scans back through at most 32 retained entries to the last seen ID.
Only the unseen suffix can start new lines. Entries already evicted are lost to
presentation. No queue drains later. Up to three lines survive, including at most
two room lines. Each gets six seconds at full opacity and a two-second linear fade
from its first presentation, independent of later appends. These are trial values.
Speech and hints clip at 72 UTF-16 units. The two send labels get separate budgets.
Clipping preserves surrogate pairs. Glyph coverage, grapheme clusters, actual widths,
wrapping and contrast still need review in game.

Numeric item, player and location IDs are prototype placeholders. Deployment requires
player-facing names resolved against the current attachment and game, with filtered
labels and safe wording when a name is unavailable. Name updates must never count
as new messages.

A long obstruction pauses existing rows and admits new ones within the same limits.
On the first clear frame, surviving older lines resume at their previous opacity
and new lines appear at full opacity. Hidden or absent instead clears the rows.
The first clear frame after either is empty, even if a menu intervenes. A regression
test showed two hidden messages leaking through an intervening obstruction before
suppression lasted all the way to clear.

### AP handoff

Checked offline with the pinned client and the in-process test server. `Saves::chat`
belongs to one attachment under the existing mutex. `PollOnGameThread` dispatches
one event per step. The room must pass all of these gates.

*   Every `Connected` closes the previous route before evaluation. Require a newer
    session-local connection ID, a nonnegative team and positive AP slot. Reuse
    `OnConnected`'s binding read to verify the bound seed and AP slot. Require the
    configured room kind and either the exact rig or compatible generated slot data.
    The handshake following a declined proposal cannot open chat.
*   Require the current request, eligible attachment, readable log, unblocked snapshot
    and settled Offline field with the same native character slot and quiet session.
    Recheck field readiness at dispatch. A failed gate closes the route until a new
    accepted handshake. A proposal, binding problem or refusal closes it too.
    Retired event buffers and diagnostics never enter the feed.
*   A disconnect preserves history and room quota. Local connection changes invalidate
    buffered batches, including those captured during binding. The highest observed
    handshake ID persists across character changes on that client. A replacement client
    starts its own sequence. `ResetDelivery` clears history on detach, deferred departure
    and shutdown. A failed disconnect that discards the client also clears it.

**Travel and recovery.** A tick outside the settled field closes room speech under
the attachment lock even when no event job is pending. Travel keeps the history,
local outcomes and socket. An empty poll cannot establish continuity. On a persistent
socket, speech may stay off until another accepted handshake. No automatic reconnect
is requested for chat. Decide how players recover room speech before mounting the HUD.
The existing chat gates check safety at dispatch. A busy interval entirely between
observations is undetectable. This is no guarantee of continuous safety.

**Limit of attribution.** In the pinned library, `Client::Impl::OnSlotConnected`
can emit a retiring handshake. `Connected` has a session-local ID. `PrintJSON` and
`Refused` carry no such ID. The client exposes connection status without the session's
current ID. Dispatch order after an accepted handshake is the presentation boundary.
An unseen supersession in the same room can leave a print whose socket of origin
cannot be established. Suppress unattributable refusal text and status. No chat input
can authorize a check, grant, binding, reconnect or decision.

`ShowOutbound` hands off one resolved row at consumption, before the notice attempt.
`Record` hands off successful reports, including a repeat after a failed report.
Applied catch-up uses the existing count exchange in `SummarizeCatchUp`. These local
outcomes can arrive offline. Presentation runs inside its own error boundary. It adds
no client polls, scheduled jobs, name lookups or binding copies for speech. History
work stays within 32 entries and text filtering within 256 retained bytes per field.

Run `build/native/tests/test_ap --test-case='chat handoff*'`. The test reads the feed
under the same lock. No reader ships. An empty baseline failed ten cases with 23
missing output or generation assertions. Removing the request and binding checks
admitted a buffered handshake after a manual disconnect and speech from the wrong
seed. The one-shot notice failure left one report,
no grants and no retry after replay. The pinned test client's Found evidence failure
kept the snapshot blocked until the repeated report succeeded without another grant.
The matching receipt stayed silent. Tests inject typed handshake IDs at dispatch to
exercise stale IDs that a normal server cannot choose. A silent travel tick originally
allowed a line through before the next handshake. The regression keeps the earlier
line, drops the unattributed one and accepts fresh speech once without replay.

### Native work still held

*   The field owner must supply visibility and clearance. Pause behind menus,
    dialogs, cutscenes or uncertain obstruction. Suppress on HUD hide. On travel
    or leaving settled `FieldAsHost`, remove the widget with `RemoveFromParent`
    and report absence. Consume unseen entries through the transition back to
    clear. Recreate at most one widget. Remove before title, unload and reload,
    invalidate deferred work and reset the feed at `Detach`. No widget reference
    may survive its owner. Scheduling, cost and cleanup remain unverified.

Run `build/native/tests/test_ap --source-file='*chat_*test.cc'`. An empty presenter
failed the first twelve HUD cases while the eighteen feed cases passed. Two further
cases failed with a count-only cursor and a clock that advanced under obstruction.
The former revived a local line after room eviction. The latter lost a fading line
during a ten-minute menu hold. The fixtures use
handwritten expectations and supplied times, including identical sends at capacity,
middle eviction, hidden bursts, same-content refill and an old attachment snapshot.

## Open

*   Resolve names and check error wording before showing the feed.
    Replay after history eviction relies on the existing confirmation and delivery paths.
    The filter cannot identify an old attachment from a bare packet.
*   Study the Lies of P reference. Start with the [native UMG findings](native-ui.md#what-the-hud-work-should-do)
    on Steam 1.53.93354. Measure cost, wrapping, colors, fade, scrollback, keyboard and
    controller focus, text entry and dismissal. Check placement beside menu shortcuts,
    pickup notices and acquisition dialogs.
*   Exercise a generated room on a disposable Offline save. Check held delivery and retry,
    reconnect, remote replay, bursts and delayed names. Verify removal at field exit,
    title and unload, a single feed after travel and hot reload, and save restoration.
