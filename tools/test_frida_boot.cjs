// boot.js reports Continue's target slot only when the current save list confirms it, and runs
// Continue once whatever the report says. The expectations come from the native body of
// GetContinueSlotIndex (research/save.md, "Load menu labels"): it returns the list index of the
// entry whose SlotId equals the manager's +0x108, or 0 when none does or the list is empty.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

const source = fs.readFileSync(path.join(__dirname, "frida/boot.js"), "utf8");
const helper = fs.readFileSync(path.join(__dirname, "frida/ue.js"), "utf8");
// EInternalObjectFlags (FUObjectItem+0x08, research/engine.md).
const UNREACHABLE = 1 << 28,
  PENDING_KILL = 1 << 29;

// A flat fake memory: an address is a number, a value is an int32 or another address.
class Pointer {
  constructor(memory, address) {
    this.memory = memory;
    this.address = address;
  }
  add(offset) {
    return new Pointer(this.memory, this.address + offset);
  }
  isNull() {
    return this.address === 0;
  }
  equals(other) {
    return other.address === this.address;
  }
  read() {
    const v = this.memory.get(this.address);
    if (v === undefined) throw new Error(`access violation at ${this.address.toString(16)}`);
    return v;
  }
  readS32() {
    return this.read();
  }
  readU32() {
    return this.read();
  }
  readPointer() {
    return new Pointer(this.memory, this.read());
  }
}

const STEAM = { timeDateStamp: 0x5eb8b83c, sizeOfImage: 0x161e5000 };

// A title screen whose save manager holds `slots` and targets `target`; `index` is what
// GetContinueSlotIndex returns (the native result unless a case overrides it). `managerItem`
// changes the manager's GUObjectArray slot: its InternalIndex, flags, the object the slot holds,
// or an unreadable index.
function boot({
  slots,
  target,
  index,
  build = STEAM,
  entryName = "STR_SaveInfo",
  fail,
  managerItem = {},
  instanceFlags = 0,
}) {
  const memory = new Map();
  const at = (address) => new Pointer(memory, address);
  const image = 0x1000;
  memory.set(image + 0x3c, 0x80);
  memory.set(image + 0x80 + 8, build.timeDateStamp);
  memory.set(image + 0x80 + 0x50, build.sizeOfImage);

  const infosProp = 0x2000,
    innerProp = 0x2100,
    entry = 0x2200;
  memory.set(infosProp + 0x70, innerProp);
  memory.set(innerProp + 0x70, entry);
  memory.set(entry + 0x40, 0x98);
  const instance = 0x3000,
    manager = 0x4000,
    data = 0x5000;
  memory.set(instance + 0x158, manager);
  memory.set(manager + 0x108, target);
  memory.set(manager + 0x118, slots.length ? data : 0);
  memory.set(manager + 0x120, slots.length);
  slots.forEach((slot, i) => memory.set(data + i * 0x98, slot));

  // GUObjectArray: ObjObjects +0x10, NumElements +0x1C, 0x18-byte items (object, flags +8).
  const objectArray = 0x9000,
    items = 0xa000;
  memory.set(objectArray + 0x10, items);
  memory.set(objectArray + 0x1c, 64);
  const item = (object, slot, flags, holder = object) => {
    memory.set(object + 0xc, slot);
    memory.set(items + slot * 0x18, holder);
    memory.set(items + slot * 0x18 + 8, flags);
  };
  item(instance, 5, instanceFlags);
  item(manager, 7, managerItem.flags ?? 0, managerItem.holder);
  if (managerItem.index !== undefined) memory.set(manager + 0xc, managerItem.index);
  if (managerItem.unreadable) memory.delete(manager + 0xc);
  const managerLive = memory.get(manager + 0xc) === 7 && !managerItem.holder;
  const killed = ((managerItem.flags ?? 0) & (UNREACHABLE | PENDING_KILL)) !== 0;
  // The native body returns 0 for a manager it can't use, else the matching row or 0.
  const nativeIndex = managerLive && !killed ? Math.max(0, slots.indexOf(target)) : 0;

  const objects = new Map([
    [infosProp, "SaveInfos"],
    [entry, entryName],
  ]);
  const classes = { AppSaveManager: 0x6000, AppGameInstance: 0x6100 };
  const properties = new Map([
    [classes.AppSaveManager, [{ name: "SaveInfos", type: "ArrayProperty", offset: 0x118 }]],
    [classes.AppGameInstance, [{ name: "SaveManager", type: "ObjectProperty", offset: 0x158 }]],
    [entry, [{ name: "SlotId", type: "IntProperty", offset: 0 }]],
  ]);
  properties.get(classes.AppSaveManager)[0].obj = at(infosProp);
  const kinds = new Map([
    [instance, "AppGameInstance"],
    [manager, "AppSaveManager"],
  ]);

  // ue.js's own isLive, over this memory.
  const real = vm.runInNewContext(`${helper}\nue`, {
    Process: { mainModule: { enumerateRanges: () => [] } },
    SIGNATURES: [],
    uint64: BigInt,
    NativeFunction: function () {},
  });
  real.addresses.guobjectarray = at(objectArray);

  const menu = at(0x7000);
  const log = [];
  const calls = [];
  let tick = null;
  const ue = {
    watch() {},
    seen: (name) => (name === "TitleMenuUIComponent" ? menu : null),
    onTick(fn) {
      tick = fn;
    },
    findClass: (name) => (classes[name] ? at(classes[name]) : null),
    properties: (owner) => properties.get(owner.address) || [],
    objName: (o) => objects.get(o.address) || "",
    isA: (o, cls) => kinds.get(o.address) === cls,
    isLive: real.isLive,
    defaultObject: (name) => at(name === "GameplayStatics" ? 0x8000 : 0x8100),
    callNow(obj, spec) {
      calls.push(spec);
      if (fail === spec) throw new Error(`${spec} failed`);
      switch (spec) {
        case "TitleMenuUIComponent:IsEnableContinue":
          return { ReturnValue: true };
        case "GameplayStatics:GetGameInstance":
          return { ReturnValue: at(instance) };
        case "AppSaveManager:GetContinueSlotIndex":
          return { ReturnValue: index ?? nativeIndex };
        default:
          return {};
      }
    },
  };
  const ctx = {
    ue,
    Process: { mainModule: { base: at(image) } },
    console: { log: (line) => log.push(line) },
    Date,
  };
  vm.runInNewContext(source, ctx);
  ctx.main({});
  for (let i = 0; i < 4; i++) tick();
  return {
    report: log.filter((line) => /Continue (target|would)/.test(line)),
    continues: calls.filter((spec) => spec.endsWith(":RequestContinue")).length,
    afterContinue: calls.slice(calls.lastIndexOf("BP_TitleMenuUIComponent_C:RequestContinue") + 1),
  };
}

// Each case: one reading of the list and the one report line it must give.
const cases = [
  ["the first row", { slots: [0, 1, 2], target: 0 }, /targets slot 0, row 0 /],
  ["a later row", { slots: [0, 1, 2], target: 2 }, /targets slot 2, row 2 /],
  // Sparse: the second row is slot 4, which the old report called "slot 1".
  ["a sparse list", { slots: [1, 4, 7], target: 4 }, /targets slot 4, row 1 /],
  ["a sparse first row", { slots: [3, 5], target: 3 }, /targets slot 3, row 0 /],
  // 0 is also the not-found result: here no row holds the target.
  ["an ambiguous zero", { slots: [1, 4], target: 2 }, /unknown: slot 2 is not in the list/],
  ["an empty list", { slots: [], target: 0 }, /unknown: the save list is empty/],
  ["no target", { slots: [0, 1], target: -1 }, /unknown: no target slot/],
  ["a stale target", { slots: [0, 1], target: 5 }, /unknown: slot 5 is not in the list/],
  // An index naming a different character than the target's row.
  [
    "a different character",
    { slots: [0, 1, 2], target: 1, index: 2 },
    /unknown: slot 1 is row 1, but the index is 2/,
  ],
  ["a duplicate SlotId", { slots: [2, 2], target: 2 }, /unknown: slot 2 is in rows 0, 1/],
  [
    "an unsupported build",
    { slots: [0], target: 0, build: { timeDateStamp: 1, sizeOfImage: 2 } },
    /unknown \(not Steam 1\.53\.93354/,
  ],
  ["a moved entry type", { slots: [0], target: 0, entryName: "Other" }, /unknown \(SaveInfos/],
  [
    "a failed lookup",
    { slots: [0], target: 0, fail: "GameplayStatics:GetGameInstance" },
    /unknown \(GameplayStatics:GetGameInstance failed\)/,
  ],
  [
    "a failed index",
    { slots: [0], target: 0, fail: "AppSaveManager:GetContinueSlotIndex" },
    /unknown \(AppSaveManager:GetContinueSlotIndex failed\)/,
  ],
  // The manager's object must be live before row 0 means anything.
  [
    "a pending-kill manager, target in row 0",
    { slots: [0, 1], target: 0, managerItem: { flags: PENDING_KILL } },
    /unknown \(no live save manager/,
  ],
  [
    "a pending-kill manager, target in row 1",
    { slots: [0, 1], target: 1, managerItem: { flags: PENDING_KILL } },
    /unknown \(no live save manager/,
  ],
  [
    "an unreachable manager",
    { slots: [0], target: 0, managerItem: { flags: UNREACHABLE } },
    /unknown \(no live save manager/,
  ],
  [
    "a manager index past the array",
    { slots: [0], target: 0, managerItem: { index: 64 } },
    /unknown \(no live save manager/,
  ],
  [
    "a negative manager index",
    { slots: [0], target: 0, managerItem: { index: -1 } },
    /unknown \(no live save manager/,
  ],
  [
    "a slot holding another object",
    { slots: [0], target: 0, managerItem: { holder: 0x4100 } },
    /unknown \(no live save manager/,
  ],
  [
    "an unreadable manager index",
    { slots: [0], target: 0, managerItem: { unreadable: true } },
    /unknown \(no live save manager/,
  ],
  [
    "a pending-kill game instance",
    { slots: [0], target: 0, instanceFlags: PENDING_KILL },
    /unknown \(no live AppGameInstance\)/,
  ],
];

for (const [name, fixture, expected] of cases) {
  const run = boot(fixture);
  assert.equal(run.report.length, 1, `${name}: ${run.report}`);
  assert.match(run.report[0], expected, name);
  // The report never changes the dispatch: Continue once, and nothing after it.
  assert.equal(run.continues, 1, `${name}: Continue dispatched ${run.continues} times`);
  assert.deepEqual(run.afterContinue, [], name);
}

// The resolver alone, for what the reader can hand it.
const { continueTarget } = vm.runInNewContext(`${source}\n({ continueTarget })`, {});
assert.match(continueTarget(null, 0, 0).reason, /unreadable/);
assert.match(continueTarget([0], 0, undefined).reason, /index is undefined/);
assert.deepEqual({ ...continueTarget([6, 9], 9, 1) }, { slot: 9, row: 1 });
