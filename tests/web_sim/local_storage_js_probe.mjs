// Runs the actual JavaScript from the two EM_ASM_INT bodies in files.h.
//
// The simulated C++ build replaces those calls with a fake, which proves
// the C++ around them and says nothing about the JavaScript itself. That's
// the trap crash_handler fell into, where a mock hid a call that never
// compiled under real Emscripten. So this pulls the bodies out of the
// header by name, turns $0/$1/$2 into arguments, and executes them against
// a localStorage that behaves like a browser's, quota errors included.

import { readFileSync } from "node:fs";

const root = process.argv[2];
if (!root) {
  console.error("usage: local_storage_js_probe.mjs <afterhours root>");
  process.exit(2);
}
const header = readFileSync(`${root}/src/plugins/files.h`, "utf8");

let checks = 0;
let failures = 0;
function check(ok, what) {
  checks++;
  if (!ok) {
    failures++;
    console.error(`  FAIL: ${what}`);
  }
}

// The body of the EM_ASM_INT inside the named C++ function, brace-matched
// rather than pattern-matched, so reformatting the header can't quietly
// point this at something else.
function jsBody(cppName) {
  const at = header.indexOf(`inline int ${cppName}(`);
  if (at < 0) throw new Error(`files.h has no ${cppName}`);
  const macro = header.indexOf("EM_ASM_INT(", at);
  if (macro < 0) throw new Error(`${cppName} doesn't call EM_ASM_INT`);
  const open = header.indexOf("{", macro);
  let depth = 0;
  let inString = null;
  for (let i = open; i < header.length; i++) {
    const c = header[i];
    if (inString) {
      if (c === "\\") i++;
      else if (c === inString) inString = null;
      continue;
    }
    if (c === '"' || c === "'") inString = c;
    else if (c === "{") depth++;
    else if (c === "}" && --depth === 0) return header.slice(open + 1, i);
  }
  throw new Error(`${cppName}'s EM_ASM_INT body never closes`);
}

const store = new Map();
let refuse = false;
const localStorage = {
  setItem(key, value) {
    if (refuse) throw new Error("QuotaExceededError");
    store.set(String(key), String(value));
  },
  getItem(key) {
    if (refuse) throw new Error("SecurityError");
    return store.has(String(key)) ? store.get(String(key)) : null;
  },
};
const HEAPU8 = new Uint8Array(4096);

// Emscripten passes pointers; the string arguments arrive here as the
// strings themselves, so UTF8ToString is the identity. The output buffer
// is a real offset into HEAPU8, because that's the part worth checking.
function compile(cppName) {
  const body = jsBody(cppName).replace(/\$(\d+)/g, "args[$1]");
  return new Function("localStorage", "UTF8ToString", "HEAPU8", "TextEncoder", "...args", body);
}
const setBody = compile("web_local_storage_set");
const getBody = compile("web_local_storage_get");
const set = (key, value) => setBody(localStorage, (s) => s, HEAPU8, TextEncoder, key, value);
const get = (key, out, capacity) =>
  getBody(localStorage, (s) => s, HEAPU8, TextEncoder, key, out, capacity);

check(get("afterhours:/save/mailboy/settings.json", 0, 0) === -1,
      "a key that isn't there reads as -1, not as an empty file");
check(set("k", "afterhours/v1/text:{\"name\":\"héllo 📬\"}") === 1,
      "a stored value reports success");

const expected = new TextEncoder().encode(store.get("k"));
check(get("k", 0, 0) === expected.length,
      "sizing returns UTF-8 bytes, not UTF-16 code units");
HEAPU8.fill(0);
check(get("k", 128, expected.length) === expected.length,
      "copying returns the same length");
check(new TextDecoder().decode(HEAPU8.slice(128, 128 + expected.length)) === store.get("k"),
      "the bytes in the heap are the stored string, emoji included");
check(HEAPU8[127] === 0 && HEAPU8[128 + expected.length] === 0,
      "and nothing outside the buffer was touched");

HEAPU8.fill(0);
check(get("k", 64, 5) === expected.length,
      "a short buffer still learns the full length, so C++ can retry");
check(HEAPU8.slice(64, 69).every((b, i) => b === expected[i]) && HEAPU8[69] === 0,
      "and only the capacity it offered gets written");

check(set("empty", "") === 1 && get("empty", 0, 0) === 0,
      "an empty value is present with length 0, which isn't the same as missing");

refuse = true;
check(set("k", "too big") === 0, "a quota error comes back as failure, not a throw");
check(get("k", 0, 0) === -1, "and a blocked localStorage reads as nothing stored");
refuse = false;
check(store.get("k").includes("héllo"), "the refused write didn't damage the old value");

console.log(`${checks - failures}/${checks} localStorage JavaScript checks passed`);
process.exit(failures === 0 ? 0 : 1);
