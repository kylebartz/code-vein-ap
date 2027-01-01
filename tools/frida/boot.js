// From game start to a loaded save without touching the menus: closes the logo screen, chooses
// Offline and Continues (the most recent save; restore a save set first to choose which). The
// same calls the menus make; the co-op mod's auto_continue (research/prior-art.md) found the path.
// AppSaveManager:Load alone is not enough: Load(1) at the title played the new-game intro.
//   -P '{}'                 Offline, then Continue
//   -P '{"online": true}'   Online instead. Don't, with a mod or Frida attached (AGENTS.md).
// Attach as soon as the game process exists. Prints "in the world" once the player character
// receives calls; gives up after 120 s. Before Continue it prints the slot Continue targets, or
// "unknown" when it can't confirm one (research/save.md, "Load menu labels"); that report only
// reads, and Continue runs whatever it says.

// Where the Continue target is (research/save.md, "Load menu labels"): the static body of
// GetContinueSlotIndex on Steam 1.53.93354 takes AppGameInstance.SaveManager (0 if that object is
// pending kill), compares each SaveInfos entry's SlotId (+0, stride 0x98) with the manager's
// unreflected int32 at +0x108, and returns the matching list index, or 0. Only that build is
// known: the PE header as in src/build/build.cc's kBuilds.
const CONTINUE_LAYOUT = {
  build: { timeDateStamp: 0x5eb8b83c, sizeOfImage: 0x161e5000 },
  target: 0x108,
  saveInfos: 0x118,
  entrySize: 0x98,
  // UE 4.18 as checked live (research/engine.md): UArrayProperty::Inner and UStructProperty's
  // Struct follow UProperty's 0x70 bytes; UStruct::PropertiesSize at +0x40.
  propertyInner: 0x70,
  structSize: 0x40,
  // More rows than this means the array header was misread.
  maxEntries: 1000,
};

// The row Continue loads, from one reading of the list: `slots` the SlotIds in list order (null
// when unreadable), `target` the manager's Continue slot and `index` GetContinueSlotIndex's
// result. A slot only when exactly one row holds the target and the index names that row: 0 is
// also the native not-found result.
function continueTarget(slots, target, index) {
  if (!Array.isArray(slots)) return { reason: "the save list is unreadable" };
  if (slots.length === 0) return { reason: "the save list is empty" };
  if (!Number.isInteger(target) || target < 0) return { reason: `no target slot (${target})` };
  const rows = [];
  slots.forEach((slot, row) => slot === target && rows.push(row));
  if (rows.length === 0) return { reason: `slot ${target} is not in the list` };
  if (rows.length > 1) return { reason: `slot ${target} is in rows ${rows.join(", ")}` };
  if (index !== rows[0]) {
    return { reason: `slot ${target} is row ${rows[0]}, but the index is ${index}` };
  }
  return { slot: target, row: rows[0] };
}

// Reads what continueTarget needs, checking the layout against reflection first. Throws on
// anything it can't confirm.
function readContinueState(menu) {
  const L = CONTINUE_LAYOUT;
  const image = Process.mainModule.base;
  const pe = image.add(image.add(0x3c).readU32());
  if (
    pe.add(8).readU32() !== L.build.timeDateStamp ||
    pe.add(0x50).readU32() !== L.build.sizeOfImage
  ) {
    throw new Error("not Steam 1.53.93354, the only build whose layout is known");
  }

  const prop = (owner, name) => {
    const cls = typeof owner === "string" ? ue.findClass(owner) : owner;
    const p = cls && ue.properties(cls).find((q) => q.name === name);
    if (!p) throw new Error(`no property ${name}`);
    return p;
  };
  const infos = prop("AppSaveManager", "SaveInfos");
  if (infos.type !== "ArrayProperty" || infos.offset !== L.saveInfos) {
    throw new Error(`SaveInfos is a ${infos.type} at ${infos.offset}`);
  }
  const entry = infos.obj.add(L.propertyInner).readPointer().add(L.propertyInner).readPointer();
  if (ue.objName(entry) !== "STR_SaveInfo" || entry.add(L.structSize).readS32() !== L.entrySize) {
    throw new Error("SaveInfos does not hold 0x98-byte STR_SaveInfo entries");
  }
  const slotId = prop(entry, "SlotId");
  if (slotId.type !== "IntProperty" || slotId.offset !== 0) throw new Error("SlotId moved");

  const statics = ue.defaultObject("GameplayStatics");
  const instance = ue.callNow(statics, "GameplayStatics:GetGameInstance", {
    WorldContextObject: menu,
  }).ReturnValue;
  if (!ue.isLive(instance) || !ue.isA(instance, "AppGameInstance")) {
    throw new Error("no live AppGameInstance");
  }
  // The native lookup returns 0 for a pending-kill manager: row 0 would then mean no target.
  const manager = instance.add(prop("AppGameInstance", "SaveManager").offset).readPointer();
  if (!ue.isLive(manager) || !ue.isA(manager, "AppSaveManager")) {
    throw new Error("no live save manager (missing, unreachable or pending kill)");
  }

  // The list, the target and the index in one game-thread tick: one reading of the list.
  const num = manager.add(L.saveInfos + 8).readS32();
  if (num < 0 || num > L.maxEntries) throw new Error(`SaveInfos has ${num} entries`);
  const data = manager.add(L.saveInfos).readPointer();
  if (num > 0 && data.isNull()) throw new Error("SaveInfos has entries but no data");
  const slots = [];
  for (let i = 0; i < num; i++) slots.push(data.add(i * L.entrySize).readS32());
  const target = manager.add(L.target).readS32();
  const index = ue.callNow(
    ue.defaultObject("AppSaveManager"),
    "AppSaveManager:GetContinueSlotIndex",
    {
      WorldContextObject: menu,
    },
  ).ReturnValue;
  return { slots, target, index };
}

// One line on Continue's target; never throws.
function describeContinue(menu) {
  let state;
  try {
    state = readContinueState(menu);
  } catch (e) {
    return `boot: Continue target unknown (${e.message})`;
  }
  const { slots, target, index } = state;
  const found = continueTarget(slots, target, index);
  const seen = `list [${slots.join(", ")}], index ${index}`;
  return found.slot === undefined
    ? `boot: Continue target unknown: ${found.reason} (${seen})`
    : `boot: Continue targets slot ${found.slot}, row ${found.row} (${seen})`;
}

/* exported main */
function main(params) {
  const mode = params.online ? 0 : 1; // EAppNetworkMode: Online 0, Offline 1
  const t0 = Date.now();
  const secs = () => ((Date.now() - t0) / 1000).toFixed(1);
  let state = "title",
    creditClosed = false,
    decidedAt = 0,
    done = false;

  ue.watch("TitleCreditUIComponent", "TitleMenuUIComponent", "BP_Player_C");
  console.log("boot: waiting for the title screen");
  ue.onTick(() => {
    if (done) return;
    if (ue.seen("BP_Player_C")) {
      done = true;
      return console.log(`boot: in the world ${secs()} s after attaching`);
    }
    if (Date.now() - t0 > 120000) {
      done = true;
      return console.log(`boot: not in the world after 120 s (state ${state}), giving up`);
    }
    const credit = ue.seen("TitleCreditUIComponent");
    if (credit && !creditClosed) {
      creditClosed = true;
      ue.callNow(credit, "BaseUIComponent:Close", { bAborted: false, bForced: true });
      console.log(`boot: logo screen closed at ${secs()} s`);
    }
    const menu = ue.seen("TitleMenuUIComponent");
    if (!menu) return;
    // Press Any Key resets the network mode, so decide again if nothing loads within 10 s.
    if (state === "title" || (state === "decided" && Date.now() - decidedAt > 10000)) {
      ue.callNow(menu, "TitleMenuUIComponent:SetSelectedAppNetworkMode", { InMode: mode });
      ue.callNow(menu, "TitleMenuUIComponent:RequestAppNetworkModeDecision");
      state = "decided";
      decidedAt = Date.now();
      return console.log(`boot: ${mode ? "Offline" : "Online"} chosen at ${secs()} s`);
    }
    if (
      state === "decided" &&
      ue.callNow(menu, "TitleMenuUIComponent:IsEnableContinue").ReturnValue
    ) {
      console.log(describeContinue(menu));
      ue.callNow(menu, "BP_TitleMenuUIComponent_C:RequestContinue");
      console.log(`boot: Continue at ${secs()} s`);
      state = "loading";
    }
  }, 500);
}
