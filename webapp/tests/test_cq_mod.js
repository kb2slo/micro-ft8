#!/usr/bin/env node
// The CQ's modifier on Settings › Station (webapp.md, Settings › Station; autoseq.md, The CQ's
// modifier): runs settings_ui.js's own cqModOk() and cqModChoice() and op_queue.js's cqSendsText(). The accepted and
// refused modifiers are the vectors host_mock/test_station.cpp holds station_cq_mod_ok() to, so
// the sheet refuses what the main board refuses.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const src = fs.readFileSync(path.join(__dirname, '..', 'app', 'app.html'), 'utf8');


const sb = { lastCfg: {} };
vm.createContext(sb);
// The CQ modifier's check and Type's choice: settings_ui.js, loaded whole after app_name.js, as the page loads them.
['app_name.js', 'settings_ui.js'].forEach((f) => vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', f), 'utf8'), sb));
['cqModOk', 'cqModChoice', 'CQ_MOD_PRESETS'].forEach((n) => { sb[n] = sb.SettingsUi[n]; });
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_queue.js'), 'utf8'), sb);  // cqSendsText(): op_queue.js, loaded whole

// The same vectors as host_mock/test_station.cpp.
for (const m of ['', 'DX', 'POTA', 'SOTA', 'QRP', 'HI', 'AK', 'A', 'TEST', '123', '000']) {
  assert.strictEqual(sb.cqModOk(m), true, 'accepted: "' + m + '"');
}
for (const m of ['POTAS', 'D X', 'DX1', '12', '1234', '1A', 'dx', 'CQ DX', '-', 'US-1']) {
  assert.strictEqual(sb.cqModOk(m), false, 'refused: "' + m + '"');
}

// Type shows a modifier offered by name as itself, any other as Other, and stays on Other while
// the operator has picked it and not yet typed one.
assert.strictEqual(sb.cqModChoice('', false), '');
assert.strictEqual(sb.cqModChoice('DX', false), 'DX');
assert.strictEqual(sb.cqModChoice('POTA', false), 'POTA');
assert.strictEqual(sb.cqModChoice('HI', false), '*');
assert.strictEqual(sb.cqModChoice('123', false), '*');
assert.strictEqual(sb.cqModChoice('DX', true), '*');
assert.strictEqual(sb.cqModChoice('', true), '*');

// Every option Type offers by name is one the page's own check accepts, and is in the markup.
for (const m of sb.CQ_MOD_PRESETS) {
  assert.strictEqual(sb.cqModOk(m), true, m);
  assert(src.includes('<option value=' + m + '>CQ ' + m + '</option>'), 'Type offers CQ ' + m);
}

// The Sends text is what autoseq's generate_cq_text_into() renders.
sb.lastCfg = { call: 'KB2SLO', grid: 'EM10cg', cq_mod: '' };
assert.strictEqual(sb.cqSendsText(), 'CQ KB2SLO EM10');
sb.lastCfg.cq_mod = 'DX';
assert.strictEqual(sb.cqSendsText(), 'CQ DX KB2SLO EM10');
sb.lastCfg.cq_mod = 'HI';
assert.strictEqual(sb.cqSendsText(), 'CQ HI KB2SLO EM10');

console.log('PASS: the CQ modifier check, Type\'s choice and the Sends text');
