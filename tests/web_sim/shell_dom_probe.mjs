// Exercises the real inline script from tools/web/shell.html under Node.
//
// The script is pulled out of the shell and run in a vm context with just
// enough DOM to register its listeners, so the handlers under test are the
// ones that ship, not a copy. What this can't prove is browser policy:
// whether Chrome or Safari count a given event as a user gesture. That
// part needs a real browser with a real AudioContext (and there's no emcc
// on the machine this was written on, so no wasm game was involved either).

import { readFileSync } from "node:fs";
import vm from "node:vm";

const root = process.argv[2];
if (!root) {
  console.error("usage: shell_dom_probe.mjs <afterhours root>");
  process.exit(2);
}
const html = readFileSync(`${root}/tools/web/shell.html`, "utf8");
const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((m) => m[1]);
if (scripts.length !== 1) {
  console.error(`expected exactly one inline script in shell.html, found ${scripts.length}`);
  process.exit(1);
}

let checks = 0;
let failures = 0;
function check(ok, what) {
  checks++;
  if (!ok) {
    failures++;
    console.error(`  FAIL: ${what}`);
  }
}

class ListenerHost {
  constructor(name) {
    this.name = name;
    this.listeners = []; // {type, fn, options}
  }
  addEventListener(type, fn, options) {
    this.listeners.push({ type, fn, options });
  }
  dispatch(type, event) {
    for (const l of this.listeners) if (l.type === type) l.fn(event);
    return event;
  }
  optionsFor(type) {
    return this.listeners.filter((l) => l.type === type).map((l) => l.options);
  }
}

class Element extends ListenerHost {
  constructor(name) {
    super(name);
    this.textContent = "";
    this.style = {};
    this.focusCount = 0;
  }
  focus() {
    this.focusCount++;
  }
}

function event(props = {}) {
  return {
    code: "",
    key: "",
    target: null,
    defaultPrevented: false,
    preventDefault() {
      this.defaultPrevented = true;
    },
    ...props,
  };
}

// Builds a fresh page and runs the shell script in it. audioGlobals picks
// which constructor names exist, so the webkit-only and no-WebAudio cases
// run the same bytes as the normal one.
function loadShell(audioGlobals = ["AudioContext"]) {
  const canvas = new Element("canvas");
  const status = new Element("status");
  const body = new Element("body");
  const documentElement = new Element("html");
  documentElement.fullscreenRequests = 0;
  documentElement.requestFullscreen = function () {
    documentElement.fullscreenRequests++;
    return Promise.resolve();
  };
  const document = new ListenerHost("document");
  Object.assign(document, {
    body,
    documentElement,
    fullscreenElement: null,
    getElementById: (id) => (id === "canvas" ? canvas : id === "status" ? status : null),
    exitFullscreen() {},
  });

  const contexts = [];
  class FakeAudioContext {
    constructor(...args) {
      this.args = args;
      this.state = "suspended";
      this.resumes = 0;
      this.rejectResume = false;
      contexts.push(this);
    }
    resume() {
      this.resumes++;
      if (this.rejectResume) return Promise.reject(new Error("not allowed"));
      this.state = "running";
      return Promise.resolve();
    }
  }

  const window = new ListenerHost("window");
  for (const name of audioGlobals) window[name] = FakeAudioContext;
  const sandbox = {
    window,
    document,
    console,
    alert() {},
    setTimeout,
    Date,
    Math,
  };
  window.window = window;
  vm.createContext(sandbox);
  vm.runInContext(scripts[0], sandbox, { filename: "shell.html inline script" });
  // The shell declares Module with var, so it lands on the context object.
  return { sandbox, window, document, canvas, status, body, documentElement, contexts, FakeAudioContext };
}

// --- Audio unlock -----------------------------------------------------------

{
  const page = loadShell();
  const { window, canvas, body, documentElement, contexts } = page;

  // The game creates its context after the shell runs, like miniaudio does.
  const ctx = new window.AudioContext({ sampleRate: 44100 });
  check(contexts.length === 1 && contexts[0] === ctx,
        "the tracked constructor still builds the native context");
  check(ctx.args.length === 1 && ctx.args[0].sampleRate === 44100,
        "constructor arguments reach the native AudioContext");
  check(ctx instanceof page.FakeAudioContext,
        "instanceof against the native class still holds");
  check(ctx instanceof window.AudioContext,
        "and so does instanceof against the tracked constructor");

  // Keyboard-only start: no click anywhere.
  window.dispatch("keydown", event({ code: "Space", key: " ", target: canvas }));
  check(ctx.resumes === 1 && ctx.state === "running",
        "keydown resumes a suspended context");

  window.dispatch("keydown", event({ code: "KeyA", key: "a", target: canvas }));
  check(ctx.resumes === 1, "a running context isn't resumed again");

  const byPointer = new window.AudioContext();
  const byTouch = new window.AudioContext();
  byTouch.state = "interrupted"; // Safari, after a route change
  window.dispatch("pointerdown", event({ target: canvas }));
  check(byPointer.state === "running" && byTouch.state === "running",
        "pointerdown resumes suspended and interrupted contexts");

  const late = new window.AudioContext();
  window.dispatch("touchstart", event({ target: canvas }));
  check(late.state === "running", "touchstart resumes a context created later");

  const closed = new window.AudioContext();
  closed.state = "closed";
  window.dispatch("keydown", event({ code: "KeyA", target: canvas }));
  check(closed.resumes === 0, "closed contexts are dropped, not resumed");

  // A rejected resume must not surface as an unhandled rejection; Node
  // kills the process on one, so reaching the end is half the check.
  const refused = new window.AudioContext();
  refused.rejectResume = true;
  window.dispatch("keydown", event({ code: "KeyA", target: canvas }));
  check(refused.resumes === 1, "a refused resume is still attempted");
  refused.rejectResume = false;
  window.dispatch("keydown", event({ code: "KeyA", target: canvas }));
  check(refused.state === "running", "and the next gesture tries again");

  const audioOptions = [
    ...window.optionsFor("pointerdown"),
    ...window.optionsFor("touchstart"),
  ];
  check(audioOptions.length === 2 && audioOptions.every((o) => o && o.passive === true),
        "the audio listeners are passive");
  const keyOptions = window.optionsFor("keydown");
  check(keyOptions.some((o) => o && o.passive === true),
        "the keydown audio listener is passive");
  check(keyOptions.some((o) => o && o.passive === false),
        "the keydown scroll listener is not passive, or preventDefault would do nothing");

  // --- Scroll prevention ----------------------------------------------------

  const scrolls = (props) =>
    window.dispatch("keydown", event({ target: canvas, ...props })).defaultPrevented;

  for (const code of ["Space", "ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight"]) {
    check(scrolls({ code }), `${code} on the canvas doesn't scroll the page`);
  }
  check(scrolls({ code: "Space", target: body }), "Space still doesn't scroll before the canvas has focus");
  check(scrolls({ code: "ArrowDown", target: documentElement }), "nor when the html element has it");
  check(scrolls({ code: "", key: " " }), "Space is caught by key when code is empty");
  check(scrolls({ code: "", key: "ArrowDown" }), "and so are the arrows");

  for (const code of ["KeyA", "Tab", "Enter", "Escape", "F11", "PageDown", "KeyF"]) {
    check(!scrolls({ code }), `${code} keeps its default behaviour`);
  }

  // Anything else with the keyboard owns its keys.
  const input = new Element("input");
  input.tagName = "INPUT";
  const textarea = new Element("textarea");
  const button = new Element("button");
  check(!scrolls({ code: "Space", target: input }), "Space still types in a DOM input");
  check(!scrolls({ code: "ArrowLeft", target: input }), "and the arrows still move its caret");
  check(!scrolls({ code: "ArrowDown", target: textarea }), "a textarea keeps its arrows too");
  check(!scrolls({ code: "Space", target: button }), "Space still presses a focused button");

  // --- Focus and the fullscreen gesture that was already there -------------

  check(canvas.focusCount === 0, "the shell doesn't grab focus before the runtime is up");
  check(typeof page.sandbox.Module.onRuntimeInitialized === "function",
        "Module.onRuntimeInitialized exists");
  page.sandbox.Module.onRuntimeInitialized?.();
  check(canvas.focusCount === 1, "onRuntimeInitialized focuses the canvas");
  canvas.dispatch("pointerdown", event({ target: canvas }));
  check(canvas.focusCount === 2, "clicking the game gives it the keyboard back");

  const f11 = page.document.dispatch("keydown", event({ code: "F11", key: "F11", target: canvas }));
  check(f11.defaultPrevented && documentElement.fullscreenRequests === 1,
        "F11 still enters browser fullscreen instead of the browser's own");

  page.sandbox.Module.pendingFullscreen = true;
  page.document.dispatch("keydown", event({ code: "Space", key: " ", target: canvas }));
  check(documentElement.fullscreenRequests === 2 && page.sandbox.Module.pendingFullscreen === false,
        "a pending fullscreen is still fulfilled by the next key");

  check(page.sandbox.Module.canvas === canvas, "Module.canvas is the canvas element");
}

// Safari's old spelling, on its own.
{
  const page = loadShell(["webkitAudioContext"]);
  const ctx = new page.window.webkitAudioContext();
  page.window.dispatch("keydown", event({ code: "Space", target: page.canvas }));
  check(ctx.state === "running", "webkitAudioContext alone is tracked and resumed");
}

// No WebAudio at all: the shell must still load and handle keys.
{
  const page = loadShell([]);
  const e = page.window.dispatch("keydown", event({ code: "Space", target: page.canvas }));
  check(e.defaultPrevented, "without WebAudio the shell loads and still stops the scroll");
  page.sandbox.Module.onRuntimeInitialized?.();
  check(page.canvas.focusCount === 1, "and still focuses the canvas");
}

// Give a rejected resume its turn to go unhandled before declaring victory.
await new Promise((resolve) => setTimeout(resolve, 10));

console.log(`${checks - failures}/${checks} shell checks passed`);
process.exit(failures === 0 ? 0 : 1);
