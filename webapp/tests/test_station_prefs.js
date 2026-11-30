#!/usr/bin/env node
// Settings that live on the station (docs/architecture/webapp.md, Settings that live on the station): runs
// config_ui.js's own prefsWithPending(), beginConfigWrite(), endConfigWrite() and takeConfig(), the file loaded whole. A key with a write on its
// way keeps the value written, whatever a config reply says, from the moment it is sent until the write is answered;
// every other key, and a reply with nothing pending, is the station's.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

// lastCfg is app.html's global, which config_ui.js writes by name.
const sandbox = {};
vm.createContext(sandbox);
vm.runInContext('var lastCfg = {};', sandbox);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'config_ui.js'), 'utf8'), sandbox);
const C = sandbox.ConfigUi;
const f = C.prefsWithPending;
const plain = (v) => JSON.parse(JSON.stringify(v));

const cfg = { show_bearing: '0', queue_marks: '1', dist_unit: 'km' };
assert.strictEqual(f(cfg, {}), cfg, 'nothing pending: the reply as it is');
assert.deepStrictEqual(plain(f(cfg, { show_bearing: { value: '1', n: 1 } })),
  { show_bearing: '1', queue_marks: '1', dist_unit: 'km' }, 'a pending key keeps the value written, the rest the station\'s');
assert.deepStrictEqual(plain(f(cfg, { show_sent: { value: '0', n: 2 } })).show_sent, '0', 'a key the reply lacks still reads as written');
assert.strictEqual(cfg.show_bearing, '0', 'the reply itself is not changed');

// A write laid over the config the moment it is sent, a band change's lines at once.
C.takeConfig({ band_sel: '3', band3: '7074', listen5: '1' });
const band = C.beginConfigWrite('band3=7076\nband_sel=5');
assert.deepStrictEqual([sandbox.lastCfg.band_sel, sandbox.lastCfg.band3, sandbox.lastCfg.listen5], ['5', '7076', '1'],
  'the write shows at once, each of its lines');
// Two quick writes of one key: the newest shows, and it stays until both are answered.
const w1 = C.beginConfigWrite('listen5=3');
const w2 = C.beginConfigWrite('listen5=2');
C.takeConfig({ band_sel: '3', band3: '7074', listen5: '1' });  // a reply from before any of them landed
assert.strictEqual(sandbox.lastCfg.listen5, '2', 'a late reply does not put the old value back');
C.endConfigWrite(w1);
assert.strictEqual(sandbox.lastCfg.listen5, '2', 'one answered, the other still on its way');
C.endConfigWrite(w2);
C.endConfigWrite(w2);
assert.strictEqual(sandbox.lastCfg.listen5, '1', 'both answered: the station\'s value again (ending twice is once)');
C.endConfigWrite(band);
assert.strictEqual(sandbox.lastCfg.band_sel, '3', 'a write that did not land: the station\'s value');
assert.strictEqual(Object.keys(C.prefPending).length, 0, 'nothing left pending');
console.log('PASS: station prefs');
