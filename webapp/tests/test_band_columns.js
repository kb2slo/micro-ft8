#!/usr/bin/env node
// A row of slot bars and a column of decodes per band (docs/architecture/webapp.md, A row of bars per band):
// op_clock.js's own bandHeads(), decodeCols(), colBarsModel(), barChannels() and noteBandEvent(), and op_decodes.js's decodeColumns(). Two bands listened to on a
// wide screen make two columns, in band order, and anything else one; each column's bars are its band's channels',
// each with its own activity by its place in the list, the one on the air named by the TX status's dial and the rest
// muted; a slot goes to its band's column and what we sent to the band it went out on; and the top bars and the clock
// cue read the first FT8 and FT4 channels alone, so a second band's signals and decodes are not the first's.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const ctx = vm.createContext({ lastCfg: {} });
const load = (f) => vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', f), 'utf8'), ctx);
['helpers.js', 'bands.js'].forEach(load);
vm.runInContext('var SLOT_MS = 15000;', ctx);
['op_band.js', 'op_clock.js', 'op_decodes.js'].forEach(load);
const plain = (v) => JSON.parse(JSON.stringify(v));

const TWO = { channels: 'FT8@14074 FT4@14080 FT8@7074 FT4@7047.5' };  // the station's order: the radio's band first

// A column per band for two to four bands on a screen that fits them all, in band order whatever the list's.
const names = (cfg, fit) => { const c = ctx.decodeCols(cfg, fit); return c && plain(c).map((g) => g.band.name); };
const THREE = { channels: 'FT8@14074 FT8@7074 FT8@21074' }, FOUR = { channels: 'FT8@14074 FT8@7074 FT8@21074 FT8@28074' };
const FIVE = { channels: 'FT8@14074 FT8@7074 FT8@21074 FT8@28074 FT8@10136' };
assert.deepStrictEqual(names(TWO, 2), ['40m', '20m'], 'two bands, room for two: a column each, in band order');
assert.deepStrictEqual(names(TWO, 4), ['40m', '20m'], 'two bands, room for four: still a column each');
assert.strictEqual(names(TWO, 1), null, 'a narrow screen: one column');
assert.strictEqual(names({ channels: 'FT8@14074 FT4@14080' }, 4), null, 'one band: one column, however wide');
assert.deepStrictEqual(names(THREE, 3), ['40m', '20m', '15m'], 'three bands, room for three: a column each');
assert.strictEqual(names(THREE, 2), null, 'three bands, room for two: one column, not some bands sharing');
assert.deepStrictEqual(names(FOUR, 4), ['40m', '20m', '15m', '10m'], 'four bands, room for four: a column each');
assert.strictEqual(names(FOUR, 3), null, 'four bands, room for three: one column');
assert.strictEqual(names(FIVE, 4), null, 'five bands: one column, however wide');
assert.strictEqual(ctx.DECODE_COLS_MOST, 4);
// A row of bars per band whenever more than one is listened to, whatever the width.
const heads = (cfg) => { const g = ctx.bandHeads(cfg); return g && plain(g).map((x) => x.band.name); };
assert.deepStrictEqual(heads(TWO), ['40m', '20m'], 'two bands: a row of bars each');
assert.deepStrictEqual(heads({ channels: 'FT8@14074 FT8@7074 FT8@21074' }), ['40m', '20m', '15m'], 'three bands: three rows');
assert.strictEqual(heads({ channels: 'FT8@14074 FT4@14080' }), null, "one band: the top row's bars alone");
assert.strictEqual(ctx.DECODE_COL_REM, 26);
assert(/@media \(min-width:52rem\)\{\s*body\.dcols/.test(fs.readFileSync(path.join(__dirname, '..', 'app', 'app.html'), 'utf8')),
  "the styles' breakpoint is the script's");

// A slot goes to its band's column, what we sent to the band it went out on; the list's order is kept.
{
  const e = [{ slot: { band: '20m', ts: 5 } }, { sent: { fq: 7074000, ts: 4 } }, { slot: { band: '40m', ts: 3 } },
             { sent: { fq: 0, ts: 2 } }, { slot: { freqKhz: '14074.0', ts: 1 } }, { slot: { band: '15m', ts: 0 } }];
  const cols = plain(ctx.decodeColumns(e, ['40m', '20m'])).map((c) => c.band + ':' + c.entries.map((x) => (x.slot || x.sent).ts).join(','));
  assert.deepStrictEqual(cols, ['40m:4,3,2,0', '20m:5,1'],
    "each entry in its band's column; a sent line with no dial, and a slot of neither band, in the first");
}

// The top bars' channels: the first FT8 and the first FT4 in the list.
assert.deepStrictEqual(plain(ctx.barChannels(TWO)), { ft8: 0, ft4: 1, dial: 14074000 });
assert.deepStrictEqual(plain(ctx.barChannels({ channels: 'FT4@14080 FT8@7074' })), { ft8: 1, ft4: 0, dial: 7074000 });
assert.deepStrictEqual(plain(ctx.barChannels({ channels: 'FT8@7056 FT8@7074 FT4@7047.5 FT8@14074' })),
  { ft8: 1, ft4: 2, dial: 7074000 }, "the band's standard FT8 dial before a lower one, and before another band's");
assert.deepStrictEqual(plain(ctx.barChannels({ channels: 'FT8@7056 FT8@7090' })), { ft8: 0, ft4: -1, dial: 7056000 },
  'neither standard: the first');

// Activity: every channel keeps its own record; act, act4 and the tally are the top bars' channels' alone.
const P = 15000, SI = 119267489, now = SI * P + 6000;
const mask = (cell) => { const b = new Array(12).fill(0); b[cell >> 3] |= 1 << (cell & 7); return b.map((x) => ('0' + x.toString(16)).slice(-2)).join(''); };
const act = (ch, md, si, level) => ({ d: 8, ch, md, si, bm: 160, b: 5, lo: 200, hi: 2900, v: new Array(7).fill(level), m: new Array(7).fill(mask(40)) });
{
  const own = ctx.barChannels(TWO);
  let st = { act: { si: 0, bm: 0, lv: [], mk: [] }, act4: { si: 0, bm: 0, lv: [], mk: [] }, tallies: [], decodes: {}, paused: {} };
  st = ctx.noteBandEvent(st, act(0, 0, SI, 9), P, own);
  st = ctx.noteBandEvent(st, act(2, 0, SI, 4), P, own);
  assert.strictEqual(ctx.activityCount(st.act, P), 9, "the top FT8 bar is the first FT8 channel's, not the second band's");
  assert.strictEqual(ctx.activityCount(st.byCh[2], P), 4, "the second band's FT8 channel keeps its own");
  st = ctx.noteBandEvent(st, { d: 1, si: SI, sl: 150, fq: 14074000 }, P, own);
  st = ctx.noteBandEvent(st, { d: 1, si: SI, sl: 150, fq: 7074000 }, P, own);
  assert.strictEqual(st.decodes[SI], 1, "another band's decode is not counted against the first band's signals");
  // Without the channels (no config yet), every event counts, as before.
  let all = { act: { si: 0, bm: 0, lv: [], mk: [] }, act4: { si: 0, bm: 0, lv: [], mk: [] }, tallies: [], decodes: {}, paused: {} };
  all = ctx.noteBandEvent(all, { d: 1, si: SI, sl: 150, fq: 7074000 }, P);
  assert.strictEqual(all.decodes[SI], 1);

  // The columns' bars.
  const groups = ctx.decodeCols(TWO, 2), list = ctx.listenedChannels(TWO);
  const bars = (onAir, txMode) => ctx.slotBarsModel(TWO, null, onAir, now, {}, txMode);
  const texts = (m) => plain(m).map((c) => c.band + ': ' + c.bars.map((b) => b.text + (b.onAir ? '!' : '') + (b.muted ? '~' : '')).join(' | '));
  let m = ctx.colBarsModel(groups, list, bars(false), 0, st.byCh, now, true, '', '');
  assert.deepStrictEqual(texts(m), ['40m: FT8 ≈4 | FT4', '20m: FT8 ≈9 | FT4'], 'each bar its own channel\'s count; none yet for FT4');
  assert.deepStrictEqual(plain(m).map((c) => c.bars.map((b) => b.ch)), [[2, 3], [0, 1]], "a bar's channel is its place in the station's list");
  assert(plain(m)[0].bars[0].strip.length > 0 && plain(m)[0].bars[1].strip.length === 0, 'a strip where its channel heard signals');
  // On the air on 20 m's FT8: that bar carries the readout, every other is muted.
  m = ctx.colBarsModel(groups, list, bars(true, 'FT8'), 14074000, st.byCh, now, true, '5.0 W · SWR 1.2', '');
  assert.deepStrictEqual(texts(m), ['40m: FT8 RX muted~ | FT4 RX muted~', '20m: FT8 5.0 W · SWR 1.2! | FT4 RX muted~']);
  assert(plain(m).every((c) => c.bars.every((b) => b.strip.length === 0)), 'no strip while one transmits');
  // Tune and a sweep name no dial: the first channel of a band that transmits, and one bar only.
  m = ctx.colBarsModel(ctx.decodeCols(Object.assign({ rx_only_bands: '40' }, TWO), 2), list, bars(true, undefined), 0, st.byCh, now, true, 'SWR sweep running', '');
  assert.deepStrictEqual(texts(m), ['40m: FT8 RX muted~ | FT4 RX muted~', '20m: FT8 SWR sweep running! | FT4 RX muted~']);
  assert.strictEqual(plain(m)[0].rxOnly, true);
  // A receive cue is the first bar's; not live, no counts.
  m = ctx.colBarsModel(groups, list, bars(false), 0, st.byCh, now, false, '', 'No audio · HL2 starting');
  assert.deepStrictEqual(texts(m), ['40m: No audio · HL2 starting | FT4', '20m: FT8 | FT4']);
  assert.strictEqual(plain(m)[0].bars[0].warn, true);
}
// A place in the list that was an FT4 channel and is now an FT8 one: its record starts again, though an FT4
// period's number is twice an FT8 slot's and would otherwise outrank every FT8 event that follows.
{
  let st = { act: { si: 0, bm: 0, lv: [], mk: [] }, act4: { si: 0, bm: 0, lv: [], mk: [] }, tallies: [], decodes: {}, paused: {} };
  st = ctx.noteBandEvent(st, act(1, 1, SI * 2, 7), P / 2, { ft8: 0, ft4: 1, dial: 7074000 });
  st = ctx.noteBandEvent(st, act(1, 0, SI, 5), P, { ft8: 0, ft4: -1, dial: 7074000 });
  assert.strictEqual(st.byCh[1].si, SI, 'the FT8 slot is taken, not dropped as older than the FT4 period');
  assert.strictEqual(ctx.activityCount(st.byCh[1], P), 5, 'and its count is the FT8 channel\'s');
  st = ctx.noteBandEvent(st, act(1, 0, SI, 6), P, { ft8: 0, ft4: -1, dial: 7074000 });
  assert.strictEqual(st.byCh[1].lv.filter((x) => x === 6).length, 7, 'the same mode goes on in the same record');
}
// Rows' Slot bars switch: on, they always show; off, for a receive cue, and for a transmission or a slot one muted
// only where the ring is not there to say it.
{
  assert.strictEqual(ctx.slotBarsShown(true, '', false, false), true, 'on: shown');
  assert.strictEqual(ctx.slotBarsShown(false, '', false, true), false, 'off, receiving: hidden');
  assert.strictEqual(ctx.slotBarsShown(false, '', true, true), false, 'off, on the air beside the ring: still hidden');
  assert.strictEqual(ctx.slotBarsShown(false, '', true, false), true, 'off, on the air with no ring yet: the readout shows');
  assert.strictEqual(ctx.slotBarsShown(false, 'No audio · HL2 starting', false, true), true, 'off, a receive cue: it shows, ring or not');
}
// The ring: FT8's slot outside and FT4's inside; the mode on the air red with the readout cut short, the other grey.
{
  const rx = [{ mode: 'FT8', frac: 0.5, parity: 1 }, { mode: 'FT4', frac: 0.25, parity: 0 }];
  let m = ctx.slotRingModel(rx, null, false);
  assert.deepStrictEqual(m.rings.map((r) => [r.mode, r.frac, r.state]), [['FT8', 0.5, 'rx'], ['FT4', 0.25, 'rx']], 'receiving: a ring a mode');
  assert.strictEqual(m.text, '', 'and no text');
  assert.strictEqual(m.air, '', 'nothing on the air: the other tabs\' row is not coloured');
  assert.strictEqual(m.say, 'FT8 odd, FT4 even', 'a screen reader hears each parity');
  const tx = [{ mode: 'FT8', frac: 0.5, onAir: true }, { mode: 'FT4', frac: 0.25, muted: true }];
  m = ctx.slotRingModel(tx, { text: '4.9 W \u00b7 SWR 1.30', dead: false }, false);
  assert.deepStrictEqual(m.rings.map((r) => r.state), ['tx', 'muted'], 'on the air: its ring red, the other muted');
  assert.strictEqual(m.text, '4.9 W \u00b7 1.30', 'power and SWR, without the word');
  assert.strictEqual(m.air, 'tx', 'and the other tabs\' row is red');
  assert.strictEqual(m.say, 'FT8 transmitting, FT4 RX muted. 4.9 W \u00b7 SWR 1.30', 'said whole');
  assert.strictEqual(ctx.slotRingModel(tx, { text: '0.0 W \u00b7 no RF', dead: true }, false).rings[0].state, 'dead', 'keyed with no RF: amber');
  assert.strictEqual(ctx.slotRingModel(tx, null, true).rings[0].state, 'halt', 'halted: amber');
  assert.strictEqual(ctx.slotRingModel(tx, null, true).air, 'halt', 'and the row with it');
  m = ctx.slotRingModel(rx, null, false, 'No audio \u00b7 HL2 starting');
  assert.deepStrictEqual([m.text, m.air], ['No audio \u00b7 HL2 starting', ''], 'a receive cue is the text, on no colour');
  assert.strictEqual(m.say, 'FT8 odd, FT4 even. No audio \u00b7 HL2 starting', 'and said');
  assert.strictEqual(ctx.slotRingModel(tx, { text: 'SWR sweep running', dead: false }, false).text, 'Sweep', 'a sweep is named');
  assert.strictEqual(ctx.slotRingModel([{ mode: 'FT8', frac: 0.1 }], null, false).rings.length, 1, 'FT8 alone: one ring');
  assert.strictEqual(ctx.slotRingModel([{ mode: 'FT8', blank: true }], null, false).rings[0].frac, 0, 'no word from the station: empty');
}
console.log('PASS: band columns');
