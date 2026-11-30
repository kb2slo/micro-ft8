#!/usr/bin/env node
// A log read that never settles does not stop the log (docs/architecture/webapp.md, Screens: QSOs).
// Runs log_ui.js's own logFetchJson() and the functions that hold a busy flag across it, with a fetch
// that behaves as a browser's does when the sidekick restarts under it: no answer, or headers and no
// body, until the signal aborts it. After the timeout each flag is clear and the next ask reads again.
// It cannot see whether a given browser really rejects such a fetch on abort: that is the field check.
// log_ui.js is loaded whole on a page of its own (log_page.js); Operate's refreshOpLog() is still app.html's.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');
const { logPage, settle } = require('./log_page');

const src = fs.readFileSync(path.join(__dirname, '..', 'app', 'app.html'), 'utf8');
const APP = path.join(__dirname, '..', 'app');

function extractFunction(text, name) {
  const start = text.indexOf('function ' + name + '(');
  assert(start !== -1, 'function not found in app.html: ' + name);
  let depth = 0, i = text.indexOf('{', start);
  let inStr = null, inLine = false, inBlock = false;
  for (; i < text.length; i++) {
    const c = text[i], prev = text[i - 1];
    if (inLine) { if (c === '\n') inLine = false; continue; }
    if (inBlock) { if (c === '/' && prev === '*') inBlock = false; continue; }
    if (inStr) { if (c === inStr && prev !== '\\') inStr = null; continue; }
    if (c === '/' && text[i + 1] === '/') { inLine = true; continue; }
    if (c === '/' && text[i + 1] === '*') { inBlock = true; continue; }
    if (c === '"' || c === "'") { inStr = c; continue; }
    if (c === '{') depth++;
    if (c === '}' && --depth === 0) { i++; break; }
  }
  const async = text.slice(start - 6, start) === 'async ' ? 'async ' : '';
  return async + text.slice(start, i);
}

const TIMEOUT_MS = logPage().LogUi.LOG_FETCH_TIMEOUT_MS;
assert(TIMEOUT_MS >= 6000 && TIMEOUT_MS <= 15000,
  'longer than the 5 s the sidekick waits on the main board, and not so long the list looks stuck');

const QSO = (id, time, call) => ({ id, date: '20261111', time, call });

// The QSOs list shown, with its first page in: K1ABC's QSO, then the end of the log.
async function listShown(p) {
  p.answers.push({ ok: true, entries: [QSO(1, '10:00', 'W9XY')] }, { ok: true, entries: [] });
  p.LogUi.logShown();
  await settle();
  assert.deepStrictEqual(p.shownCalls(), ['W9XY'], 'the first page is shown');
}

async function helper() {
  const p = logPage();
  // An answer in time: the JSON, and no timer left to abort a later read.
  p.answers.push({ ok: true, entries: [{ id: 1 }] });
  assert.strictEqual((await p.LogUi.logFetchJson('/api/log/entries?take=10')).entries[0].id, 1);
  assert.strictEqual(p.pendingTimers(), 0, 'an answered read leaves no timer running');
  // No answer at all, and headers with no body: each rejects at the timeout, not before.
  for (const mode of ['hang', 'body']) {
    p.answers.push(mode);
    let outcome = 'pending';
    p.LogUi.logFetchJson('/api/log/entries?take=10').then(() => { outcome = 'answered'; }, () => { outcome = 'rejected'; });
    await p.advance(TIMEOUT_MS - 1);
    assert.strictEqual(outcome, 'pending', mode + ': still waiting just before the timeout');
    await p.advance(1);
    assert.strictEqual(outcome, 'rejected', mode + ': given up at the timeout');
    assert.strictEqual(p.pendingTimers(), 0);
  }
}

// The QSOs list's 8 s refresh: the 2026-11-11 freeze. The first page read hangs.
async function qsosRefresh() {
  const p = logPage();
  await listShown(p);
  p.answers.push('hang');
  p.LogUi.refreshLogHead();
  await settle();
  assert.strictEqual(p.LogUi.logRefreshing(), true, 'a refresh is waiting on its read');
  const asked = p.urls.length;
  await p.advance(8000);
  p.LogUi.refreshLogHead();     // the next 8 s tick, while the read still hangs
  await settle();
  assert.strictEqual(p.urls.length, asked, 'no second read while one is in flight');
  await p.advance(TIMEOUT_MS);  // the read is given up, and the tick that asked meanwhile runs again
  assert(p.urls.length > asked, 'the refresh asked for meanwhile reads again');
  // That read hangs too (nothing scripted): give it up, then the sidekick is back.
  await p.advance(TIMEOUT_MS);
  assert.strictEqual(p.LogUi.logRefreshing(), false, 'the flag is clear once the read is given up');
  p.answers.push({ ok: true, entries: [QSO(2, '10:01', 'K1ABC'), QSO(1, '10:00', 'W9XY')] });
  p.LogUi.refreshLogHead();
  await settle();
  assert.deepStrictEqual(p.shownCalls(), ['K1ABC', 'W9XY'], 'a QSO logged after the restart shows on top, down to the one already shown');
  assert.strictEqual(p.LogUi.logRefreshing(), false);
}

// The read of today's QSOs for the activation line, at a park: the marks on decodes are the main board's.
// refreshOpLog() is Operate's, still in app.html; it reads through LogUi.readLogPages().
async function operateLog() {
  const p = logPage({
    opLog: { day: '', rows: [], ids: {}, busy: false }, currentView: 'operate', lastCfg: {}, drawn: 0,
    utcDayFile: () => '20261111.adi', parseActRefs: () => [{ program: 'POTA', ref: 'US-1234', token: 'POTA:US-1234' }],
    CallInfo: { loadActiveSpots: () => new Promise(() => {}) },  // its spots' own redraw is not this test's
  });
  vm.runInContext(extractFunction(src, 'refreshOpLog'), p);
  p.renderDecodes = () => { p.drawn++; };
  p.renderActLine = () => {};
  p.refreshOpLog();
  await settle();
  assert.strictEqual(p.opLog.busy, true);
  await p.advance(TIMEOUT_MS);
  assert.strictEqual(p.opLog.busy, false, 'Operate\'s log read is given up at the timeout');
  p.answers.push({ ok: true, entries: [QSO(1, '10:00', 'K1ABC')] }, { ok: true, entries: [] });
  await p.refreshOpLog();
  assert.deepStrictEqual(Array.from(p.opLog.rows, (r) => r.call), ['K1ABC'], 'and the next tick reads the QSO');
  assert.strictEqual(p.drawn, 1, 'which redraws the decodes and the activation line');
}

// Loading older QSOs as the list scrolls: a read given up frees the loader, and the list says why it is empty.
async function loadOlder() {
  // What the list says when the sidekick has no main board is another change's, and its test's.
  const p = logPage({ mainBoardAway: () => false, noMainText: () => '' });
  p.LogUi.loadMoreLog();
  await settle();
  assert.strictEqual(p.LogUi.logLoading(), true);
  await p.advance(TIMEOUT_MS);
  assert.strictEqual(p.LogUi.logLoading(), false, 'the load is given up at the timeout');
  assert(/no reply from sidekick/.test(p.el('logList').innerHTML));
  p.answers.push({ ok: true, entries: [QSO(1, '10:00', 'K1ABC')] }, { ok: true, entries: [] });
  await p.LogUi.loadMoreLog();
  assert.deepStrictEqual(p.shownCalls(), ['K1ABC'], 'the next scroll loads the list');
  assert.strictEqual(p.LogUi.logDone(), true, 'to its end');
  assert.strictEqual(p.el('logMore').hidden, true, 'and the line at its end goes');
}

// A day's full rows, behind its download link: a read that failed or hung is not kept.
async function dayRows() {
  const p = logPage();
  let failed = false;
  p.LogUi.dayFullRows('20261111').catch(() => { failed = true; });
  await p.advance(TIMEOUT_MS);
  assert.strictEqual(failed, true, 'the hung read fails at the timeout');
  assert.strictEqual(p.LogUi.dayFullRowsCache()['20261111'], undefined, 'and is not kept');
  p.answers.push({ ok: true, entries: [QSO(1, '10:00', 'K1ABC')] }, { ok: true, entries: [] });
  assert.deepStrictEqual(Array.from(await p.LogUi.dayFullRows('20261111'), (r) => r.call), ['K1ABC'], 'the next ask reads again');
  assert.strictEqual(p.LogUi.dayFullRows('20261111'), p.LogUi.dayFullRowsCache()['20261111'], 'a read that worked is kept');
  assert.strictEqual(p.urls.length, 3, 'the hung read, then a page and the empty one after it');
}

// No log read in app.html's script goes around the helper: the inline script and the areas moved out of it
// (*_ui.js). callinfo.js reads the log by call with its own timeout, and map.html is another page.
const scripts = [src].concat(fs.readdirSync(APP).filter((f) => f.endsWith('_ui.js')).map((f) => fs.readFileSync(path.join(APP, f), 'utf8')));
scripts.forEach((s) => assert(!/fetch\(\s*'\/api\/log\/entries\?/.test(s.replace(/logFetchJson\(/g, 'L(')),
  'every read of /api/log/entries in app.html\'s script goes through logFetchJson()'));
assert(!scripts.some((s) => /\/api\/log\/files\?/.test(s)), 'nothing reads the day list, which is gone');

helper().then(qsosRefresh).then(operateLog).then(loadOlder).then(dayRows)
  .then(() => console.log('PASS: a log read that never settles is given up'), (e) => { console.error(e); process.exit(1); });
