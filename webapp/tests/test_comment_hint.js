#!/usr/bin/env node
// Settings › Station's line under Comment (docs/architecture/webapp.md, Settings › Station): settings_ui.js's
// own commentPreview() fills /Radio and /Grid as the main board does when it logs, so the default
// "micro-FT8 / /Radio" no longer reads as the words a QSO will carry. /Radio is the radio's own first word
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

assert.strictEqual(p('micro-FT8 / /Radio', false, 'QMX 60-15m', 'EM10cg'), 'micro-FT8 / QMX', "a new station's comment on a QMX");
assert.strictEqual(p('micro-FT8 / /Radio', false, 'QMX+ 160-6m', 'EM10cg'), 'micro-FT8 / QMX+', 'a QMX+ names itself');
assert.strictEqual(p('micro-FT8 / /Radio', false, '', 'EM10cg'), 'micro-FT8 / QMX', 'before the radio is read: QMX, as the main board logs');
assert.strictEqual(p('micro-FT8 / /Radio', true, '', 'EM10cg'), 'micro-FT8 / HL2', 'an HL2, which reports no model');
assert.strictEqual(p('TNX /Radio /Grid', false, 'QMX 60-15m', 'EM10'), 'TNX QMX EM10', 'both macros, every time they appear');
assert.strictEqual(p('/Radio /Radio', false, 'QMX 60-15m', ''), 'QMX QMX');
assert.strictEqual(p('micro-ft8 / QMX', false, 'QMX 60-15m', 'EM10'), '', 'no macro: nothing to show, the comment is what logs');
assert.strictEqual(p('', false, 'QMX 60-15m', 'EM10'), '', 'an empty comment');

// Standard is the comment the main board starts a station with, by its own source; any other is Custom, and so is
// Standard's own text once the operator has picked Custom to change it.
const S = ctx.SettingsUi;
const repo = path.join(__dirname, '..', '..');
const name = /#define MICROFT8_APP_NAME "([^"]+)"/.exec(fs.readFileSync(path.join(repo, 'components/porta_proto/include/app_name.h'), 'utf8'))[1];
const rest = /s\.comment1 = MICROFT8_APP_NAME "([^"]*)";/.exec(fs.readFileSync(path.join(repo, 'poe_p4/main/porta_host.cpp'), 'utf8'))[1];
assert.strictEqual(S.COMMENT_STANDARD, name + rest, "Standard is the main board's default");
assert.strictEqual(S.commentChoice(S.COMMENT_STANDARD, false), '', 'a new station shows Standard');
assert.strictEqual(S.commentChoice(S.COMMENT_STANDARD, true), '*', 'Custom, picked and not typed in yet');
assert.strictEqual(S.commentChoice('micro-ft8 / HL2', false), '*', 'a comment of its own is Custom');
assert.strictEqual(S.commentChoice('', false), '*', 'so is an empty one');

// The line sits under the Comment field.
const i = src.indexOf('<input id=comment1');
assert(i > 0 && src.indexOf('<p id=commentHint class=setnote></p>', i) - i < 300, 'the line is right under Comment');
console.log('PASS: comment hint');
