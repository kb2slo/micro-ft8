#!/usr/bin/env node
// What Listen's page would list from a recorded waterfall, before and after a change to findSignals().
//
//   python3 tools/listen_probe.py --rate 384000 --center 9627500 --view 9500000 9755000 --seconds 90 --rows 31m.rows
//   node tools/listen_replay.js [--before <git ref>] 31m.rows 9500000 9755000 [<rows> <lo> <hi> ...]
//
// Each recording is played a row at a time into a hold, as the page does, through webapp/app/listen_core.js as
// it is in the tree and as it is at the ref (default main), with a look once a second from the third. For
// each broadcast station either lists: its most dB over the floor, the looks that listed it before > after,
// and the second each first did, or NEVER. Recordings are not kept in the tree: a band is another band tomorrow.
'use strict';
const fs = require('fs'), vm = require('vm'), path = require('path');
const { execFileSync } = require('child_process');

const root = path.join(__dirname, '..');
const app = (file) => fs.readFileSync(path.join(root, 'webapp', 'app', file), 'utf8');
const at = (ref, file) => execFileSync('git', ['-C', root, 'show', ref + ':webapp/app/' + file], { encoding: 'utf8', maxBuffer: 1 << 26 });
function core(read) {
  const ctx = vm.createContext({});
  vm.runInContext(read('bands.js'), ctx);
  vm.runInContext(read('listen_core.js'), ctx);
  return vm.runInContext('ListenCore', ctx);
}

const args = process.argv.slice(2);
let ref = 'main';
if (args[0] === '--before') { ref = args[1]; args.splice(0, 2); }
if (args.length === 0 || args.length % 3) {
  console.error('usage: listen_replay.js [--before <git ref>] <file.rows> <view lo, Hz> <view hi, Hz> ...');
  process.exit(2);
}
const before = core((f) => at(ref, f)), after = core(app);
const BINS = 1024, ROWS_A_SECOND = 5;
for (let a = 0; a < args.length; a += 3) {
  const buf = fs.readFileSync(args[a]), lo = +args[a + 1], hi = +args[a + 2];
  const rows = Math.floor(buf.length / BINS), hb = before.newHold(BINS, 15), ha = after.newHold(BINS, 15), seen = {};
  let looks = 0;
  for (let r = 0; r < rows; r++) {
    const row = new Uint8Array(buf.buffer, buf.byteOffset + r * BINS, BINS);
    before.holdRow(hb, row);
    after.holdRow(ha, row);
    if (r < 3 * ROWS_A_SECOND || r % ROWS_A_SECOND) continue;
    looks++;
    const note = (list, key) => list.filter((s) => s.kind === 'am').forEach((s) => {
      const e = seen[s.tune.hz] = seen[s.tune.hz] || { db: 0, before: 0, after: 0, beforeAt: null, afterAt: null };
      e.db = Math.max(e.db, Math.round(s.db));
      e[key]++;
      if (e[key + 'At'] === null) e[key + 'At'] = r / ROWS_A_SECOND;
    });
    note(before.findSignals(hb, lo, hi, 0), 'before');
    note(after.findSignals(ha, lo, hi, 0), 'after');
  }
  console.log(path.basename(args[a]) + ': ' + looks + ' looks, ' + ref + ' > the tree');
  Object.keys(seen).sort((x, y) => x - y).forEach((hz) => {
    const e = seen[hz], when = (t) => (t === null ? 'NEVER' : t + ' s');
    console.log('  ' + hz / 1000 + ' kHz, ' + e.db + ' dB: ' + e.before + ' > ' + e.after + ' looks, first at ' + when(e.beforeAt) + ' > ' + when(e.afterAt));
  });
}
