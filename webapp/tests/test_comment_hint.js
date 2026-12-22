#!/usr/bin/env node
// Settings › Station's line under Comment (docs/architecture/webapp.md, Settings › Station): settings_ui.js's
// own commentPreview() fills /Radio and /Grid as the main board does when it logs, so the default
// "micro-FT8 /Radio" no longer reads as the words a QSO will carry. /Radio is the radio's own first word
// for itself, or HL2 on an HL2, the same rule as adif_radio_name() (components/qso_log/adif_logger.cpp, host_mock).
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const src = fs.readFileSync(path.join(__dirname, '..', 'app', 'app.html'), 'utf8');
const ctx = vm.createContext({});
['app_name.js', 'settings_ui.js'].forEach((f) => vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', f), 'utf8'), ctx));  // loaded whole, as the page loads them
const p = ctx.SettingsUi.commentPreview;

assert.strictEqual(p('micro-FT8 /Radio', false, 'QMX 60-15m', 'EM10cg'), 'micro-FT8 QMX', "a new station's comment on a QMX");
assert.strictEqual(p('micro-FT8 /Radio', false, 'QMX+ 160-6m', 'EM10cg'), 'micro-FT8 QMX+', 'a QMX+ names itself');
assert.strictEqual(p('micro-FT8 /Radio', false, '', 'EM10cg'), 'micro-FT8 QMX', 'before the radio is read: QMX, as the main board logs');
assert.strictEqual(p('micro-FT8 /Radio', true, '', 'EM10cg'), 'micro-FT8 HL2', 'an HL2, which reports no model');
assert.strictEqual(p('TNX /Radio /Grid', false, 'QMX 60-15m', 'EM10'), 'TNX QMX EM10', 'both macros, every time they appear');
assert.strictEqual(p('/Radio /Radio', false, 'QMX 60-15m', ''), 'QMX QMX');
assert.strictEqual(p('micro-ft8 / QMX', false, 'QMX 60-15m', 'EM10'), '', 'no macro: nothing to show, the comment is what logs');
assert.strictEqual(p('', false, 'QMX 60-15m', 'EM10'), '', 'an empty comment');

// The line sits under the Comment field.
const i = src.indexOf('<input id=comment1');
assert(i > 0 && src.indexOf('<p id=commentHint class=setnote></p>', i) - i < 200, 'the line is right under Comment');
console.log('PASS: comment hint');
