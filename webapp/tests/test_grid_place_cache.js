#!/usr/bin/env node
// callinfo.js shortLocation() (docs/architecture/webapp.md, the decode list's redraw): the place a grid lies in is
// worked out once and then kept, since Operate asks for every decode row on every redraw; and before the map
// data has loaded it answers '' and keeps nothing, so the badge appears on a later redraw.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const app = path.join(__dirname, '..', 'app');
const stub = () => new Proxy(function () {}, { get: () => stub(), apply: () => stub(), set: () => true });
let scans = 0;
const fetch = (f) => {
  const j = JSON.parse(fs.readFileSync(path.join(app, f), 'utf8'));
  if (f === 'ne_110m_countries.json') {
    const each = j.features.forEach.bind(j.features);
    j.features.forEach = (fn) => { scans++; return each(fn); };
  }
  return Promise.resolve({ ok: true, json: () => Promise.resolve(j) });
};
const ctx = vm.createContext({ setInterval() {}, fetch, window: {}, document: stub(),
                               localStorage: { getItem: () => null, setItem() {}, removeItem() {} } });
vm.runInContext(fs.readFileSync(path.join(app, 'callinfo.js'), 'utf8'), ctx);
const CI = ctx.window.CallInfo;

(async () => {
  assert.strictEqual(CI.shortLocation('EM12'), '', 'nothing before the map data has loaded');
  for (let i = 0; i < 20; i++) await new Promise((r) => setImmediate(r));
  assert.strictEqual(CI.shortLocation('EM12'), 'TX·US', 'the early empty answer was not kept');
  const after = scans;
  for (let i = 0; i < 50; i++) assert.strictEqual(CI.shortLocation('em12'), 'TX·US');
  assert.strictEqual(scans, after, 'a grid already placed is not worked out again');
  assert.strictEqual(CI.shortLocation('JN07'), 'FR');
  assert.strictEqual(scans, after + 1, 'another grid is worked out once');
  assert.strictEqual(CI.shortLocation('AJ00'), '', 'open ocean');
  assert.strictEqual(CI.shortLocation('AJ00'), '');
  assert.strictEqual(scans, after + 2, 'an empty answer is kept too');
  console.log('PASS grid place cache');
})().catch((e) => { console.error(e); process.exit(1); });
