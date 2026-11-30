#!/usr/bin/env node
// Download ADI and Download full ADI read every QSO of a day (docs/architecture/logging.md, Export), by record
// newest first, against a stand-in for the station that cuts a page short the way the real link does: the
// main board answers at most 32 rows a page, so its 48-frame Port A queue never drops one, and the sidekick's
// reply holds about 18 rows and says so when it holds fewer.
// Asking for 50 rows a page by day, the downloads stopped at 18 QSOs a day (2026-11-26); each page now carries
// on from the last row of the one before.
//
// Runs log_ui.js's own readLogPages(), fetchAllEntries(), downloadDayAdif() and downloadAllAdif() under Node,
// loaded whole as test_nfer_export.js loads it, with its own logFetchJson() and download link.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const logUiSrc = fs.readFileSync(path.join(__dirname, '..', 'app', 'log_ui.js'), 'utf8');
const bandsSrc = fs.readFileSync(path.join(__dirname, '..', 'app', 'bands.js'), 'utf8');

// One station's log: a busy day (59 QSOs), a day of 25, one of 3, each record with its ID in the order
// logged, served by record newest first as LOG_PAGE serves it.
const DAYS = { '20261114': 59, '20261113': 25, '20261111': 3 };
function row(day, i) {
  const hh = String(Math.floor(i / 60)).padStart(2, '0'), mm = String(i % 60).padStart(2, '0');
  return { time: hh + ':' + mm, band: '20m', call: 'K' + (i % 10) + 'A' + day.slice(6, 8) + String.fromCharCode(65 + (i % 26)),
           rst_sent: -10, rst_rcvd: -12, grid: 'FN42', freq: '14.074', my_grid: 'EM10', comment: '', mode: 'FT8',
           station_callsign: 'N0CALL', my_pota_ref: '', my_sota_ref: '' };
}
const LOG = [];
for (const day of Object.keys(DAYS).sort()) for (let i = 0; i < DAYS[day]; i++) LOG.push(Object.assign(row(day, i), { id: LOG.length + 1, date: day }));
// And one imported from QRZ on the busy day, which no download carries: QRZ has it already.
LOG.push(Object.assign(row('20261114', 59), { id: LOG.length + 1, date: '20261114', call: 'QRZ1MP', imported: 1 }));
const keyOf = (q) => [Number(q.date), Number(q.time.replace(':', '')), q.id];
const older = (a, b) => a[0] !== b[0] ? a[0] < b[0] : a[1] !== b[1] ? a[1] < b[1] : a[2] < b[2];
const MAIN_BOARD_ROWS = 32;      // kLogPageRows, poe_p4/main/porta_host.cpp: the most a page holds
let SIDEKICK_ROWS = 18;          // what FILE_ENTRIES_JSON_MAX holds of these rows
function station(p) {
  const u = new URL('http://station' + p);
  assert.strictEqual(u.pathname, '/api/log/entries');
  const take = +u.searchParams.get('take'), date = u.searchParams.get('date'), before = u.searchParams.get('before');
  const own = u.searchParams.get('own') === '1';
  const limit = before ? before.split('.').map(Number) : null;
  const match = LOG.filter((q) => (!date || q.date === date) && (!own || !q.imported)).sort((a, b) => (older(keyOf(a), keyOf(b)) ? 1 : -1));
  // The main board answers at most MAIN_BOARD_ROWS, so its Port A queue never drops a page's newest rows;
  // the sidekick's buffer then holds what it can, and says when it held less.
  const page = match.filter((q) => !limit || older(keyOf(q), limit)).slice(0, Math.min(take, MAIN_BOARD_ROWS));
  const cut = page.length > SIDEKICK_ROWS;
  return Object.assign({ ok: true, entries: page.slice(0, SIDEKICK_ROWS), total: match.length }, cut ? { cut: true } : {});
}

// The page around log_ui.js: fetch answers from the stand-in, and a download is the link it clicks.
const downloads = [];
const ctx = {
  setTimeout, clearTimeout, AbortController, APP_BUILD: '0.4.0',
  fetch: async (p) => ({ json: async () => station(p) }),
  failMsg: (m) => { throw new Error('failMsg: ' + m); },
  Blob: class { constructor(parts) { this.text = parts.join(''); } },
  URL: { createObjectURL: (b) => b, revokeObjectURL: () => {} },
  document: {
    body: { appendChild: () => {} },
    createElement: () => ({ click() { downloads.push({ name: this.download, text: this.href.text }); }, remove() {} }),
  },
};
vm.createContext(ctx);
vm.runInContext(bandsSrc, ctx);
vm.runInContext(logUiSrc, ctx);
const L = ctx.LogUi;

function calls(text) { return (text.match(/<call:\d+>(\w+)/g) || []).map((c) => c.replace(/<call:\d+>/, '')); }

(async () => {
  // The stand-in cuts a page of 50 as the station does, or the test proves nothing.
  const big = station('/api/log/entries?take=50&date=20261114');
  assert.strictEqual(big.entries.length, SIDEKICK_ROWS, 'a page of 50 comes back as 18 rows');
  assert.ok(big.cut && big.entries[0].time === '00:59', 'saying it was cut, the newest kept');

  for (const day of Object.keys(DAYS)) {
    const rows = L.ownRows(await L.fetchAllEntries(day));
    assert.strictEqual(rows.length, DAYS[day], day + ': every row read');
    rows.forEach((q, i) => assert.strictEqual(q.time, row(day, i).time, day + ': row ' + i + ' in the order logged'));
  }

  const link = { textContent: '' };
  downloads.length = 0;
  await L.downloadDayAdif('20261114', link);
  assert.strictEqual(downloads.length, 1, 'Download ADI makes one file');
  assert.strictEqual(downloads[0].name, '20261114.adi', 'named for its day');
  assert.ok(downloads[0].text.startsWith('ADIF EXPORT\n<adif_ver:5>3.1.4 \n<programid:9>micro-FT8 \n<programversion:5>0.4.0 \n<eoh>\n'),
    'its header names the program and its version, and the ADIF version: ' + JSON.stringify(downloads[0].text.slice(0, 90)));
  assert.deepStrictEqual(calls(downloads[0].text), Array.from({ length: 59 }, (_, i) => row('20261114', i).call),
                         'Download ADI holds the busy day\'s 59 QSOs, in order, and not the one imported from QRZ');

  downloads.length = 0;
  const seen = [];
  const watch = { set textContent(t) { seen.push(t); }, get textContent() { return 'Download full ADI'; } };
  await L.downloadAllAdif(watch);
  const want = Object.keys(DAYS).sort().reverse().flatMap((d) => Array.from({ length: DAYS[d] }, (_, i) => row(d, i).call));
  assert.deepStrictEqual(calls(downloads[0].text), want, 'Download full ADI holds all 87 QSOs, newest day first, each day in order');
  assert.ok(/<programid:9>micro-FT8 [\s\S]*<eoh>/.test(downloads[0].text), 'and so does the full one\'s');
  assert.ok(seen.includes('Preparing… 87/87'), 'and counts them as it reads: ' + seen.slice(-2));

  // A page cut short: the next page carries on from its last row, so nothing is lost. The sidekick here holds
  // fewer rows than a page asks for (LOG_ENTRY_FETCH, log_ui.js), as it held 18 of a page of 50.
  SIDEKICK_ROWS = 4;
  const cut = L.ownRows(await L.fetchAllEntries('20261113'));
  SIDEKICK_ROWS = 18;
  assert.deepStrictEqual(Array.from(cut, (q) => q.time), Array.from({ length: 25 }, (_, i) => row('20261113', i).time),
                         'pages each cut to 4 rows still read the day whole');

  console.log('PASS: log downloads read every QSO by record through a link that cuts large pages short');
})().catch((e) => { console.error('FAIL:', e.message); process.exit(1); });
