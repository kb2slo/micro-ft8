#!/usr/bin/env node
// Settings that live on the station (docs/architecture/webapp.md, Settings that live on the station): runs
// app.html's own prefsWithPending(). A key with a write on its way keeps the value written, whatever a config
// reply says; every other key, and a reply with nothing pending, is the station's.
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
vm.runInContext(extractFunction(src, 'prefsWithPending'), sandbox);
const f = sandbox.prefsWithPending;
const plain = (v) => JSON.parse(JSON.stringify(v));

const cfg = { show_bearing: '0', queue_marks: '1', dist_unit: 'km' };
assert.strictEqual(f(cfg, {}), cfg, 'nothing pending: the reply as it is');
assert.deepStrictEqual(plain(f(cfg, { show_bearing: { value: '1', n: 1 } })),
  { show_bearing: '1', queue_marks: '1', dist_unit: 'km' }, 'a pending key keeps the value written, the rest the station\'s');
assert.deepStrictEqual(plain(f(cfg, { show_sent: { value: '0', n: 2 } })).show_sent, '0', 'a key the reply lacks still reads as written');
assert.strictEqual(cfg.show_bearing, '0', 'the reply itself is not changed');
console.log('PASS: station prefs');
