#!/usr/bin/env node
// A logged QSO reaches the QSOs list at once (docs/architecture/webapp.md, Screens: QSOs): runs log_ui.js's
// real functions, the file loaded whole on a page of its own (log_page.js). Which of our transmissions log a QSO; a refresh
// asked for while one runs is run again after it, not dropped; and the wiring that starts one when such
// a transmission begins or the QSOs tab opens.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');
const { logPage, settle } = require('./log_page');

const src = fs.readFileSync(path.join(__dirname, '..', 'app', 'app.html'), 'utf8');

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

// Which transmissions log a QSO.
const sb = logPage().LogUi;
for (const x of ['K1ABC KB2SLO RR73', 'K1ABC KB2SLO 73', 'K1ABC KB2SLO RRR', ' K1ABC KB2SLO RR73 ']) {
  assert.strictEqual(sb.txLogsQso(x), true, 'logs a QSO: ' + JSON.stringify(x));
}
for (const x of ['CQ KB2SLO EM10', 'K1ABC KB2SLO EM10', 'K1ABC KB2SLO -07', 'K1ABC KB2SLO R-07', '', null, undefined]) {
  assert.strictEqual(sb.txLogsQso(x), false, 'logs nothing: ' + JSON.stringify(x));
}

// A refresh asked for while one runs is not dropped: it runs again once the first is done.
async function overlap() {
  const p = logPage();
  // The QSOs list shown, its first page in.
  p.answers.push({ ok: true, entries: [{ id: 1, date: '20261109', time: '10:00', call: 'W9XY' }] }, { ok: true, entries: [] });
  p.LogUi.logShown();
  await settle();
  let release;
  const held = () => new Promise((res) => { release = res; });
  const reads = () => p.urls.length;
  const before = reads();
  p.answers.push(held);
  const first = p.LogUi.refreshLogHead();
  await settle();
  assert.strictEqual(reads(), before + 1, 'the first refresh reads the newest page');
  p.LogUi.refreshLogHead();  // the QSO is written while the first read is in flight
  assert.strictEqual(reads(), before + 1, 'no second read at once');
  release({ json: async () => ({ ok: true, entries: [] }) });
  await first;
  p.answers.push(held);
  await p.advance(0);
  assert.strictEqual(reads(), before + 2, 'the refresh asked for meanwhile is run again after, and reads the newest page again');
  release({ json: async () => ({ ok: true, entries: [{ id: 2, date: '20261109', time: '10:01', call: 'K1ABC' }, { id: 1, date: '20261109', time: '10:00', call: 'W9XY' }] }) });
  await settle();
  assert.deepStrictEqual(p.shownCalls(), ['K1ABC', 'W9XY'], 'so the QSO written meanwhile shows, on top');

  // Opening the QSOs tab once it has loaded reads what was logged while another tab was open.
  p.answers.push({ ok: true, entries: [] });
  const opened = reads();
  p.LogUi.logShown();
  await settle();
  assert.strictEqual(reads(), opened + 1, 'opening the QSOs tab refreshes it');
}

// The wiring, pinned on the source as test_decode_tap.js pins tryReply(): a transmission that turns active
// with a message that logs a QSO starts a refresh, carrying the station's time for it (qrzQsoSeen()); and
// showing the QSOs tab goes through LogUi.logShown(), which overlap() runs.
assert(/if \(e\.active && !\(txHud && txHud\.active\)\) \{\s*txKeyedAt = Date\.now\(\);\s*if \(LogUi\.txLogsQso\(e\.x\)\) LogUi\.kickLogRefresh\(e\.t \? e\.t \* 1000 : 0\);/.test(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_poll.js'), 'utf8')),
  'a transmission that logs a QSO starts a refresh as it begins');
assert(/if \(name === 'log'\) LogUi\.logShown\(\);/.test(src), 'showing the QSOs tab tells the log');

// The QSOs tab tapped while it shows scrolls the list to the top, smoothly unless the phone asks for less
// motion; tapped from another tab it only opens it, where it was.
{
  const calls = [];
  const box = {
    currentView: 'operate', showView: (n) => { box.currentView = n; }, SettingsUi: { showSetPage: () => {} },
    reduce: false,
    window: { matchMedia: () => ({ matches: box.reduce }) },
    document: { getElementById: (id) => ({ scrollTo: (o) => calls.push([id, o.top, o.behavior]) }) },
  };
  vm.createContext(box);
  vm.runInContext(extractFunction(src, 'tabTap'), box);
  box.tabTap('log');
  assert.deepStrictEqual(calls, [], 'opening QSOs from another tab leaves its scroll where it was');
  box.tabTap('log');
  assert.deepStrictEqual(calls, [['view-log', 0, 'smooth']], 'tapped again, it scrolls to the top');
  box.reduce = true;
  box.tabTap('log');
  assert.deepStrictEqual(calls[1], ['view-log', 0, 'auto'], 'at once when the phone asks for less motion');
}
assert(/b\.onclick = function \(\) \{ tabTap\(b\.getAttribute\('data-view'\)\); \};/.test(src), 'every tab goes through tabTap()');

overlap().then(() => console.log('PASS: log refresh on a logged QSO'), (e) => { console.error(e); process.exit(1); });
