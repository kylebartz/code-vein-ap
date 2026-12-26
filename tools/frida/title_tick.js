// Find a game-thread callback at the title screen before a save loads (research/engine.md,
// "Game thread at the cold title"). Attach at the title screen; it only records, it calls nothing.
//   -P '{}'                               title owners: classes matching "Title"
//   -P '{"owner": "TitleMenu", "rehook": 20000}'
// It hooks ProcessEvent and counts, per thread, the calls on objects whose class matches `owner`
// (default "Title"). For the first call of each per-frame function on such an object (by default
// `ReceiveTick` and `Tick`) it prints a backtrace and, for each frame, the slot of the object's
// vtable whose body is nearest below the return address: the native virtual that dispatched it.
// It also hooks that body (on the first owner's dispatching slot) and the engine's Tick (vtable
// slot 0x4D of the engine object, src/build/build.cc) and prints, every 5 s, each one's calls a
// second, the threads they ran on and the time inside them. After `rehook` ms (default 20000) it
// detaches the body's hook for 5 s and attaches it again, as a hot reload would. Do Continue by
// hand to see the engine's Tick start and the owners' last calls.
//
// One object walk at attach (the engine object), none while hooked. Don't run it with a mod
// build that hooks ProcessEvent or the engine's Tick.
const ENGINE_TICK_SLOT = 0x4d;
const VTABLE_SLOTS = 0x140;
const FRAMES = 12;

/* exported main */
function main(params) {
  const owner = new RegExp(params.owner ?? "Title");
  const perFrame = new RegExp(params.perFrame ?? "^(ReceiveTick|Tick)$");
  const rehookAt = params.rehook ?? 20000;
  const qpc = new NativeFunction(Module.getGlobalExportByName("QueryPerformanceCounter"), "int", [
    "pointer",
  ]);
  const qpfBuf = Memory.alloc(8);
  new NativeFunction(Module.getGlobalExportByName("QueryPerformanceFrequency"), "int", ["pointer"])(
    qpfBuf,
  );
  const ticksPerUs = qpfBuf.readU64().toNumber() / 1e6;
  const qbuf = Memory.alloc(8);
  const nowUs = () => {
    qpc(qbuf);
    return qbuf.readU64().toNumber() / ticksPerUs;
  };
  const t0 = nowUs();
  const ms = () => ((nowUs() - t0) / 1000).toFixed(0);
  const main = Process.mainModule;
  const inMain = (p) => p.compare(main.base) >= 0 && p.compare(main.base.add(main.size)) < 0;
  // The thread that started first: the process's main thread, UE's game thread.
  const mainThread = Process.enumerateThreads()[0].id;

  // A vtable entry is a stub in .xtls that jumps to the body (research/engine.md, "The exe").
  function body(p) {
    for (let i = 0; i < 4 && p.readU8() === 0xe9; i++) p = p.add(5).add(p.add(1).readS32());
    return p;
  }
  const vtableBodies = new Map(); // vtable -> [body per slot]
  function bodiesOf(o) {
    const vt = o.readPointer();
    let b = vtableBodies.get(vt.toString());
    if (!b) {
      b = [];
      for (let i = 0; i < VTABLE_SLOTS; i++) {
        const e = vt.add(8 * i).readPointer();
        b.push(inMain(e) ? body(e) : ptr(0));
      }
      vtableBodies.set(vt.toString(), b);
    }
    return b;
  }
  // The slot whose body starts nearest below `ra` (within 16 KiB), or null.
  function slotFor(bodies, ra) {
    let best = null;
    bodies.forEach((b, i) => {
      if (b.isNull() || b.compare(ra) > 0) return;
      const d = ra.sub(b).toUInt32();
      if (d < 0x4000 && (!best || d < best.d)) best = { slot: i, d, body: b };
    });
    return best;
  }

  // Counters for a hooked native: calls, threads, time inside.
  function counter(name) {
    return { name, calls: 0, threads: new Map(), us: 0, maxUs: 0, first: null, last: null };
  }
  function count(c, tid, us) {
    c.calls++;
    c.threads.set(tid, (c.threads.get(tid) || 0) + 1);
    c.us += us;
    if (us > c.maxUs) c.maxUs = us;
    if (c.first === null) c.first = ms();
    c.last = ms();
  }
  function report(c, secs) {
    const threads = [...c.threads].map(([t, n]) => `${t}${t === mainThread ? "(main)" : ""}:${n}`);
    const mean = c.calls ? (c.us / c.calls).toFixed(1) : "-";
    console.log(
      `  ${c.name}: ${(c.calls / secs).toFixed(1)}/s, ${c.calls} calls, threads ${threads.join(" ") || "-"}, ` +
        `mean ${mean} us, max ${c.maxUs.toFixed(0)} us, first ${c.first} ms, last ${c.last} ms`,
    );
    c.calls = 0;
    c.threads = new Map();
    c.us = 0;
    c.maxUs = 0;
  }
  // The engine object and its Tick, from one walk now (before any hook waits on this thread).
  let engine = null;
  for (const o of ue.objects()) {
    if (ue.className(o) === "AppGameEngine" && !ue.objName(o).startsWith("Default__")) {
      engine = o;
      break;
    }
  }
  if (!engine) throw new Error("no AppGameEngine object yet");
  const engineTickBody = bodiesOf(engine)[ENGINE_TICK_SLOT];
  const engineTick = counter(`engine Tick ${engineTickBody}`);
  let engineStack = false;
  Interceptor.attach(engineTickBody, {
    onEnter() {
      this.t = nowUs();
      if (!engineStack) {
        engineStack = true;
        console.log(`${ms()} engine Tick: first call, thread ${this.threadId}, main ${mainThread}`);
        printStack(this.context, null);
      }
    },
    onLeave() {
      count(engineTick, this.threadId, nowUs() - this.t);
    },
  });
  console.log(`engine ${ue.path(engine)}, Tick body ${engineTickBody}, main thread ${mainThread}`);

  function printStack(context, bodies) {
    const frames = Thread.backtrace(context, Backtracer.FUZZY).slice(0, FRAMES);
    for (const ra of frames) {
      const off = inMain(ra) ? `exe+0x${ra.sub(main.base).toString(16)}` : `${ra}`;
      const s = bodies && inMain(ra) ? slotFor(bodies, ra) : null;
      const slot = s
        ? `  vtable slot 0x${s.slot.toString(16)} body ${s.body} +0x${s.d.toString(16)}`
        : "";
      console.log(`    ${ra} ${off}${slot}`);
    }
    return frames;
  }

  // ProcessEvent: calls on title owners, per function and object, and threads overall.
  const classNames = new Map(); // class -> name
  const funcNames = new Map(); // UFunction -> name
  const owners = new Map(); // "fn obj" -> {fn, obj, calls, threads, first, last}
  const peThreads = new Map();
  const stacked = new Set(); // per-frame function names already backtraced
  let candidate = null; // {obj, slot, body, counter, listener}
  Interceptor.attach(ue.addresses.process_event, {
    onEnter(args) {
      const tid = this.threadId;
      peThreads.set(tid, (peThreads.get(tid) || 0) + 1);
      const o = args[0];
      const c = ue.classOf(o).toString();
      let cls = classNames.get(c);
      if (cls === undefined) {
        cls = ue.className(o);
        classNames.set(c, cls);
      }
      if (!owner.test(cls)) return;
      const f = args[1].toString();
      let fn = funcNames.get(f);
      if (fn === undefined) {
        fn = ue.funcName(args[1]);
        funcNames.set(f, fn);
      }
      const key = `${fn} ${o}`;
      let rec = owners.get(key);
      if (!rec) {
        rec = { fn, cls, obj: o, calls: 0, threads: new Set(), first: ms(), last: 0 };
        owners.set(key, rec);
        console.log(`${rec.first} owner call: ${fn} on ${cls} ${ue.path(o)} thread ${tid}`);
      }
      rec.calls++;
      rec.threads.add(tid);
      rec.last = ms();
      const short = fn.split(":")[1];
      if (!perFrame.test(short) || stacked.has(`${cls} ${short}`)) return;
      stacked.add(`${cls} ${short}`);
      console.log(`${ms()} first ${fn} on ${cls}, thread ${tid}, backtrace:`);
      const bodies = bodiesOf(o);
      const frames = printStack(this.context, bodies);
      if (candidate) return;
      // The dispatching virtual: the first frame (outside ProcessEvent) that a slot's body holds.
      for (const ra of frames) {
        const s = inMain(ra) ? slotFor(bodies, ra) : null;
        if (!s || s.body.equals(ue.addresses.process_event)) continue;
        candidate = { obj: o, slot: s.slot, body: s.body, counter: null, listener: null };
        break;
      }
      if (candidate) setTimeout(() => hookCandidate(false), 0);
    },
  });

  function hookCandidate(again) {
    const c = candidate;
    c.counter = counter(`slot 0x${c.slot.toString(16)} body ${c.body} on ${c.obj}`);
    c.all = counter(`slot 0x${c.slot.toString(16)} body, any object`);
    c.listener = Interceptor.attach(c.body, {
      onEnter(args) {
        this.mine = args[0].equals(c.obj);
        this.t = nowUs();
      },
      onLeave() {
        const us = nowUs() - this.t;
        count(c.all, this.threadId, us);
        if (this.mine) count(c.counter, this.threadId, us);
      },
    });
    console.log(`${ms()} candidate hooked${again ? " again" : ""}: ${c.counter.name}`);
    if (again) return;
    setTimeout(() => {
      c.listener.detach();
      console.log(`${ms()} candidate unhooked (reload)`);
      setTimeout(() => hookCandidate(true), 5000);
    }, rehookAt);
  }

  let last = nowUs();
  setInterval(() => {
    const now = nowUs();
    const secs = (now - last) / 1e6;
    last = now;
    console.log(`-- ${ms()} ms`);
    report(engineTick, secs);
    if (candidate && candidate.counter) {
      report(candidate.counter, secs);
      report(candidate.all, secs);
    }
    const pe = [...peThreads].map(([t, n]) => `${t}${t === mainThread ? "(main)" : ""}:${n}`);
    console.log(`  ProcessEvent threads ${pe.join(" ")}`);
    peThreads.clear();
    for (const r of owners.values()) {
      if (!perFrame.test(r.fn.split(":")[1])) continue;
      console.log(
        `  ${r.fn} on ${r.cls} ${r.obj}: ${r.calls} calls, threads ${[...r.threads]}, last ${r.last} ms`,
      );
    }
  }, 5000);
  console.log(`${ms()} title_tick: hooked, owners /${owner.source}/`);
}
