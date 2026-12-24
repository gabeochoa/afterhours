// Real EM_ASM bodies against granted, itch.io-refused, and missing clipboard APIs.

import { readFileSync } from "node:fs";

const root = process.argv[2];
if (!root) {
  console.error("usage: clipboard_js_probe.mjs <afterhours root>");
  process.exit(2);
}
// Comments first: an apostrophe would look like a JS string.
const header = readFileSync(`${root}/src/plugins/clipboard.h`, "utf8")
  .replace(/\/\/.*$/gm, "");

let checks = 0;
let failures = 0;
function check(ok, what) {
  checks++;
  if (!ok) {
    failures++;
    console.error(`  FAIL: ${what}`);
  }
}

function jsBody(cppName) {
  // The definition, not the sim declaration.
  const at = header.search(new RegExp(`inline (void|int) ${cppName}\\(`));
  if (at < 0) throw new Error(`clipboard.h has no ${cppName}`);
  const macro = header.slice(at).search(/EM_ASM(_INT)?\(/);
  if (macro < 0) throw new Error(`${cppName} doesn't call EM_ASM`);
  const open = header.indexOf("{", at + macro);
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
  throw new Error(`${cppName}'s EM_ASM body never closes`);
}

// A fresh page per scenario; globalThis holds the cache.
function page({ clipboard } = {}) {
  const listeners = {};
  const canvas = { id: "canvas", focusCount: 0, focus() { this.focusCount++; page_.document.activeElement = this; } };
  const created = [];
  const page_ = {
    globalThis: {},
    HEAPU8: new Uint8Array(4096),
    canvas,
    created,
    copied: [],
    navigator: clipboard === undefined ? {} : { clipboard },
    window: {
      addEventListener(type, fn) { (listeners[type] ??= []).push(fn); },
    },
    listeners,
    document: {
      activeElement: canvas,
      body: {
        children: [],
        appendChild(el) { this.children.push(el); },
        removeChild(el) { this.children = this.children.filter((c) => c !== el); },
      },
      getElementById: (id) => (id === "canvas" ? canvas : null),
      createElement(tag) {
        const el = {
          tag, value: "", readOnly: false, style: {}, selected: false,
          focus() { page_.document.activeElement = this; },
          select() { this.selected = true; },
          setSelectionRange(a, b) { this.selection = [a, b]; },
        };
        created.push(el);
        return el;
      },
      execCommand(command) {
        page_.copied.push({ command, value: page_.document.activeElement?.value });
        return true;
      },
    },
  };
  page_.run = (cppName, ...args) => {
    const body = jsBody(cppName).replace(/\$(\d+)/g, "args[$1]");
    return new Function(
      "globalThis", "window", "document", "navigator", "UTF8ToString",
      "HEAPU8", "TextEncoder", "...args", body)(
      page_.globalThis, page_.window, page_.document, page_.navigator,
      (s) => s, page_.HEAPU8, TextEncoder, ...args);
  };
  page_.read = () => {
    const length = page_.run("web_clipboard_read", 0, 0);
    page_.run("web_clipboard_read", 256, length);
    return new TextDecoder().decode(page_.HEAPU8.slice(256, 256 + length));
  };
  page_.paste = (text) => {
    for (const fn of listeners.paste ?? [])
      fn({ clipboardData: { getData: (kind) => (kind === "text" ? text : "") } });
  };
  return page_;
}

{
  const written = [];
  const p = page({ clipboard: { writeText: (t) => { written.push(t); return Promise.resolve(); } } });
  p.run("web_clipboard_install");
  p.run("web_clipboard_install");
  check(p.listeners.paste?.length === 1, "installing twice leaves one paste listener");
  check(p.read() === "", "nothing has been pasted or copied yet");

  p.run("web_clipboard_write", "MB1-share-📬");
  check(written[0] === "MB1-share-📬", "the copy reaches navigator.clipboard.writeText");
  check(p.created.length === 0, "and the granted path builds no textarea");
  check(p.read() === "MB1-share-📬", "the game's own paste sees what it just copied");

  p.paste("from somewhere else\nsecond line");
  check(p.read() === "from somewhere else\nsecond line",
        "a real paste replaces the cache, line breaks included");
  check(p.run("web_clipboard_read", 0, 0) ===
          new TextEncoder().encode("from somewhere else\nsecond line").length,
        "sizing counts UTF-8 bytes");
  const length = p.run("web_clipboard_read", 0, 0);
  p.HEAPU8.fill(0);
  check(p.run("web_clipboard_read", 64, 4) === length && p.HEAPU8[68] === 0,
        "a short buffer gets four bytes and learns the full length");
  p.paste("");
  check(p.read() === "", "pasting nothing clears the cache rather than keeping the last code");
}

{
  const p = page({
    clipboard: {
      writeText: () => Promise.reject(new Error("NotAllowedError")),
    },
  });
  p.run("web_clipboard_install");
  p.run("web_clipboard_write", "MB1-itch");
  check(p.copied.length === 0, "the fallback waits for the rejection");
  await Promise.resolve();
  await Promise.resolve();
  check(p.copied.length === 1 && p.copied[0].command === "copy" &&
          p.copied[0].value === "MB1-itch",
        "a rejected writeText falls back to execCommand with the same text");
  check(p.created[0].selected && p.created[0].selection?.[1] === 8,
        "the textarea's whole value was selected");
  check(p.document.body.children.length === 0, "the textarea doesn't stay in the page");
  check(p.document.activeElement === p.canvas && p.canvas.focusCount === 1,
        "and the canvas has the keyboard back");
  check(p.read() === "MB1-itch", "the cache holds the copy either way");
}

{
  const p = page({});
  p.run("web_clipboard_install");
  p.run("web_clipboard_write", "old browser");
  check(p.copied[0]?.value === "old browser", "without navigator.clipboard the fallback runs at once");

  const q = page({ clipboard: { writeText: () => { throw new Error("nope"); } } });
  q.run("web_clipboard_install");
  q.run("web_clipboard_write", "thrown");
  check(q.copied[0]?.value === "thrown", "so does a writeText that throws synchronously");
}

{
  const p = page({});
  check(p.run("web_clipboard_read", 0, 0) === 0,
        "reading with no cache is empty, not a crash");
}

await new Promise((resolve) => setTimeout(resolve, 10));
console.log(`${checks - failures}/${checks} clipboard JavaScript checks passed`);
process.exit(failures === 0 ? 0 : 1);
