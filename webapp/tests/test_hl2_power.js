#!/usr/bin/env node
// Settings › Radio & bands, Transmit power (docs/architecture/hl2.md, Transmit): runs settings_ui.js's own
// hl2PowerModel(), the file loaded whole: no control unless the radio is an HL2 on firmware that transmits on
// one; the levels up to that firmware's cap; and the level shown is the one in force, as the main board takes it
// (station_hl2_power_in_force(), host_mock/test_station.cpp). The page's levels are held to the station's own
// list, kStationHl2PowerMw.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const box = { FwUpdates: {}, APP_NAME: 'micro-FT8' };
vm.createContext(box);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'settings_ui.js'), 'utf8'), box);
const { hl2PowerModel, hl2PowerLowText, HL2_POWERS_MW } = box.SettingsUi;

let failed = 0;
function check(name, fn) {
  try { fn(); console.log('PASS  ' + name); } catch (e) { failed++; console.log('FAIL  ' + name + '\n      ' + e.message); }
}
// Array.from: the model's arrays are the vm context's own, which deepStrictEqual tells from this one's.
const mws = (m) => Array.from(m.levels.map((l) => l.mw));

check('the page offers the levels the station takes', () => {
  const h = fs.readFileSync(path.join(__dirname, '..', '..', 'components', 'station', 'include', 'station.h'), 'utf8');
  const m = h.match(/kStationHl2PowerMw\[\]\s*=\s*\{([^}]*)\}/);
  assert.ok(m, 'kStationHl2PowerMw not found in station.h');
  assert.deepStrictEqual(Array.from(HL2_POWERS_MW), m[1].split(',').map((x) => parseInt(x, 10)));
});

check('no control for a QMX, or for an HL2 whose firmware does not transmit', () => {
  assert.strictEqual(hl2PowerModel({ radio: '2', hl2_tx_max_mw: '5000', hl2_power_mw: '500' }), null);
  assert.strictEqual(hl2PowerModel({ radio: '6', hl2_power_mw: '500' }), null);
  assert.strictEqual(hl2PowerModel({ radio: '6', hl2_tx_max_mw: '0' }), null);
  assert.strictEqual(hl2PowerModel({}), null);
});

check('an HL2 that transmits: every level up to full power, the setting shown', () => {
  const m = hl2PowerModel({ radio: '6', hl2_tx_max_mw: '5000', hl2_power_mw: '500' });
  assert.deepStrictEqual(mws(m), [2, 100, 500, 1000, 1500, 2000, 2500, 3000, 3500, 4000, 4500, 5000]);
  assert.strictEqual(m.inForce, 500);
  assert.deepStrictEqual(Array.from(m.levels.map((l) => l.label)),
    ['Bench level (about 2 mW)', '0.1 W', '0.5 W', '1 W', '1.5 W', '2 W', '2.5 W', '3 W', '3.5 W', '4 W', '4.5 W', '5 W']);
});

check('a firmware cap: nothing over it is offered, and a setting over it shows as the cap', () => {
  const m = hl2PowerModel({ radio: '6', hl2_tx_max_mw: '500', hl2_power_mw: '5000' });
  assert.deepStrictEqual(mws(m), [2, 100, 500]);
  assert.strictEqual(m.inForce, 500);
  assert.deepStrictEqual(mws(hl2PowerModel({ radio: '6', hl2_tx_max_mw: '750', hl2_power_mw: '2' })), [2, 100, 500]);
});

check('a station that does not say its power shows the bench level', () => {
  assert.strictEqual(hl2PowerModel({ radio: '6', hl2_tx_max_mw: '5000' }).inForce, 2);
});

check('output under the setting is worded for the radio bar, and only when the main board says so', () => {
  const hl2 = (o) => Object.assign({ radio: '6', hl2_tx_max_mw: '5000', hl2_power_mw: '5000' }, o);
  assert.strictEqual(hl2PowerLowText(hl2({ hl2_tx_low_mw: '2100' })), 'reads 2.1 W, set 5 W');
  assert.strictEqual(hl2PowerLowText(hl2({ hl2_tx_low_mw: '467', hl2_power_mw: '1000' })), 'reads 0.47 W, set 1 W');
  assert.strictEqual(hl2PowerLowText(hl2({ hl2_tx_low_mw: '1', hl2_power_mw: '500' })), 'reads 0.00 W, set 0.5 W', 'a meter that read nothing');
  assert.strictEqual(hl2PowerLowText(hl2({ hl2_tx_low_mw: '0' })), '');
  assert.strictEqual(hl2PowerLowText(hl2({})), '', 'firmware that does not say');
  assert.strictEqual(hl2PowerLowText({ radio: '2', hl2_tx_max_mw: '5000', hl2_power_mw: '5000', hl2_tx_low_mw: '2100' }), '', 'not an HL2');
  assert.strictEqual(hl2PowerLowText({ radio: '6', hl2_power_mw: '5000', hl2_tx_low_mw: '2100' }), '', 'an HL2 that does not transmit');
  // The level named is the one in force, under the cap, as the control shows it.
  assert.strictEqual(hl2PowerLowText(hl2({ hl2_tx_max_mw: '1000', hl2_tx_low_mw: '300' })), 'reads 0.30 W, set 1 W');
});

if (failed) { console.log(failed + ' failed'); process.exit(1); }
console.log('all passed');
