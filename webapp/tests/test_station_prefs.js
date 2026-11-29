#!/usr/bin/env node
// Settings that live on the station (docs/architecture/webapp.md, Settings that live on the station): runs
// app.html's own prefsWithPending(), beginConfigWrite(), endConfigWrite() and takeConfig(). A key with a write on its
// way keeps the value written, whatever a config reply says, from the moment it is sent until the write is answered;
// every other key, and a reply with nothing pending, is the station's.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const src = fs.readFileSync(path.join(__dirname, '..', 'app', 'app.html'), 'utf8');
function extractFunction(text, name) {
  const start = text.indexOf('function ' + name + '(');
  assert(start !== -1, 'function not found in app.html: ' + name);
  let depth = 0, i = text.indexOf('{', start);
  for (; i < text.length; i++) {
    if (text[i] === '{') depth++;
    if (text[i] === '}' && --depth === 0) { i++; break; }
  }
  return text.slice(start, i);
}
const sandbox = {};
vm.createContext(sandbox);
vm.runInContext('var prefPending = {}; var stationCfg = null; var lastCfg = {};\n' +
  ['prefsWithPending', 'takeConfig', 'beginConfigWrite', 'endConfigWrite'].map((n) => extractFunction(src, n)).join('\n'), sandbox);
const f = sandbox.prefsWithPending;
const plain = (v) => JSON.parse(JSON.stringify(v));

const cfg = { show_bearing: '0', queue_marks: '1', dist_unit: 'km' };
assert.strictEqual(f(cfg, {}), cfg, 'nothing pending: the reply as it is');
assert.deepStrictEqual(plain(f(cfg, { show_bearing: { value: '1', n: 1 } })),
  { show_bearing: '1', queue_marks: '1', dist_unit: 'km' }, 'a pending key keeps the value written, the rest the station\'s');
assert.deepStrictEqual(plain(f(cfg, { show_sent: { value: '0', n: 2 } })).show_sent, '0', 'a key the reply lacks still reads as written');
assert.strictEqual(cfg.show_bearing, '0', 'the reply itself is not changed');

// A write laid over the config the moment it is sent, a band change's lines at once.
vm.runInContext('lastCfg = {}; stationCfg = null; prefPending = {};', sandbox);
sandbox.takeConfig({ band_sel: '3', band3: '7074', listen5: '1' });
const band = sandbox.beginConfigWrite('band3=7076\nband_sel=5');
assert.deepStrictEqual([sandbox.lastCfg.band_sel, sandbox.lastCfg.band3, sandbox.lastCfg.listen5], ['5', '7076', '1'],
  'the write shows at once, each of its lines');
// Two quick writes of one key: the newest shows, and it stays until both are answered.
const w1 = sandbox.beginConfigWrite('listen5=3');
const w2 = sandbox.beginConfigWrite('listen5=2');
sandbox.takeConfig({ band_sel: '3', band3: '7074', listen5: '1' });  // a reply from before any of them landed
assert.strictEqual(sandbox.lastCfg.listen5, '2', 'a late reply does not put the old value back');
sandbox.endConfigWrite(w1);
assert.strictEqual(sandbox.lastCfg.listen5, '2', 'one answered, the other still on its way');
sandbox.endConfigWrite(w2);
sandbox.endConfigWrite(w2);
assert.strictEqual(sandbox.lastCfg.listen5, '1', 'both answered: the station\'s value again (ending twice is once)');
sandbox.endConfigWrite(band);
assert.strictEqual(sandbox.lastCfg.band_sel, '3', 'a write that did not land: the station\'s value');
assert.strictEqual(Object.keys(sandbox.prefPending).length, 0, 'nothing left pending');
console.log('PASS: station prefs');
