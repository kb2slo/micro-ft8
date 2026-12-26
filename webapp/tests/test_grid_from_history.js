#!/usr/bin/env node
// The callsign-grid cache learns from what the station heard, not only from decodes this page saw arrive
// (webapp.md, the callsign card): callinfo.js's learnGrids() stores many pairs in one write, and op_cues.js's
// learnHistoryGrids() gives it the heard ring's rows, a call's newest grid winning.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const stub = () => new Proxy(function () {}, { get: () => stub(), apply: () => stub(), set: () => true });
const store = {};
let writes = 0;
const localStorage = {
  getItem: (k) => (k in store ? store[k] : null),
  setItem: (k, v) => { store[k] = String(v); writes++; },
  removeItem: (k) => { delete store[k]; },
};
const ctx = vm.createContext({ setInterval() {}, fetch: () => Promise.reject(new Error('offline')), window: {},
                               document: stub(), localStorage });
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'callinfo.js'), 'utf8'), ctx);
const CI = ctx.window.CallInfo;

// The map is told at most once a second, on a timer this sandbox holds and never runs.
let mapTold = 0;
const sb = { CallInfo: CI, setTimeout(fn) { sb.pending = fn; return 1; }, mapDecodesChanged() { mapTold++; } };
vm.createContext(sb);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_cues.js'), 'utf8'), sb);

// Ring rows are newest first.
const rows = [
  { x: 'KB2SLO K0TFW -08' },
  { x: 'V31DL K0TFW -06' },
  { x: 'CQ K0TFW EN35' },
  { x: 'CQ POTA W4SFX EM94' },
  { x: 'K1ABC W9XYZ EN52' },
  { x: 'CQ W9XYZ EN51' },           // older than the row above: EN52 wins
  { x: 'CQ KB2SLO EM10', tx: 1 },   // our own transmission
  { x: 'K1ABC N5XX RR73' },
  { x: 'CQ N0GRID' },
];
sb.learnHistoryGrids(rows);
assert.strictEqual(writes, 1, 'one write for the whole page of rows');
assert.strictEqual(CI.cachedGrid('K0TFW'), 'EN35', 'a CQ heard while the page was away');
assert.strictEqual(CI.cachedGrid('W4SFX'), 'EM94', 'a CQ with a modifier');
assert.strictEqual(CI.cachedGrid('W9XYZ'), 'EN52', 'the newest grid of a call wins');
assert.strictEqual(CI.cachedGrid('KB2SLO'), '', 'not our own sent line');
assert.strictEqual(CI.cachedGrid('N5XX'), '', 'RR73 is not a grid');
assert.strictEqual(CI.cachedGrid('K1ABC'), '', 'the station called sent no grid');

writes = 0;
sb.learnHistoryGrids([{ x: 'KB2SLO K0TFW -08' }, { x: 'CQ N0GRID' }]);
sb.learnHistoryGrids([]);
assert.strictEqual(writes, 0, 'no pair, no write');

CI.learnGrids([['K0TFW', 'EN34'], ['BAD', 'ZZ99'], ['', 'EN35'], null]);
assert.strictEqual(CI.cachedGrid('K0TFW'), 'EN34', 'a later pair replaces the grid');
assert.strictEqual(CI.cachedGrid('BAD'), '', 'a bad grid is not stored');
assert.strictEqual(CI.cachedGrid('W4SFX'), 'EM94', 'what was there stays');

console.log('grid from history: ok');

// The same rows say when and where each sender was last heard (callinfo.js, noteHeard()), for the map's Decodes
// layer: the newest decode of a call, dated by its slot's end and banded by its dial, whatever the message.
const si = 119886700;  // an FT8 slot: it ends at (si + 1) * 15 s
sb.learnHistoryGrids([
  { x: 'KB2SLO KI5DXY +04', si: si, sl: 150, fq: 7074000 },      // a report: no grid in it
  { x: 'CQ KI5DXY EM12', si: si - 40, sl: 150, fq: 14074000 },   // older, on another band
  { x: 'CQ KB2SLO EM10', si: si, sl: 150, fq: 7074000, tx: 1 },  // our own
]);
assert.deepStrictEqual(Array.from(CI.heardLast().KI5DXY), [(si + 1) * 15000, 7074], 'the newest decode of a call, a report though it is');
assert.strictEqual(CI.heardLast().KB2SLO, undefined, 'not our own sent line');
assert.ok(CI.heardLast().K0TFW[0] > 0, 'a row with no clock is dated now');
sb.pending();
assert.strictEqual(mapTold, 1, 'the map is told once for a page of rows');
const big = {};
for (let i = 0; i < 10; i++) big['K' + i + 'AA'] = [1000 + i, 14074];
assert.deepStrictEqual(Object.keys(CI.heardLastPruned(big, 3)).sort(), ['K7AA', 'K8AA', 'K9AA'], 'past the cap the oldest go');

