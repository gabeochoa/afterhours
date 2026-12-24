// telemetry_js_probe.mjs
// Runs the exact JavaScript inside telemetry_transport.h's EM_ASM blocks.
//
// The web sim's EM_ASM macro is variadic and throws everything away, which is
// the only thing a C++ mock can do with JS that contains commas. Compiling
// the Emscripten arm therefore proves the C++ around the blocks and nothing
// inside them -- not the JS syntax, and not that $0/$1/$2 line up with the
// arguments after them. This probe closes that half: it pulls each block out
// of the header by balancing braces, checks the C++ argument list that
// follows it, then executes the JS with a stub fetch and localStorage.
//
// It's still not a browser. UTF8ToString is the identity here, stringToUTF8
// records what it was handed instead of writing wasm memory, and nothing
// proves a real fetch accepts the options. What it does prove is that the
// code parses, calls what it means to call, and swallows what it means to
// swallow.
//
//   node telemetry_js_probe.mjs <header> <headers-json from the C++ test>

import { readFileSync } from "node:fs";

const [headerPath, headersJson] = process.argv.slice(2);
const source = readFileSync(headerPath, "utf8");

let run = 0;
let passed = 0;
function check(ok, what) {
  run++;
  if (ok) passed++;
  else console.error(`  FAIL: ${what}`);
}

// Every EM_ASM block: the JS between its outer braces, and the C++ arguments
// between those braces and the closing paren.
function emAsmBlocks(text) {
  const blocks = [];
  for (let at = text.indexOf("EM_ASM("); at !== -1;
       at = text.indexOf("EM_ASM(", at + 1)) {
    let i = text.indexOf("{", at);
    const start = i;
    let depth = 0;
    let quote = null;
    for (; i < text.length; i++) {
      const c = text[i];
      if (quote) {
        if (c === "\\") i++;
        else if (c === quote) quote = null;
        continue;
      }
      if (c === '"' || c === "'") quote = c;
      else if (c === "{") depth++;
      else if (c === "}" && --depth === 0) break;
    }
    if (depth !== 0) throw new Error("unbalanced EM_ASM block");
    const js = text.slice(start + 1, i);
    const end = text.indexOf(");", i);
    const args = text
      .slice(i + 1, end)
      .replace(/^\s*,/, "")
      .split(",")
      .map((a) => a.trim())
      .filter(Boolean);
    blocks.push({ js, args });
  }
  return blocks;
}

const blocks = emAsmBlocks(source);
check(blocks.length === 3, `three EM_ASM blocks (found ${blocks.length})`);
const fetchBlock = blocks.find((b) => b.js.includes("fetch("));
const getBlock = blocks.find((b) => b.js.includes("getItem"));
const setBlock = blocks.find((b) => b.js.includes("setItem"));
check(!!fetchBlock && !!getBlock && !!setBlock, "fetch, getItem and setItem");

// The binding between $n and the C++ that follows is invisible to both
// compilers, so it's spelled out here.
check(
  JSON.stringify(fetchBlock.args) ===
    JSON.stringify([
      "request.url.c_str()",
      "request.body.c_str()",
      "headers.c_str()",
    ]),
  `fetch args are url, body, headers (got ${fetchBlock.args})`,
);
check(
  JSON.stringify(getBlock.args) === JSON.stringify(["buf", "key.c_str()"]),
  `getItem args are buf, key (got ${getBlock.args})`,
);
check(
  JSON.stringify(setBlock.args) ===
    JSON.stringify(["cfg.storage_key.c_str()", "id.c_str()"]),
  `setItem args are key, id (got ${setBlock.args})`,
);

// $0 is a legal JS identifier, which is why Emscripten's placeholders can be
// bound as parameters and the block run unmodified.
function runBlock(block, $, globals) {
  const names = Object.keys(globals);
  const fn = new Function("$0", "$1", "$2", ...names, block.js);
  return fn($[0], $[1], $[2], ...names.map((n) => globals[n]));
}
const UTF8ToString = (s) => s;

// --- fetch -----------------------------------------------------------------
{
  const calls = [];
  const globals = {
    UTF8ToString,
    fetch: (url, options) => {
      calls.push({ url, options });
      return Promise.resolve({ ok: true });
    },
    localStorage: {},
    stringToUTF8: () => {},
  };
  const body = '{"game":"testgame","events":[]}';
  runBlock(fetchBlock, ["https://example.invalid/c", body, headersJson], globals);
  check(calls.length === 1, "fetch called once");
  const [call] = calls;
  check(call?.url === "https://example.invalid/c", "$0 is the url");
  check(call?.options.method === "POST", "method is POST");
  check(call?.options.body === body, "$1 is the body, unmodified");
  check(call?.options.keepalive === true, "keepalive, so a quit batch survives");
  // The headers the C++ test actually produced, parsed by the JS that will
  // parse them in a browser.
  check(
    call?.options.headers["Content-Type"] === "application/json",
    "content type survives JSON.parse",
  );
  check(
    call?.options.headers["X-Test-Client"] === 'telemetry "quoted" test',
    `a header needing escapes survives (got ${call?.options.headers["X-Test-Client"]})`,
  );
}

// A rejected fetch and a throwing one both have to stay inside telemetry.
{
  let unhandled = false;
  process.once("unhandledRejection", () => (unhandled = true));
  const base = { UTF8ToString, localStorage: {}, stringToUTF8: () => {} };
  runBlock(fetchBlock, ["u", "b", "{}"], {
    ...base,
    fetch: () => Promise.reject(new Error("offline")),
  });
  let threw = false;
  try {
    runBlock(fetchBlock, ["u", "b", "{}"], {
      ...base,
      fetch: () => {
        throw new Error("no network at all");
      },
    });
    // Malformed headers would throw inside JSON.parse, before fetch.
    runBlock(fetchBlock, ["u", "b", "not json"], {
      ...base,
      fetch: () => Promise.resolve(),
    });
  } catch {
    threw = true;
  }
  check(!threw, "a throwing fetch doesn't reach the game");
  await new Promise((r) => setTimeout(r, 10));
  check(!unhandled, "a rejected fetch isn't an unhandled rejection");
}

// --- localStorage ----------------------------------------------------------
{
  const store = new Map();
  const written = [];
  const globals = {
    UTF8ToString,
    fetch: () => Promise.resolve(),
    localStorage: {
      getItem: (k) => (store.has(k) ? store.get(k) : null),
      setItem: (k, v) => store.set(k, v),
    },
    stringToUTF8: (s, buf, size) => written.push({ s, buf, size }),
  };

  // Nothing stored: the C++ side gets an empty string and mints an id.
  runBlock(getBlock, ["BUF", "testgame_install_id"], globals);
  check(written.length === 1 && written[0].s === "", "a missing key reads as empty");
  check(written[0].buf === "BUF" && written[0].size === 512,
        "written into $0 with the buffer's size");

  const id = "018f2e3a-7b4c-4def-8abc-def012345678";
  runBlock(setBlock, ["testgame_install_id", id], globals);
  check(store.get("testgame_install_id") === id, "setItem stores $1 under $0");
  runBlock(getBlock, ["BUF", "testgame_install_id"], globals);
  check(written.at(-1).s === id, "and the next launch reads it back");

  // Private browsing and a full quota both throw. Neither may stop a game
  // from starting, and the id simply doesn't persist.
  const hostile = {
    ...globals,
    localStorage: {
      getItem: () => {
        throw new Error("denied");
      },
      setItem: () => {
        throw new Error("quota");
      },
    },
  };
  let threw = false;
  try {
    runBlock(getBlock, ["BUF", "k"], hostile);
    runBlock(setBlock, ["k", id], hostile);
  } catch {
    threw = true;
  }
  check(!threw, "a throwing localStorage doesn't reach the game");
}

console.log(`telemetry JS probe: ${passed}/${run} checks passed`);
process.exit(passed === run ? 0 : 1);
