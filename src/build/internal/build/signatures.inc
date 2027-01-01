// Copyright 2026 Kyle Bartz
// SPDX-License-Identifier: MIT

// The mod's byte signatures: the one list both the mod (build.cc) and tools/sigscan.py read.
// Findings and how each was found: research/engine.md. Check them without the game with
// `task sigscan` (tools/README.md).
//
// CVAP_SIGNATURE(name, "description", "pattern", offset, resolve)
//   name: a C identifier, the field it is for. description: what the log calls it.
//   pattern: hex bytes, ?? for any byte. It must match exactly once in the exe's executable
//   sections. The address is match + offset (resolve kNone), or the target of the rel32 at
//   match + offset, read as the last field of its instruction (resolve kRip32).
// CVAP_IMPLEMENTATION(name, "Class:Function", "pattern", offset, resolve, within)
//   The C++ function a native UFunction's exec thunk calls, which is what the mod hooks
//   (research/engine.md, "Hooking a native function"). The thunk is found by reflection at run time
//   (UFunction::Func); the pattern is searched only in its first `within` bytes, where it must
//   match exactly once, and is resolved as above, or for a member function (resolve kVtable) as the
//   entry of its class's vtable (the default object's, at run time) at the displacement of the
//   `call` or `jmp qword ptr [reg+disp]` at match + offset (research/engine.md, "Hooking a member
//   function"); the jmp stubs it leads to are followed.
// CVAP_EXPECT(name, "build", rva): where the address was on a build it was checked on, relative
//   to the image base. Sigscan and the live suites use it to check signature results.
// CVAP_THUNK(name, "build", rva): for an implementation, where its thunk was on that build (after
//   Func's jmp stub), for sigscan to search as the mod does.
// CVAP_VTABLE(name, "build", rva): for a member function's implementation, where its class's vtable
//   was on that build (read live from the default object), for sigscan to read the entry.
//
// One macro call per line: sigscan reads them with a regex.

// Steam 1.53.93354. Denuvo re-encoded the bodies in .code, so these differ from signatures for an
// MSVC build of UE 4.18. The first 31 bytes of gnames also match four other lazy-singleton getters.
CVAP_SIGNATURE(gnames, "GNames (FName::GetNames)", "48 83 EC 28 48 8B 05 ?? ?? ?? ?? 48 85 C0 0F 85 ?? ?? ?? ?? 38 05 ?? ?? ?? ?? 48 89 5C 24 20 74 ?? FF 15 ?? ?? ?? ?? 3B 05 ?? ?? ?? ?? 0F 94 D0 84 C0 75 ?? 4C 8D 0D ?? ?? ?? ?? 41 B8 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 4C 8D 0D ?? ?? ?? ?? 41 B8 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? B9 08 04 00 00 E8", 7, kRip32)
CVAP_EXPECT(gnames, "Steam 1.53.93354", 0x42959A8)

CVAP_SIGNATURE(guobjectarray, "GUObjectArray (UObjectBase::AddObject)", "45 31 C0 48 8D 0D ?? ?? ?? ?? 48 89 DA E8 ?? ?? ?? ?? 31 F6", 6, kRip32)
CVAP_EXPECT(guobjectarray, "Steam 1.53.93354", 0x429EC40)

// The body in .code; vtable slot 0x3F holds a jmp stub to it.
CVAP_SIGNATURE(process_event, "UObject::ProcessEvent", "40 55 56 57 41 54 41 55 41 56 41 57 48 81 EC ?? ?? ?? ?? 48 8D 6C 24 ?? 48 89 9D ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 31 E8 48 89 85 ?? ?? ?? ?? 48 63 59 0C", 0, kNone)
CVAP_EXPECT(process_event, "Steam 1.53.93354", 0x9F35790)

// Actor:ReceiveHit wrapper, before its call to the actor's event dispatcher (research/bosses.md, E).
CVAP_SIGNATURE(receive_hit, "Actor:ReceiveHit wrapper", "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 4C 89 74 24 20 55 48 8D 6C 24 D1 48 81 EC F0 00 00 00 4C 89 C7 48 89 D3", 0, kNone)
CVAP_EXPECT(receive_hit, "Steam 1.53.93354", 0x10126B00)

// Implementations. Thunks lie back to back, so `within` stops short of the next one's call.

// AIDataManager:OnPlayerDeath(WorldContextObject, target): the thunk's call to the C++ function,
// after it reads both arguments (match at +0x87, the call at +0x9F through a jmp stub; the thunk is
// 0xB0 bytes).
CVAP_IMPLEMENTATION(on_player_death, "AIDataManager:OnPlayerDeath", "48 8B 54 24 38 48 85 C0 48 8B 4C 24 48 40 0F 95 D7 48 01 C7 48 89 7B 20 E8 ?? ?? ?? ??", 25, kRip32, 0xB0)
CVAP_THUNK(on_player_death, "Steam 1.53.93354", 0x74E3250)
CVAP_EXPECT(on_player_death, "Steam 1.53.93354", 0x6BF2560)

// AppSaveManager:SetGameProgress(Symbol, WorldContextObject, Flag): the call after the thunk loads
// the bool into r8d (match at +0x11B); through the stub 0x7C88B0. SetGameTempProgress's thunk has
// the same bytes, but it lies 0x480 bytes on.
CVAP_IMPLEMENTATION(set_game_progress, "AppSaveManager:SetGameProgress", "48 8B 55 38 48 8D 4D E8 44 0F B6 C7 E8 ?? ?? ?? ??", 13, kRip32, 0x140)
CVAP_THUNK(set_game_progress, "Steam 1.53.93354", 0x76C5390)
CVAP_EXPECT(set_game_progress, "Steam 1.53.93354", 0x6D4FF40)

// AppSaveManager:SetGameProgressInt(Symbol, WorldContextObject, Value): the call after it loads the
// int into r8d (match at +0x10A); through the stub 0x7C8E10.
CVAP_IMPLEMENTATION(set_game_progress_int, "AppSaveManager:SetGameProgressInt", "44 8B 45 28 48 8D 4D E8 48 8B 55 38 E8 ?? ?? ?? ??", 13, kRip32, 0x140)
CVAP_THUNK(set_game_progress_int, "Steam 1.53.93354", 0x76C5640)
CVAP_EXPECT(set_game_progress_int, "Steam 1.53.93354", 0x6D50700)

// ItemComponent:RPCServer_GainItem(ItemArticle, ItemCount), a server RPC: the thunk calls
// _Validate through [rax+0x478], then _Implementation through [rax+0x480] (this match, at +0xD2;
// the call at +0xE2; the thunk is 0xF8 bytes).
CVAP_IMPLEMENTATION(rpc_server_gain_item, "ItemComponent:RPCServer_GainItem", "48 8B 06 48 89 F1 44 8B 44 24 30 48 8B 54 24 38 FF 90 ?? ?? ?? ??", 16, kVtable, 0xF8)
CVAP_THUNK(rpc_server_gain_item, "Steam 1.53.93354", 0x85B2030)
CVAP_VTABLE(rpc_server_gain_item, "Steam 1.53.93354", 0x2CCE598)
CVAP_EXPECT(rpc_server_gain_item, "Steam 1.53.93354", 0x84F6810)

// BCRestorationUIComponent:GetMemoryResidueName: self, hidden FName result, Vestige.
// From research/restorations.md: the thunk body is past a leading jump stub. The call's result
// is copied to ReturnValue.
CVAP_IMPLEMENTATION(get_memory_residue_name, "BCRestorationUIComponent:GetMemoryResidueName", "48 89 7B 20 E8 ?? ?? ?? ?? 48 8B 5C 24 40 48 8B 08 48 89 0E", 5, kRip32, 0x88)
CVAP_THUNK(get_memory_residue_name, "Steam 1.53.93354", 0x7B4ABF0)
CVAP_EXPECT(get_memory_residue_name, "Steam 1.53.93354", 0x7290010)

// BossAreaBase:MulticastGainRewards, a multicast RPC: a tail jump through [rax+0x5F0]
// at +0x18 in the thunk (research/engine.md, "Hooking a member function").
CVAP_IMPLEMENTATION(multicast_gain_rewards, "BossAreaBase:MulticastGainRewards", "48 8B 01 48 FF A0 ?? ?? ?? ??", 3, kVtable, 0x1F)
CVAP_THUNK(multicast_gain_rewards, "Steam 1.53.93354", 0x23A7C90)
CVAP_VTABLE(multicast_gain_rewards, "Steam 1.53.93354", 0x2D06FD0)
CVAP_EXPECT(multicast_gain_rewards, "Steam 1.53.93354", 0x6A0B170)

// FieldTriggerItemBase's virtual override of FieldTriggerBase:ProcessInputButtonEvent.
CVAP_IMPLEMENTATION(pickup_input, "FieldTriggerItemBase:ProcessInputButtonEvent", "48 89 7B 20 48 8B 06 FF 90 ?? ?? ?? ??", 7, kVtable, 0x107)
CVAP_THUNK(pickup_input, "Steam 1.53.93354", 0x849D900)
CVAP_VTABLE(pickup_input, "Steam 1.53.93354", 0x2D1D970)
CVAP_EXPECT(pickup_input, "Steam 1.53.93354", 0x6AF3270)

// The item chest's entry for the same event, read at the same slot of ItemChestBase's vtable: the
// sampled chest's input reached the native event (research/chests.md, "Opening and cancellation").
// The vtable is the one SpawnContents' entry is read from (research/engine.md, "Hooking a member
// function"); its entry at 0x618 was resolved by sigscan on the Steam exe, not yet read live. It is
// not the pickup input's body; it may be one other triggers share.
CVAP_IMPLEMENTATION(chest_input, "ItemChestBase:ProcessInputButtonEvent", "48 89 7B 20 48 8B 06 FF 90 ?? ?? ?? ??", 7, kVtable, 0x107)
CVAP_THUNK(chest_input, "Steam 1.53.93354", 0x849D900)
CVAP_VTABLE(chest_input, "Steam 1.53.93354", 0x2D1E6C0)
CVAP_EXPECT(chest_input, "Steam 1.53.93354", 0x6A1D6D0)

// HoldStateComponent:SetBooldata: the thunk calls the member directly after marshalling the
// persistent bool into r9b. Native pickup code calls this implementation directly too.
CVAP_IMPLEMENTATION(set_hold_bool, "HoldStateComponent:SetBooldata", "48 89 7B 20 41 0F 95 D1 E8 ?? ?? ?? ??", 9, kRip32, 0x110)
CVAP_THUNK(set_hold_bool, "Steam 1.53.93354", 0x84E9CF0)
CVAP_EXPECT(set_hold_bool, "Steam 1.53.93354", 0x6886D40)

// The chest state RPC's second virtual call, after _Validate (research/chests.md).
CVAP_IMPLEMENTATION(set_chest_state, "ChestBase:Server_SetChestState", "48 8B 07 48 89 F9 0F B6 54 24 30 FF 90 ?? ?? ?? ??", 11, kVtable, 0xA6)
CVAP_THUNK(set_chest_state, "Steam 1.53.93354", 0x7E77F10)
CVAP_VTABLE(set_chest_state, "Steam 1.53.93354", 0x2D0A1F0)
CVAP_EXPECT(set_chest_state, "Steam 1.53.93354", 0x6A243E0)

// Resolve the native item chest override, which supplies the spawned item (research/chests.md).
CVAP_IMPLEMENTATION(spawn_chest_contents, "ItemChestBase:SpawnContents", "4C 89 4A 20 48 8B 01 FF 90 ?? ?? ?? ??", 7, kVtable, 0x27)
CVAP_THUNK(spawn_chest_contents, "Steam 1.53.93354", 0x7E7CA40)
CVAP_VTABLE(spawn_chest_contents, "Steam 1.53.93354", 0x2D1E6C0)
CVAP_EXPECT(spawn_chest_contents, "Steam 1.53.93354", 0x6B0D960)

// CharacterHelper:GetItemOrWeaponOrJinkaku(target, ItemArticle, ItemCount, DegenerationType,
// Grind): the thunk's last call, after it stores Grind on the stack (match at +0x14A, the call at
// +0x15E; the thunk is 0x16E bytes). The item input override calls the same body directly for the
// award of a chest's spawned contents (research/chests.md, "Award call").
CVAP_IMPLEMENTATION(award_article, "CharacterHelper:GetItemOrWeaponOrJinkaku", "48 8B 4C 24 40 48 01 C7 8B 44 24 78 48 89 7B 20 89 44 24 20 E8 ?? ?? ?? ??", 21, kRip32, 0x16E)
CVAP_THUNK(award_article, "Steam 1.53.93354", 0x7D56610)
CVAP_EXPECT(award_article, "Steam 1.53.93354", 0x4E3110)

// CharacterHelper:SetBuddy(target, Type): the call after the thunk reads the AActor and the
// ECharacterActionNPCType byte (match at +0x87, the call at +0x9F through the stub 0x50AB90; the
// thunk is 0xB0 bytes, as OnPlayerDeath's). Its exec is CharacterHelper's native table entry, beside
// GetItemOrWeaponOrJinkaku's (research/engine.md, "Hooking a native function").
CVAP_IMPLEMENTATION(set_buddy, "CharacterHelper:SetBuddy", "0F B6 54 24 38 48 85 C0 48 8B 4C 24 48 40 0F 95 D7 48 01 C7 48 89 7B 20 E8 ?? ?? ?? ??", 25, kRip32, 0xB0)
CVAP_THUNK(set_buddy, "Steam 1.53.93354", 0x7DAD610)
CVAP_EXPECT(set_buddy, "Steam 1.53.93354", 0x6189BA0)

// The typed UDataTable row lookup for STR_TradeItemInfo (research/shops.md).
CVAP_SIGNATURE(trade_item_row, "trade item row lookup", "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 41 B1 01 4C 8D 44 24 20 48 89 DA 4C 89 E9 E8 ?? ?? ?? ?? 48 89 C6 48 85 FF 74 ?? 48 89 F9 E8 ?? ?? ?? ?? 48 85 F6", 27, kRip32)
CVAP_EXPECT(trade_item_row, "Steam 1.53.93354", 0x786280)

// ArticleAccessUIComponentBase:BuyItem, after marshaling the two out references and bGift.
CVAP_IMPLEMENTATION(buy_item, "ArticleAccessUIComponentBase:BuyItem", "88 44 24 30 48 89 74 24 28 4C 89 74 24 20 E8 ?? ?? ?? ??", 15, kRip32, 0x1D8)
CVAP_THUNK(buy_item, "Steam 1.53.93354", 0x771E330)
CVAP_EXPECT(buy_item, "Steam 1.53.93354", 0x71B7310)

// The last call in the two-argument save-manager thunks (research/save.md).
CVAP_IMPLEMENTATION(save_character, "AppSaveManager:Save", "40 0F 95 D7 48 01 C7 48 89 7B 20 E8 ?? ?? ?? ?? 48 8B 5C 24 30", 12, kRip32, 0xAD)
CVAP_THUNK(save_character, "Steam 1.53.93354", 0x76C3E90)
CVAP_EXPECT(save_character, "Steam 1.53.93354", 0x6D46ED0)
CVAP_IMPLEMENTATION(save_character_async, "AppSaveManager:SaveASync", "40 0F 95 D7 48 01 C7 48 89 7B 20 E8 ?? ?? ?? ?? 48 8B 5C 24 30", 12, kRip32, 0xAD)
CVAP_THUNK(save_character_async, "Steam 1.53.93354", 0x76C3FB0)
CVAP_EXPECT(save_character_async, "Steam 1.53.93354", 0x6D48210)

// Load resolves SlotId into the active save-manager field before opening GameData (save.md).
CVAP_SIGNATURE(character_slot, "active character slot displacement", "85 FF 78 08 89 BE ?? ?? ?? ?? EB 10 8B 86 ?? ?? ?? ?? 85 C0 78 06 89 86 ?? ?? ?? ?? 44 8B 8E", 6, kNone)
CVAP_EXPECT(character_slot, "Steam 1.53.93354", 0x6D280F9)

// SaveASync publishes its character task after it captures the guarded progress table (save.md).
CVAP_SIGNATURE(character_save_task, "character async save task", "48 89 35 ?? ?? ?? ?? EB 0A 48 89 DE 48 89 1D ?? ?? ?? ?? F6 C3 01 74 ?? 48 8B 8D F8 00 00 00", 3, kRip32)
CVAP_EXPECT(character_save_task, "Steam 1.53.93354", 0x413F990)

// Steam property operations for pickup labels (native-ui.md).
CVAP_SIGNATURE(text_initialize, "initialize a text property", "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 31 DB 48 89 D6 48 89 CF 39 59 30 7E 1E 0F 1F 40 00 89 D8 0F AF 47 34", 0, kNone)
CVAP_EXPECT(text_initialize, "Steam 1.53.93354", 0x9F8D830)
CVAP_SIGNATURE(text_destroy, "destroy a text property", "48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 31 FF 48 89 D5 48 89 CE 39 79 30 7E 54 48 89 5C 24 30 89 F8 0F AF 46 34 48 63 D8 48 8B 5C 2B 08 48 85 DB 74 30 83 C8 FF F0 0F C1 43 08 83 F8 01", 0, kNone)
CVAP_EXPECT(text_destroy, "Steam 1.53.93354", 0x9F771E0)
CVAP_SIGNATURE(property_copy, "copy one property value", "4D 8B D0 4C 8B DA 49 3B D0 74 29 8B 41 38 48 0F BA E0 1E 73 0F 4C 63 41 34 49 8B D2 49 8B CB E9 ?? ?? ?? ?? 48 8B 01 41 B9 01 00 00 00 48 FF A0 98 02 00 00", 0, kNone)
CVAP_EXPECT(property_copy, "Steam 1.53.93354", 0xE96960)
CVAP_SIGNATURE(text_copy, "assign a text property", "45 85 C9 7E 40 48 89 5C 24 10 56 48 83 EC 20 4C 89 C6 48 89 7C 24 30 48 29 D6 44 89 CF 48 89 D3 48 8D 14 1E 48 89 D9 E8 ?? ?? ?? ?? 48 83 C3 18 48 83 EF 01 75 EA", 0, kNone)
CVAP_EXPECT(text_copy, "Steam 1.53.93354", 0x9F74650)
CVAP_SIGNATURE(object_set, "assign an object property", "4C 89 02 C3 CC CC CC CC CC CC CC CC CC CC CC CC", 0, kNone)
CVAP_EXPECT(object_set, "Steam 1.53.93354", 0xEA10B0)

// Steam string property lifetime for Settings drafts, development only (connection-ui.md).
CVAP_SIGNATURE(string_initialize, "initialize a string property", "45 31 D2 45 89 D0 44 39 51 30 7E 22 0F 1F 40 00 44 89 C0 0F AF 41 34 48 98 48 01 D0 74 07 4C 89 10 4C 89 50 08 41 FF C0 44 3B 41 30 7C E2 C3", 0, kNone)
CVAP_EXPECT(string_initialize, "Steam 1.53.93354", 0x9F31FA0)
CVAP_SIGNATURE(string_destroy, "destroy a string property", "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 31 DB 48 89 D6 48 89 CF 39 59 30 7E 22 0F 1F 40 00 89 D8 0F AF 47 34 4C 63 C0 49 8B 0C 30 48 85 C9 74 05 E8 ?? ?? ?? ?? FF C3 3B 5F 30 7C E2", 0, kNone)
CVAP_EXPECT(string_destroy, "Steam 1.53.93354", 0x9C895C0)

// Steam UButton handlers bound by RebuildWidget. Include the exact branch to the multicast
// broadcast in each short body (research/connection-ui.md, "Native source for the adapter").
CVAP_SIGNATURE(button_pressed, "UButton::SlateHandlePressed", "48 81 C1 88 03 00 00 31 D2 E9 82 1E 17 F3", 0, kNone)
CVAP_EXPECT(button_pressed, "Steam 1.53.93354", 0xD292C70)
CVAP_SIGNATURE(button_released, "UButton::SlateHandleReleased", "48 81 C1 98 03 00 00 31 D2 E9 B2 1C 17 F3", 0, kNone)
CVAP_EXPECT(button_released, "Steam 1.53.93354", 0xD292E40)
CVAP_SIGNATURE(button_clicked, "UButton::SlateHandleClicked", "40 53 48 83 EC 20 48 89 D3 48 81 C1 78 03 00 00 31 D2 E8 99 22 17 F3 31 C0 C6 03 01", 0, kNone)
CVAP_EXPECT(button_clicked, "Steam 1.53.93354", 0xD292850)
