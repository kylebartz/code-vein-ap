// Log the game's ProcessEvent calls (Blueprint and native UFunctions called through the engine)
// while you do something, to see which functions it runs: picking up an item, opening a chest,
// resting, a menu.
//   -P '{}'                                    everything except per-frame noise
//   -P '{"match": "Item|Chest"}'               only Class:Function names matching the regex
//   -P '{"skip": "UI|Widget", "repeat": 0}'    also leave these out, and print every call (not
//                                              one per 2 s)
//   -P '{"baseline": 0}'                       don't learn a baseline (see below)
// Baseline: for the first `baseline` ms (default 3000) nothing is printed; every function called
// then is taken as background and left out afterwards. Attach, wait for "baseline learned", then
// do the thing: what's printed is what it called.
// Each line: milliseconds since attach, Class:Function, and the object's class and name. A call
// repeated on the same object within `repeat` ms (default 2000) is counted, not printed again.
//
// While attached this hooks ProcessEvent itself: don't run it while a mod build that hooks
// ProcessEvent is being hot-reloaded.
const NOISE =
  /Tick|Animation|AnimGraph|EvaluateGraphExposedInputs|UpdateFunc|BlueprintPostEvaluate|SetColorAndOpacity|SetRender|SetOpacity|SetVisibility|GetVisibility|BlueprintUpdateCamera|BlueprintModifyCamera|ReadyToEndMatch|ExecuteUbergraph_WDT_|Get[A-Z]\w*$|Is[A-Z]\w*$|Can[A-Z]\w*$/;

/* exported main */
function main(params) {
  const match = params.match ? new RegExp(params.match) : null;
  const skip = params.skip ? new RegExp(params.skip) : null;
  const repeat = params.repeat ?? 2000;
  const baseline = params.baseline ?? 3000;
  let learning = baseline > 0;
  const t0 = Date.now();
  const fnInfo = new Map(); // UFunction -> {name, show}
  const last = new Map(); // "fn obj" -> [time, count]
  let total = 0,
    shown = 0;

  Interceptor.attach(ue.addresses.process_event, {
    onEnter(args) {
      total++;
      const f = args[1];
      const key = f.toString();
      let info = fnInfo.get(key);
      if (!info) {
        const name = ue.funcName(f);
        const show =
          !learning &&
          !NOISE.test(name) &&
          (!match || match.test(name)) &&
          (!skip || !skip.test(name));
        info = { name, show };
        fnInfo.set(key, info);
      }
      if (!info.show) return;
      const now = Date.now() - t0;
      const k = `${key} ${args[0]}`;
      const seen = last.get(k);
      if (seen && now - seen[0] < repeat) {
        seen[1]++;
        return;
      }
      const more = seen && seen[1] ? ` (+${seen[1]} since)` : "";
      last.set(k, [now, 0]);
      shown++;
      console.log(
        `${String(now).padStart(7)} ${info.name}  on ${ue.className(args[0])} ${ue.objName(args[0])}${more}`,
      );
    },
  });
  if (learning) {
    setTimeout(() => {
      learning = false;
      console.log(`-- baseline learned: ${fnInfo.size} functions left out`);
    }, baseline);
  }
  setInterval(
    () => console.log(`-- ${total} calls, ${shown} shown, ${fnInfo.size} functions seen`),
    10000,
  );
  console.log("tracing ProcessEvent");
}
