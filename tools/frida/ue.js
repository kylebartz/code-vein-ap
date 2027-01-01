// Engine helper for Frida scripts on Code Vein (UE 4.18, research/engine.md). Not part of the mod:
// for exploring. tools/frida_bundle.py puts it in front of a script, after SIGNATURES (from
// src/build/internal/build/signatures.inc), so the addresses come from the same signatures the
// mod uses.
//
// Layouts are stock UE 4.18 as checked in the live game (research/engine.md); keep them in step
// with that note.

const L = {
  namesPerChunk: 16384,
  namesNum: 0x400,
  nameText: 0x10,
  objObjects: 0x10,
  objNum: 0x1c,
  itemSize: 0x18,
  itemFlags: 0x8,
  objIndex: 0xc,
  objClass: 0x10,
  objName: 0x18,
  objOuter: 0x20,
  fieldNext: 0x28,
  structSuper: 0x30,
  structChildren: 0x38,
  // UFunction: not stock 4.18 after FunctionFlags (no RepOffset before NumParms).
  funcFlags: 0x88,
  funcNumParms: 0x8c,
  funcParmsSize: 0x8e,
  funcReturnOffset: 0x90,
  funcNative: 0xb0,
  enumNames: 0x40,
  propArrayDim: 0x30,
  propElementSize: 0x34,
  propFlags: 0x38,
  propOffset: 0x44,
  // UBoolProperty: FieldSize 0x70, ByteOffset 0x71, ByteMask 0x72, FieldMask 0x73.
  boolByteOffset: 0x71,
  boolFieldMask: 0x73,
};
// A tick function longer than a frame at 60 fps stalls the game visibly; onTick says so.
const SLOW_TICK_MS = 16;
// EInternalObjectFlags: Unreachable, PendingKill.
const SKIP_ITEM_FLAGS = (1 << 28) | (1 << 29);

/* exported ue */
const ue = (() => {
  const main = Process.mainModule;
  const code = main.enumerateRanges("r-x");
  const found = {};
  for (const s of SIGNATURES) {
    const hits = [];
    for (const r of code) hits.push(...Memory.scanSync(r.base, r.size, s.pattern));
    if (hits.length !== 1) throw new Error(`signature ${s.name}: ${hits.length} matches`);
    const at = hits[0].address.add(s.offset);
    found[s.name] = s.resolve === "kRip32" ? at.add(4).add(at.readS32()) : at;
  }
  // exceptions: 'propagate' lets the game's own exception handlers run: with Frida's default
  // ('steal'), some calls failed with "system error" (IsEnableContinue at the title screen).
  const dispatch = new NativeFunction(
    found.process_event,
    "void",
    ["pointer", "pointer", "pointer"],
    { exceptions: "propagate" },
  );

  // The same method name can have different parameter layouts on sibling widgets
  // (research/native-ui.md, stock renderer trial B). Check the actual UClass even
  // when a caller resolved the UFunction and packed its own parameter block.
  function processEvent(obj, fn, params) {
    if (!obj || obj.isNull()) throw new Error("null receiver");
    if (!fn || fn.isNull()) throw new Error("null function");
    const owner = outer(fn);
    if (owner.isNull()) throw new Error("function has no owner");
    for (let c = classOf(obj); !c.isNull(); c = c.add(L.structSuper).readPointer()) {
      if (c.equals(owner)) return dispatch(obj, fn, params);
    }
    throw new Error("function does not belong to this receiver");
  }

  const nameCache = new Map();
  function name(index) {
    let s = nameCache.get(index);
    if (s !== undefined) return s;
    const names = found.gnames.readPointer();
    if (names.isNull() || index < 0 || index >= names.add(L.namesNum).readS32())
      return `<name ${index}>`;
    const entry = names
      .add(8 * Math.floor(index / L.namesPerChunk))
      .readPointer()
      .add(8 * (index % L.namesPerChunk))
      .readPointer();
    const text = entry.add(L.nameText);
    s = entry.readS32() & 1 ? text.readUtf16String() : text.readCString();
    nameCache.set(index, s);
    return s;
  }
  // An FName at `at` (ComparisonIndex, Number) as text.
  function fname(at) {
    const n = at.add(4).readS32();
    return n > 0 ? `${name(at.readS32())}_${n - 1}` : name(at.readS32());
  }
  const objName = (o) => fname(o.add(L.objName));
  const classOf = (o) => o.add(L.objClass).readPointer();
  const className = (o) => objName(classOf(o));
  const outer = (o) => o.add(L.objOuter).readPointer();
  function path(o) {
    const parts = [];
    for (let p = o; !p.isNull(); p = outer(p)) parts.unshift(objName(p));
    return parts.join(".");
  }
  // "Class:Function" for a UFunction (its outer is the class).
  const funcName = (f) => `${objName(outer(f))}:${objName(f)}`;

  function* objects() {
    const array = found.guobjectarray;
    const items = array.add(L.objObjects).readPointer();
    const num = array.add(L.objNum).readS32();
    for (let i = 0; i < num; i++) {
      const item = items.add(i * L.itemSize);
      const o = item.readPointer();
      if (o.isNull() || item.add(L.itemFlags).readS32() & SKIP_ITEM_FLAGS) continue;
      yield o;
    }
  }
  // Whether `o` is a live object: its InternalIndex is within GUObjectArray, that slot holds `o`,
  // and the slot is neither Unreachable nor PendingKill. False on anything unreadable. Reads only.
  function isLive(o) {
    try {
      if (!o || o.isNull()) return false;
      const array = found.guobjectarray;
      const index = o.add(L.objIndex).readS32();
      if (index < 0 || index >= array.add(L.objNum).readS32()) return false;
      const item = array
        .add(L.objObjects)
        .readPointer()
        .add(index * L.itemSize);
      return (
        item.readPointer().equals(o) && (item.add(L.itemFlags).readS32() & SKIP_ITEM_FLAGS) === 0
      );
    } catch {
      return false;
    }
  }
  // Objects whose class is (or derives from) `cls` by name; `filter(o)` narrows further.
  function isA(o, cls) {
    for (let c = classOf(o); !c.isNull(); c = c.add(L.structSuper).readPointer()) {
      if (objName(c) === cls) return true;
    }
    return false;
  }
  function findAll(cls, filter) {
    const out = [];
    for (const o of objects()) if (isA(o, cls) && (!filter || filter(o))) out.push(o);
    return out;
  }
  // A class (UClass or Blueprint class) by name, or null.
  const classCache = new Map();
  function findClass(cls) {
    const hit = classCache.get(cls);
    if (hit) return hit;
    for (const o of objects()) {
      const t = className(o);
      if (
        (t === "Class" ||
          t === "BlueprintGeneratedClass" ||
          t === "WidgetBlueprintGeneratedClass") &&
        objName(o) === cls
      ) {
        classCache.set(cls, o);
        return o;
      }
    }
    return null;
  }
  // The live instances of `cls` and its subclasses, leaving out class default objects. Walks
  // every object (about 486,000 in a level): don't poll it from onTick, where the game waits for
  // it; to follow one object, use watch and seen.
  function instances(cls) {
    const c = findClass(cls);
    if (!c) return [];
    const out = [];
    for (const o of objects()) {
      for (let k = classOf(o); !k.isNull(); k = k.add(L.structSuper).readPointer()) {
        if (k.equals(c)) {
          if (!objName(o).startsWith("Default__")) out.push(o);
          break;
        }
      }
    }
    return out;
  }
  // The class default object of `cls` (where static functions are called).
  // A class's default object, cached: like findAll and instances, the first lookup walks every
  // object, which stalls the game if it runs on the game thread (inside onTick).
  const defaultCache = new Map();
  function defaultObject(cls) {
    if (!defaultCache.has(cls)) {
      defaultCache.set(cls, findAll(cls, (o) => objName(o) === `Default__${cls}`)[0] || null);
    }
    return defaultCache.get(cls);
  }

  const funcCache = new Map();
  // A UFunction by "Class:Function", using the declaring class.
  function findFunction(spec) {
    if (funcCache.has(spec)) return funcCache.get(spec);
    const [cls, fn] = spec.split(":");
    let f = null;
    for (const o of objects()) {
      if (className(o) === "Function" && objName(o) === fn && objName(outer(o)) === cls) {
        f = o;
        break;
      }
    }
    funcCache.set(spec, f);
    return f;
  }
  // The properties of a struct or function: [{name, type, offset, size, flags, obj}].
  function properties(s) {
    const out = [];
    for (
      let p = s.add(L.structChildren).readPointer();
      !p.isNull();
      p = p.add(L.fieldNext).readPointer()
    ) {
      const type = className(p);
      if (!type.endsWith("Property")) continue;
      // A bool's offset is the byte holding its bit (as the mod's ue::properties).
      const byte = type === "BoolProperty" ? p.add(L.boolByteOffset).readU8() : 0;
      out.push({
        name: objName(p),
        type,
        obj: p,
        offset: p.add(L.propOffset).readS32() + byte,
        size: p.add(L.propElementSize).readS32(),
        flags: p.add(L.propFlags).readU64(),
      });
    }
    return out;
  }
  const CPF_Parm = uint64(0x80);

  function writeValue(at, prop, v) {
    switch (prop.type) {
      case "BoolProperty": {
        const mask = prop.obj.add(L.boolFieldMask).readU8();
        const b = at.readU8();
        at.writeU8(v ? b | mask : b & ~mask);
        break;
      }
      case "ByteProperty":
      case "EnumProperty":
        at.writeU8(v);
        break;
      case "IntProperty":
        at.writeS32(v);
        break;
      case "UInt32Property":
        at.writeU32(v);
        break;
      case "FloatProperty":
        at.writeFloat(v);
        break;
      case "ObjectProperty":
      case "ClassProperty":
        at.writePointer(v);
        break;
      default:
        throw new Error(`can't write a ${prop.type} (${prop.name})`);
    }
  }
  function readValue(at, prop) {
    switch (prop.type) {
      case "BoolProperty":
        return (at.readU8() & prop.obj.add(L.boolFieldMask).readU8()) !== 0;
      case "ByteProperty":
      case "EnumProperty":
        return at.readU8();
      case "IntProperty":
        return at.readS32();
      case "UInt32Property":
        return at.readU32();
      case "FloatProperty":
        return at.readFloat();
      case "ObjectProperty":
      case "ClassProperty":
        return at.readPointer();
      case "NameProperty":
        return fname(at);
      default:
        return `<${prop.type}>`;
    }
  }

  // obj.Function(args) through ProcessEvent, right now: only on the game thread (inside onTick).
  // `args` are by parameter name; parameters left out are zero. Returns every parameter by name
  // (ReturnValue and out parameters included).
  function callNow(obj, spec, args = {}) {
    const f = findFunction(spec);
    if (!f) throw new Error(`no function ${spec}`);
    const size = f.add(L.funcParmsSize).readU16();
    const params = Memory.alloc(Math.max(size, 8));
    const props = properties(f).filter((p) => !p.flags.and(CPF_Parm).equals(0));
    for (const k of Object.keys(args)) {
      const p = props.find((q) => q.name === k);
      if (!p) throw new Error(`${spec} has no parameter ${k}`);
      writeValue(params.add(p.offset), p, args[k]);
    }
    processEvent(obj, f, params);
    const out = {};
    for (const p of props) out[p.name] = readValue(params.add(p.offset), p);
    return out;
  }

  // One ProcessEvent hook drives everything that must run on the game thread. It must stay cheap:
  // the game waits for it on every call, and Frida runs all of a script's JavaScript on one thread,
  // so a long loop anywhere in the script (a scan of every object, say) stalls the game too.
  const tickers = [];
  const watched = new Map(); // class name -> latest object seen with that class (or a subclass)
  const classKinds = new Map(); // class pointer -> [watched names it is or derives from]
  let hooked = false;
  function hook() {
    if (hooked) return;
    hooked = true;
    Interceptor.attach(found.process_event, {
      onEnter(args) {
        const o = args[0];
        if (watched.size) {
          const c = classOf(o),
            key = c.toString();
          let kinds = classKinds.get(key);
          if (!kinds) {
            kinds = [];
            for (let k = c; !k.isNull(); k = k.add(L.structSuper).readPointer()) {
              const n = objName(k);
              if (watched.has(n)) kinds.push(n);
            }
            classKinds.set(key, kinds);
          }
          for (const n of kinds) watched.set(n, o);
        }
        const now = Date.now();
        for (const t of tickers.slice()) {
          if (now - t.last < t.every) continue;
          t.last = now;
          try {
            t.fn();
          } catch (e) {
            console.log(`tick: ${e.message}`);
          }
          // The game waits for this: longer than a frame is a hitch the player sees.
          const took = Date.now() - now;
          if (took > SLOW_TICK_MS) console.log(`tick: a tick function took ${took} ms (a hitch)`);
        }
      },
    });
  }
  // Remember the latest object of these classes that ProcessEvent is called on; seen(name) gets it.
  function watch(...classNames) {
    for (const n of classNames) if (!watched.has(n)) watched.set(n, null);
    hook();
  }
  const seen = (n) => watched.get(n) || null;
  // Run fn on the game thread at most every `every` ms (from inside ProcessEvent).
  function onTick(fn, every = 250) {
    tickers.push({ fn, every, last: 0 });
    hook();
  }
  // From Frida's thread: run fn once on the game thread, resolving with its result.
  function onGameThread(fn) {
    return new Promise((resolve, reject) => {
      const t = {
        fn: () => {
          tickers.splice(tickers.indexOf(t), 1);
          try {
            resolve(fn());
          } catch (e) {
            reject(e);
          }
        },
        every: 0,
        last: 0,
      };
      tickers.push(t);
      hook();
    });
  }
  // obj.Function(args) from Frida's thread: queued to the game thread.
  const call = (obj, spec, args = {}) => onGameThread(() => callNow(obj, spec, args));

  return {
    addresses: found,
    layout: L,
    name,
    fname,
    objName,
    className,
    classOf,
    outer,
    path,
    funcName,
    objects,
    isLive,
    isA,
    findAll,
    findClass,
    instances,
    defaultObject,
    findFunction,
    properties,
    readValue,
    writeValue,
    callNow,
    call,
    onTick,
    onGameThread,
    watch,
    seen,
    processEvent,
  };
})();
