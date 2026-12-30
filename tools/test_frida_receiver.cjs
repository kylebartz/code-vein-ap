// The probe must refuse a function from a sibling widget before calling the game.
// Both widgets have SetColorAndOpacity, with different parameter layouts.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

const calls = [];
const ctx = {
  Process: { mainModule: { enumerateRanges: () => [] } },
  SIGNATURES: [],
  uint64: BigInt,
  NativeFunction: function () {
    return (...args) => calls.push(args);
  },
};
const helper = fs.readFileSync(path.join(__dirname, "frida/ue.js"), "utf8");
const ue = vm.runInNewContext(helper + "\nue", ctx);
const { objClass, objOuter, structSuper } = ue.layout;
const nil = { isNull: () => true };
function pointer(fields) {
  return {
    equals(other) {
      return this === other;
    },
    isNull: () => false,
    add(offset) {
      return { readPointer: () => fields[offset] ?? nil };
    },
  };
}
const widget = pointer({});
const text = pointer({ [structSuper]: widget });
const image = pointer({ [structSuper]: widget });
const label = pointer({ [objClass]: text });
const icon = pointer({ [objClass]: image });
const textColor = pointer({ [objOuter]: text });
const imageColor = pointer({ [objOuter]: image });
const visibility = pointer({ [objOuter]: widget });
const params = {};
ue.processEvent(label, textColor, params);
ue.processEvent(icon, imageColor, params);
ue.processEvent(label, visibility, params);
assert.deepEqual(calls, [
  [label, textColor, params],
  [icon, imageColor, params],
  [label, visibility, params],
]);
assert.throws(() => ue.processEvent(label, imageColor, params), /receiver/);
assert.throws(() => ue.processEvent(icon, textColor, params), /receiver/);
assert.throws(() => ue.processEvent(nil, textColor, params), /receiver/);
assert.throws(() => ue.processEvent(label, nil, params), /function/);
assert.throws(() => ue.processEvent(label, pointer({}), params), /owner/);
assert.equal(calls.length, 3);
