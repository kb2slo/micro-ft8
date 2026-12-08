#!/usr/bin/env node
// Settings › Radio & bands (docs/architecture/webapp.md): runs settings_ui.js's own radioKeptText(), the
// file loaded whole: the line that says which radio the bands and amplifier settings are kept for, from
// the config reply's radio_id (docs/architecture/main_board.md, The settings file).
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const box = { FwUpdates: {}, APP_NAME: 'micro-FT8' };
vm.createContext(box);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'settings_ui.js'), 'utf8'), box);
const { radioKeptText } = box.SettingsUi;

let failed = 0;
function check(name, fn) {
  try { fn(); console.log('PASS  ' + name); } catch (e) { failed++; console.log('FAIL  ' + name + '\n      ' + e.message); }
}

check('a radio that said who it is: named, with its model', () => {
  assert.strictEqual(radioKeptText({ radio: '2', radio_id: 'qmx:0123-ABCD', radio_model: 'QMX+ 160-6m' }),
    'Bands and amplifier settings are kept for this radio: QMX+ 160-6m · 0123-ABCD.');
  assert.strictEqual(radioKeptText({ radio: '2', radio_id: 'qmx:0123-ABCD' }),
    'Bands and amplifier settings are kept for this radio: 0123-ABCD.');
});

check('a radio known only by its model says so', () => {
  // The main board cuts the model down to a section name's letters: "QMX+ 160-6m" is "QMX+160-6m".
  assert.strictEqual(radioKeptText({ radio: '2', radio_id: 'qmx:QMX+160-6m', radio_model: 'QMX+ 160-6m' }),
    'Bands and amplifier settings are kept for this model of radio: QMX+ 160-6m.');
});

check('before a radio has said who it is, and an HL2 by its MAC', () => {
  assert.strictEqual(radioKeptText({ radio: '2', radio_id: 'qmx' }),
    'Bands and amplifier settings are kept for each radio. This one has not said which it is yet.');
  assert.strictEqual(radioKeptText({ radio: '6', radio_id: 'hl2' }),
    'Bands and amplifier settings are kept for each radio. This one has not said which it is yet.');
  assert.strictEqual(radioKeptText({ radio: '6', radio_id: 'hl2:001C2D0513DD' }),
    'Bands and amplifier settings are kept for this radio: HL2 \u00b7 001C2D0513DD.');
});

check('a station that does not say: no line', () => {
  assert.strictEqual(radioKeptText({ radio: '2' }), '');
  assert.strictEqual(radioKeptText({}), '');
});

if (failed) { console.log(failed + ' failed'); process.exit(1); }
console.log('all passed');
