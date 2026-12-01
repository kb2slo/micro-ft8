// When the one-time Add to Home Screen hint is due (homeScreenHintDue(), webapp/app/page.js; docs/architecture/
// webapp.md, Home Screen): only in an iPhone's Safari tab (navigator.standalone false), until Got it is tapped.

'use strict';
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const sb = {};
vm.createContext(sb);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'page.js'), 'utf8'), sb);  // page.js, loaded whole

assert.strictEqual(sb.homeScreenHintDue(false, false), true, 'an iPhone Safari tab, not dismissed: shown');
assert.strictEqual(sb.homeScreenHintDue(false, true), false, 'Got it tapped: not again');
assert.strictEqual(sb.homeScreenHintDue(true, false), false, 'opened from the Home Screen: nothing to say');
assert.strictEqual(sb.homeScreenHintDue(undefined, false), false, 'not iOS Safari (no navigator.standalone): never');

console.log('PASS: Home Screen hint');
