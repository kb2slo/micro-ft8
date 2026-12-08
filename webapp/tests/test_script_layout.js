#!/usr/bin/env node
// app.html's script by area (docs/architecture/webapp.md, Build: The script by area) holds to two rules, checked
// on every file that holds part of it: the area files (*_ui.js), Operate's files (op_*.js), page.js, helpers.js
// and the inline script itself. map_ui.js is one of them, though no <script> tag names it: the inline script
// names it (MAP_SCRIPT) and page.js loads it when the Map tab is first opened, after every other.
//
// 1. Loading a file only defines. Loaded after the scripts app.html loads before it, with the page (document,
//    window, storage, timers, fetch, the pairing script) out of reach, it loads without error.
// 2. Every name a file reads but does not declare is declared at the top level of one of the page's scripts (or
//    set on window by one), or is the browser's. A name moved into a namespace and still read bare elsewhere
//    fails here, and not only when its path runs.
//
// Uses terser's parser, from webapp/tools (npm ci --prefix webapp/tools).
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');
const { minify_sync } = require(path.join(__dirname, '..', 'tools', 'node_modules', 'terser'));

const ROOT = path.join(__dirname, '..', '..');
const APP = path.join(ROOT, 'webapp', 'app');
const html = fs.readFileSync(path.join(APP, 'app.html'), 'utf8');
const tagged = [...html.matchAll(/<script src=([a-z_]+\.js)><\/script>/g)].map((m) => m[1]);
const inline = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((m) => m[1]).join('\n');
const lazy = [...inline.matchAll(/^var [A-Z_]+_SCRIPT = '([a-z_]+\.js)';$/gm)].map((m) => m[1]);
assert.deepStrictEqual(lazy, ['map_ui.js'], 'the inline script names the scripts loaded later: ' + lazy.join(' '));
const order = tagged.concat(lazy);
const pairing = fs.readFileSync(path.join(ROOT, 'sidekick', 'main', 'web', 'pairing.js'), 'utf8');  // served as /pairing.js
const read = (f) => fs.readFileSync(path.join(APP, f), 'utf8');
const ofTheScript = (f) => /_ui\.js$/.test(f) || /^op_.*\.js$/.test(f) || f === 'page.js' || f === 'helpers.js';
const held = order.filter(ofTheScript);
assert(held.length >= 10, 'app.html loads the files that hold its script: ' + held.join(' '));

// ---- 1. loading only defines ----
// The page, as a script that runs before this one sees it: anything, of any shape. And as the file under test sees
// it: out of reach.
const anything = new Proxy(function () {}, { get: (t, k) => (k === Symbol.toPrimitive ? () => '' : anything), apply: () => anything, construct: () => anything });
const PAGE = ['document', 'window', 'navigator', 'location', 'history', 'localStorage', 'sessionStorage', 'fetch',
  'setTimeout', 'setInterval', 'clearTimeout', 'clearInterval', 'requestAnimationFrame', 'IntersectionObserver',
  'ResizeObserver', 'matchMedia', 'getComputedStyle', 'alert', 'confirm', 'MicroFT8Pairing', 'TextEncoder', 'TextDecoder'];
for (const f of held) {
  const ctx = vm.createContext({ console });
  PAGE.forEach((k) => { ctx[k] = anything; });
  for (const b of order.slice(0, order.indexOf(f))) vm.runInContext(read(b), ctx, { filename: b });
  PAGE.forEach((k) => Object.defineProperty(ctx, k, {
    configurable: true, get() { throw new Error(f + ' reaches ' + k + ' as it loads'); },
  }));
  try {
    vm.runInContext(read(f), ctx, { filename: f });
  } catch (e) {
    assert.fail(f + ' does more than define as it loads (webapp.md, Build: The script by area): ' + e.message);
  }
}

// ---- 2. every name read is declared somewhere ----
const ast = (code, name) => {
  try { return minify_sync(code, { compress: false, mangle: false, format: { ast: true, code: false } }).ast; }
  catch (e) { throw new Error(name + ': ' + e.message); }
};
const tops = (code, name) => { const a = ast(code, name); a.figure_out_scope(); return [...a.variables.keys()]; };
const declared = new Set();
const sources = order.map((f) => [f, read(f)]).concat([['app.html (inline)', inline], ['pairing.js', pairing]]);
for (const [name, code] of sources) {
  tops(code, name).forEach((n) => declared.add(n));
  for (const m of code.matchAll(/\bwindow\.([A-Za-z_$][\w$]*)\s*=[^=]/g)) declared.add(m[1]);  // callinfo.js's CallInfo
}
// The browser's, beyond what node also has.
const BROWSER = new Set(Object.getOwnPropertyNames(globalThis).concat(PAGE, ['Blob', 'Image', 'CSS', 'innerWidth',
  'innerHeight', 'MutationObserver', 'HTMLElement', 'Element', 'Node', 'Event', 'KeyboardEvent', 'FileReader',
  'performance', 'arguments']));
const missing = [];
for (const [name, code] of held.map((f) => [f, read(f)]).concat([['app.html (inline)', inline]])) {
  const a = ast(code, name);
  a.figure_out_scope();
  for (const n of a.globals.keys()) if (!declared.has(n) && !BROWSER.has(n)) missing.push(name + ': ' + n);
}
assert.deepStrictEqual(missing, [], 'names read that nothing declares: ' + missing.join(', '));

console.log('PASS: script layout (' + held.length + ' files and the inline script: each only defines as it loads, every name it reads is declared)');
