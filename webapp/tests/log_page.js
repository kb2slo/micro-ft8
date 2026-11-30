// A page for log_ui.js under node, shared by test_log_kick.js and test_log_timeout.js: the file loaded whole,
// with just enough of a page for the QSOs list to be drawn into and read back, a fetch whose answers the test
// scripts, and a clock whose timers run only when the test advances it. Not a test itself (check.sh runs
// webapp/tests/test_*.js).
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const APP = path.join(__dirname, '..', 'app');
const logUiSrc = fs.readFileSync(path.join(APP, 'log_ui.js'), 'utf8');
const bandsSrc = fs.readFileSync(path.join(APP, 'bands.js'), 'utf8');

const settle = async () => { for (let i = 0; i < 6; i++) await new Promise((r) => setImmediate(r)); };
const abortError = () => Object.assign(new Error('aborted'), { name: 'AbortError' });

// An element: what log_ui.js sets, and the children it adds. Markup written as innerHTML is kept as text,
// not parsed: a query reaches only elements the script appended.
class El {
  constructor() {
    this.children = []; this.parent = null; this.hidden = false; this.className = ''; this._html = '';
    const classes = () => new Set(this.className.split(/\s+/).filter(Boolean));
    this.classList = {
      contains: (c) => classes().has(c),
      toggle: (c) => { const s = classes(); if (s.has(c)) s.delete(c); else s.add(c); this.className = [...s].join(' '); },
    };
  }
  get firstChild() { return this.children[0] || null; }
  get innerHTML() { return this._html; }
  set innerHTML(v) { this._html = String(v); this.children = []; }
  get textContent() { return this._html; }
  set textContent(v) { this.innerHTML = v; }
  appendChild(c) { c.parent = this; this.children.push(c); return c; }
  insertBefore(c, ref) {
    c.parent = this;
    const k = ref ? this.children.indexOf(ref) : -1;
    if (k < 0) this.children.push(c); else this.children.splice(k, 0, c);
    return c;
  }
  remove() { if (this.parent) this.parent.children.splice(this.parent.children.indexOf(this), 1); }
  querySelectorAll(sel) {
    const cls = sel.replace(/^\./, ''), out = [];
    const walk = (e) => e.children.forEach((c) => { if (c.classList.contains(cls)) out.push(c); walk(c); });
    walk(this);
    return out;
  }
  querySelector(sel) { return this.querySelectorAll(sel)[0] || null; }
}

// extra: globals of app.html's the code under test reads (currentView, mainBoardAway() and so on).
function logPage(extra) {
  const timers = [];
  let now = 0, nextId = 1;
  const els = {};
  const box = Object.assign({
    AbortController, encodeURIComponent, console,
    setTimeout: (fn, ms) => { const id = nextId++; timers.push({ id, at: now + (ms || 0), fn }); return id; },
    clearTimeout: (id) => { const k = timers.findIndex((t) => t.id === id); if (k >= 0) timers.splice(k, 1); },
    document: { getElementById: (id) => els[id] || (els[id] = new El()), createElement: () => new El() },
    CallInfo: { learnGrid: () => {}, shortLocation: () => '', gridLink: (g) => g, logSummaryText: (n) => n + ' QSOs' },
    esc: (s) => String(s), fmtAgo: () => '', fmtRst: (v) => String(v), fmtDistBearing: () => '',
    currentView: 'log',
    // mode: 'hang' never answers; 'body' answers with headers and a body that never ends; a function is called
    // for the answer's promise; anything else is the JSON to answer with.
    urls: [], answers: [],
    fetch: (url, opts) => {
      box.urls.push(url);
      assert.strictEqual(opts.cache, 'no-store', 'a log read is never served from cache');
      const mode = box.answers.length ? box.answers.shift() : 'hang';
      const untilAbort = () => new Promise((res, rej) => {
        opts.signal.addEventListener('abort', () => rej(abortError()));
      });
      if (mode === 'hang') return untilAbort();
      if (mode === 'body') return Promise.resolve({ json: untilAbort });
      if (typeof mode === 'function') return mode();
      return Promise.resolve({ json: async () => mode });
    },
  }, extra || {});
  box.el = (id) => box.document.getElementById(id);
  // The calls of the rows the QSOs list shows, top to bottom.
  box.shownCalls = () => box.el('logList').querySelectorAll('.frow').map((r) => /data-call="([^"]+)"/.exec(r.innerHTML)[1]);
  box.advance = async (ms) => {
    now += ms;
    for (;;) {
      const due = timers.filter((t) => t.at <= now).sort((a, b) => a.at - b.at)[0];
      if (!due) break;
      timers.splice(timers.indexOf(due), 1);
      due.fn();
      await settle();
    }
    await settle();
  };
  box.pendingTimers = () => timers.length;
  vm.createContext(box);
  vm.runInContext(bandsSrc, box);
  vm.runInContext(logUiSrc, box, { filename: 'log_ui.js' });
  return box;
}

module.exports = { logPage, settle };
