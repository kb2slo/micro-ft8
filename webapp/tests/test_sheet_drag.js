#!/usr/bin/env node
// sheet_drag.js's rule for a drag let go (docs/architecture/webapp.md, Sheets close by a drag): a third of the
// sheet's height closes it, 160 px on a tall one, or a flick downward that has gone 24 px; less goes back.
'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const ctx = {};
vm.createContext(ctx);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'sheet_drag.js'), 'utf8'), ctx);
const { closes } = vm.runInContext('SheetDrag', ctx);

assert.strictEqual(closes(0, 300, 0), false, 'no drag');
assert.strictEqual(closes(-20, 300, 2), false, 'upward');
assert.strictEqual(closes(99, 300, 0), false, 'short of a third');
assert.strictEqual(closes(100, 300, 0), true, 'a third');
assert.strictEqual(closes(159, 900, 0), false, 'a tall sheet: short of 160 px');
assert.strictEqual(closes(160, 900, 0), true, 'a tall sheet: 160 px, not a third of it');
assert.strictEqual(closes(30, 300, 0.6), true, 'a flick');
assert.strictEqual(closes(20, 300, 2), false, 'a flick that went nowhere');
assert.strictEqual(closes(30, 300, 0.3), false, 'a slow short drag');
assert.strictEqual(closes(60, 300, -1), false, 'let go moving back up');
console.log('test_sheet_drag: ok');
