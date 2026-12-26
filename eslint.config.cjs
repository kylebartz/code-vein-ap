// ESLint's recommended rules for the Frida scripts in tools/frida/ (docs/standards/style.md), run
// by task lint. The set is built from the rules ESLint marks recommended, which is what its
// @eslint/js package exports; the dev shell's eslint doesn't ship that package (task lint puts
// eslint's own modules on NODE_PATH for this require).
const { builtinRules } = require("eslint/use-at-your-own-risk");

const recommended = Object.fromEntries(
  [...builtinRules]
    .filter(([, rule]) => rule.meta?.docs?.recommended)
    .map(([name]) => [name, "error"]),
);

// What Frida gives a script (https://frida.re/docs/javascript-api/), and what
// tools/frida_bundle.py puts in front of one: SIGNATURES, and ue.js's helpers (ue). The bundle's
// footer calls the script's main, which each script marks /* exported main */.
const frida = Object.fromEntries(
  [
    "Process",
    "Module",
    "Memory",
    "NativePointer",
    "NativeFunction",
    "NativeCallback",
    "Interceptor",
    "Thread",
    "Backtracer",
    "ptr",
    "NULL",
    "int64",
    "uint64",
    "send",
    "recv",
    "rpc",
    "hexdump",
    "console",
    "setTimeout",
    "clearTimeout",
    "setInterval",
    "clearInterval",
    "SIGNATURES",
    "ue",
  ].map((name) => [name, "readonly"]),
);

module.exports = [
  {
    files: ["tools/frida/**/*.js"],
    languageOptions: { ecmaVersion: 2022, sourceType: "script", globals: frida },
    rules: recommended,
  },
  {
    // ue.js defines ue (/* exported ue */) rather than using it.
    files: ["tools/frida/ue.js"],
    languageOptions: { globals: { ...frida, ue: "off" } },
  },
];
