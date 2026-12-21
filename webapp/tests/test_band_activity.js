#!/usr/bin/env node
// The slot bar's band activity: runs op_clock.js's own noteActivity(), activityStrip(),
// activityLabel() and the clock cue's functions, so ACTIVITY events (d 8) land in the right slot
// and block, a later slot starts over, an earlier one is dropped, the frequency strip puts each
// cell where the TX cursor would be for that frequency, as tall as the share of the slot it was
// heard, the strip and the "≈N at ≥ -16 dB" label show only for the slot the bar is showing, and the
// label and strip read the signals' span, not their edges.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const src = fs.readFileSync(path.join(__dirname, '..', 'app', 'op_clock.js'), 'utf8');  // op_clock.js, loaded whole

const ctx = {};
for (const name of ['PASSBAND_HZ_MIN', 'PASSBAND_HZ_MAX', 'ACTIVITY_STRIP_MIN', 'ACTIVITY_COUNT_CAP', 'ACTIVITY_LABEL_FROM_MS', 'ACTIVITY_LABEL_TO',
                    'ACTIVITY_QUIET_MAX', 'CLOCK_CUE_MIN_SIGNALS', 'CLOCK_CUE_SLOTS']) {
  const m = new RegExp('\\b' + name + ' = ([0-9.]+)').exec(src);
  assert(m, name + ' not found in op_clock.js');
  ctx[name] = Number(m[1]);
}
{
  // The label's floor is the main board's threshold said as an SNR: FT8_ACTIVITY_THRESHOLD_CODES in the
  // waterfall's 0.5 dB codes, in a 6.25 Hz bin, as dB in 2500 Hz, rounded.
  const m = /\bACTIVITY_MIN_SNR_DB = (-?\d+);/.exec(src);
  assert(m, 'ACTIVITY_MIN_SNR_DB not found in op_clock.js');
  ctx.ACTIVITY_MIN_SNR_DB = Number(m[1]);
  const hdr = fs.readFileSync(path.join(__dirname, '..', '..', 'components', 'ft8_audio_pipeline', 'include', 'ft8_block_activity.h'), 'utf8');
  const codes = Number(/#define FT8_ACTIVITY_THRESHOLD_CODES (\d+)/.exec(hdr)[1]);
  assert.strictEqual(ctx.ACTIVITY_MIN_SNR_DB, Math.round(codes / 2 + 10 * Math.log10(6.25 / 2500)),
    'the label names the threshold the main board counts at');
}
vm.createContext(ctx);
vm.runInContext(src, ctx);

const P = 15000;
const SI = 119267489;
const t0 = SI * P;

// A mask (96 cells, hex in wire byte order) with the given cells on.
const mask = (...cells) => {
  const b = new Array(12).fill(0);
  for (const c of cells) b[c >> 3] |= 1 << (c & 7);
  return b.map((x) => x.toString(16).padStart(2, '0')).join('');
};
// Cells span 200..2900 Hz (28.125 Hz each); the bar spans PASSBAND_HZ_MIN..MAX.
const ev = (si, b, v, m, bm) => ({ d: 8, si: si, bm: bm || 160, b: b, lo: 200, hi: 2900, v: v, m: m });
const xOf = (hz) => (hz - ctx.PASSBAND_HZ_MIN) / (ctx.PASSBAND_HZ_MAX - ctx.PASSBAND_HZ_MIN);

let act = { si: 0, bm: 0, lv: [], mk: [] };
assert.strictEqual(ctx.activityStrip(act, t0 + 5000, P).length, 0, 'nothing before any event');

// Blocks 0-4 are before the span (0.8 s); 5-8 inside it. Cell 10 on in all four; cell 40 in two;
// cell 95 only in block 4, before the span; cell 70 in one of four, a quarter.
act = ctx.noteActivity(act, ev(SI, 0, [1, 1, 1, 1, 1], [mask(), mask(), mask(), mask(), mask(95)]));
assert.strictEqual(ctx.activityStrip(act, t0 + 5000, P).length, 0, 'nothing from before the span');
act = ctx.noteActivity(act, ev(SI, 5, [2, 2, 1, 1], [mask(10, 40), mask(10, 40), mask(10, 70), mask(10)]));
let bars = ctx.activityStrip(act, t0 + 5000, P);
const at = (c) => bars.find((b) => Math.abs(b.x0 - xOf(200 + c * 28.125)) < 1e-9);
assert.strictEqual(bars.length, 9, 'each of cells 10, 40 and 70 stands on itself and the two beside it');
assert.ok(at(9) && at(10) && at(11), 'cell 10 and its neighbours');
assert.strictEqual(at(10).h, 1, 'a cell on in every block heard stands full height');
assert.strictEqual(at(9).h, 1, 'and so does its neighbour: one signal hopping between cells');
assert.strictEqual(at(40).h, 0.5, 'one on in half the blocks, half height');
assert.ok(!at(95), 'nothing from before the span');
assert.ok(Math.abs(at(40).x1 - at(40).x0 - 28.125 / 2800) < 1e-9, 'a cell is 28.125 Hz wide');
assert.ok(at(70), 'a cell on a quarter of the slot is drawn');
// Each channel keeps its own record, routed by the event's md (noteBandEvent()): an FT4 period's index is about twice an
// FT8 slot's, so one record for both made every FT8 event look older after FT4 (bench, 2026-11-21).
{
  const st = { act: { si: 0, bm: 0, lv: [], mk: [] }, act4: { si: 0, bm: 0, lv: [], mk: [] }, tallies: [], decodes: {}, paused: {} };
  const e8 = Object.assign({ d: 8, md: 0 }, ev(119685300, 0, [1], [mask(10)]));
  const e4 = Object.assign({ d: 8, md: 1 }, ev(239370600, 0, [2], [mask(20)]));
  ctx.noteBandEvent(st, e4, 15000);
  ctx.noteBandEvent(st, e8, 15000);
  assert.strictEqual(st.act4.si, 239370600, "FT4's activity in its own record");
  assert.strictEqual(st.act.si, 119685300, "FT8's in its own, though its index is smaller");
  ctx.noteBandEvent(st, Object.assign({ d: 8, md: 0 }, ev(119685301, 0, [1], [mask(10)])), 15000);
  assert.strictEqual(st.act4.si, 239370600, 'an FT8 event leaves the FT4 record alone');
}
const hop = ctx.noteActivity({ si: 0, bm: 0, lv: [], mk: [] },
  ev(SI, 5, [1, 1, 1, 1], [mask(30), mask(31), mask(30), mask(31)]));
bars = ctx.activityStrip(hop, t0 + 5000, P);
assert.strictEqual(at(30).h, 1, 'a station hopping between two cells stands full height');
const speck = [];
for (let k = 0; k < 10; k++) speck.push(k === 3 ? mask(60) : mask());
const noisy = ctx.noteActivity({ si: 0, bm: 0, lv: [], mk: [] }, ev(SI, 5, new Array(10).fill(1), speck));
assert.strictEqual(ctx.activityStrip(noisy, t0 + 5000, P).length, 0,
  'a cell lit in one block of ten is noise, under ACTIVITY_STRIP_MIN, and not drawn');
act = ctx.noteActivity({ si: 0, bm: 0, lv: [], mk: [] }, ev(SI, 5, [2, 2, 1, 1], [mask(10, 40), mask(10, 40), mask(10), mask(10)]));
assert.strictEqual(act.lv[6], 2, 'levels still land for the count');

assert.strictEqual(ctx.activityStrip(act, t0 + P + 100, P).length, 0,
  'the next slot shows nothing until its own events arrive');

const later = ctx.noteActivity(act, ev(SI + 1, 6, [1], [mask(10)]));
bars = ctx.activityStrip(later, t0 + P + 3000, P);
assert.strictEqual(bars.length, 3, 'a later slot starts over');
assert.ok(at(10), 'with its own cells');

const stale = ctx.noteActivity(later, ev(SI, 10, [9], [mask(50)]));
assert.strictEqual(stale.si, SI + 1, 'an earlier slot is dropped');
assert.strictEqual(ctx.activityStrip(stale, t0 + P + 3000, P).length, 3, 'and adds no bar');

const noMask = ctx.noteActivity({ si: 0, bm: 0, lv: [], mk: [] }, { d: 8, si: SI, bm: 160, b: 5, v: [3] });
assert.strictEqual(ctx.activityStrip(noMask, t0 + 5000, P).length, 0, 'levels without masks draw no strip');
assert.strictEqual(noMask.lv[5], 3, 'but still count');

// The label: the median of the blocks inside the signals' span.
const lab = (lv, si) => ctx.activityLabel({ si: si || SI, bm: 160, lv: lv }, t0 + 9000, P);
assert.strictEqual(lab([]), '', 'no label before any block');
assert.strictEqual(lab([0, 0, 0, 0, 20]), '', 'no label from blocks before 0.8 s');
const lv = [];
lv[5] = 12; lv[6] = 14; lv[7] = 13; lv[8] = 40; lv[9] = 0;
assert.strictEqual(lab(lv), '≈13 at \u2265 -16 dB', 'the median, so one burst or gap does not move it, at the floor it counts from');
const quiet = []; quiet[10] = 1; quiet[11] = 2; quiet[12] = 0;
assert.strictEqual(lab(quiet), 'Quiet', "the radio's own noise (1 or 2) reads Quiet");
const three = []; three[10] = 3;
assert.strictEqual(lab(three), '≈3 at \u2265 -16 dB', 'three is a count');
const busy = []; busy[10] = 31; busy[11] = 35; busy[12] = 30;
assert.strictEqual(lab(busy), '≈' + ctx.ACTIVITY_COUNT_CAP + '+ at \u2265 -16 dB', 'past the cap reads N+');
const tail = []; tail[90] = 25;
assert.strictEqual(lab(tail), '', 'blocks after the signals end are not read');
assert.strictEqual(lab(lv, SI - 1), '', 'no label for another slot');

// FT4: 7.5 s slots of 48 ms blocks; the span starts at block 17 (0.8 s).
const P4 = 7500, SI4 = 2 * SI;
const ft4 = ctx.noteActivity({ si: 0, bm: 0, lv: [], mk: [] }, ev(SI4, 20, [3, 4], [mask(5), mask(5, 6)], 48));
bars = ctx.activityStrip(ft4, SI4 * P4 + 3000, P4);
assert.strictEqual(bars.length, 4, 'FT4 blocks land: cells 4 to 7');
assert.strictEqual(at(5).h, 1, 'cell 5 in both FT4 blocks');
assert.strictEqual(at(7).h, 0.5, 'cell 7 beside cell 6, in one');

// The clock cue: signals heard but almost nothing decoded, two received slots running.
const T = (sig, dec, paused) => ({ si: 1, sig: sig, dec: dec, paused: !!paused });
assert.strictEqual(ctx.clockCue([]), '', 'no cue before any slot');
assert.strictEqual(ctx.clockCue([T(20, 1)]), '', 'one slot is not enough');
assert.strictEqual(ctx.clockCue([T(21, 0), T(20, 1)]), 'Clock? 1 decoded of ≈20 signals',
  'two slots of ~20 signals and 0-2 decodes: the 2026-10-27 clock 1.6 s off');
assert.strictEqual(ctx.clockCue([T(20, 1), T(26, 25)]), '', 'a slot that decodes clears it');
assert.strictEqual(ctx.clockCue([T(10, 6), T(8, 6)]), '', 'a real quiet band (40 m) is no cue');
assert.strictEqual(ctx.clockCue([T(2, 0), T(1, 0)]), '', 'no antenna: nothing heard, so no cue');
assert.strictEqual(ctx.clockCue([T(7, 0), T(7, 0)]), '', 'under CLOCK_CUE_MIN_SIGNALS, no cue');
assert.strictEqual(ctx.clockCue([T(20, 0), T(20, 5)]), 'Clock? 5 decoded of ≈20 signals', 'a quarter is still a cue');
assert.strictEqual(ctx.clockCue([T(20, 0), T(20, 6)]), '', 'more than a quarter is not');
assert.strictEqual(ctx.clockCue([T(20, 0), T(20, 0, true)]), '', 'a slot not decoded (PAUSED) is no cue');

// Tallying: a slot is closed with its decodes; one we sent in (no count) is left out.
const heard = []; for (let k = 5; k < 60; k++) heard[k] = 20;
let tallies = ctx.tallySlot([], { si: SI, bm: 160, lv: heard }, P, { [SI]: 1 }, {});
assert.strictEqual(tallies.length, 1, 'a received slot is tallied');
assert.strictEqual(tallies[0].sig, 20, 'with its count');
assert.strictEqual(tallies[0].dec, 1, 'and its decodes');
const txTail = []; for (let k = 82; k < 94; k++) txTail[k] = 2;
tallies = ctx.tallySlot(tallies, { si: SI + 1, bm: 160, lv: txTail }, P, {}, {});
assert.strictEqual(tallies.length, 1, 'a slot we sent in is not a received slot');
tallies = ctx.tallySlot(tallies, { si: SI + 2, bm: 160, lv: heard }, P, {}, {});
assert.strictEqual(ctx.clockCue(tallies), 'Clock? 0 decoded of ≈20 signals', 'the TX slot between does not break the run');
for (let i = 0; i < 6; i++) tallies = ctx.tallySlot(tallies, { si: SI + 3 + i, bm: 160, lv: heard }, P, {}, {});
assert.strictEqual(tallies.length, 4, 'only the newest few are kept');

// Replay: the 2026-10-27 20 m and 40 m session, trimmed to slots, decode counts and levels
// (fixtures/clock_off_2026-10-27.jsonl). After a reflash the clock sat about 1.6 s off for ten
// slots (about 20 signals, 0-2 decodes) until a QMX power cycle; then busy 20 m, 40 m, the
// antenna pulled for five slots and put back. The cue is on for exactly the bad-clock slots.
const lines = fs.readFileSync(path.join(__dirname, 'fixtures', 'clock_off_2026-10-27.jsonl'), 'utf8')
  .split('\n').filter(Boolean).map((l) => JSON.parse(l));
let st = { act: { si: 0, bm: 0, lv: [] }, tallies: [], decodes: {}, paused: {} };
const cued = [];
let lastSi = 0;
for (const e of lines) {
  st = ctx.noteBandEvent(st, e, P);
  const t = st.tallies[st.tallies.length - 1];
  if (t && t.si !== lastSi) {
    lastSi = t.si;
    if (ctx.clockCue(st.tallies)) cued.push(t.si % 10000);
  }
}
assert.deepStrictEqual(cued, [699, 700, 701, 702, 703, 704, 705, 706, 707, 708],
  'the cue shows for the ten bad-clock slots and no others');

// An FT4 QSO beside FT8 (2026-11-08): each FT4 transmission makes the P4 skip the FT8 slot it falls in
// (an UNDECODED event, d 9, why 1), which still heard signals. Not decoded is not a failed decode, so no
// cue; and FT4's own decodes and skips (sl 75, FT4 period numbers) count toward no FT8 slot.
{
  const heard = Array(90).fill(20);
  let s = { act: { si: 0, bm: 0, lv: [] }, tallies: [], decodes: {}, paused: {} };
  const ev = [];
  for (let k = 0; k < 4; k++) {
    const si = SI + k;
    ev.push({ d: 8, si, bm: 160, lo: 0, hi: 0, v: heard, m: [] });
    ev.push({ d: 1, si: 2 * si + 1, sl: 75, x: 'CQ K8DXR EN90' });
    ev.push({ d: 9, si: 2 * si + 1, sl: 75, why: 1 });
    ev.push({ d: 9, si, sl: 150, why: 1 });
  }
  ev.push({ d: 8, si: SI + 4, bm: 160, lo: 0, hi: 0, v: heard, m: [] });
  for (const e of ev) s = ctx.noteBandEvent(s, e, P);
  assert.strictEqual(s.tallies.length >= 2, true, 'the skipped slots are tallied');
  assert.strictEqual(s.tallies.every((t) => t.paused), true, 'UNDECODED marks each as not decoded');
  assert.strictEqual(ctx.clockCue(s.tallies), '', 'so an FT4 QSO shows no clock cue');
  assert.strictEqual(Object.keys(s.decodes).length, 0, 'and FT4 decodes count toward no FT8 slot');
}

// Decodes that come after the next slot's activity has begun (an HL2 on four channels, 2026-12-20: slot N's
// decodes 1 to 3 s into slot N+1) still count toward their slot: a busy band that decodes is no cue.
{
  const heard = Array(90).fill(25);
  let s = { act: { si: 0, bm: 0, lv: [] }, tallies: [], decodes: {}, paused: {} };
  for (let k = 0; k < 4; k++) {
    s = ctx.noteBandEvent(s, { d: 8, si: SI + k, bm: 160, b: 0, lo: 0, hi: 0, v: heard.slice(0, 7), m: [] }, P);
    if (k) for (let n = 0; n < 20; n++) s = ctx.noteBandEvent(s, { d: 1, si: SI + k - 1, sl: 150, x: 'CQ K8DXR EN90' }, P);
    s = ctx.noteBandEvent(s, { d: 8, si: SI + k, bm: 160, b: 7, lo: 0, hi: 0, v: heard.slice(7), m: [] }, P);
  }
  assert.deepStrictEqual(s.tallies.map((t) => [t.si - SI, t.dec]), [[0, 20], [1, 20]],
    'each slot is closed a slot late, with the decodes that came after it ended');
  assert.strictEqual(ctx.clockCue(s.tallies), '', 'so late decodes show no clock cue');
}

// A slot the decoder was still busy for (why 2) heard signals and decoded nothing; it is no sign of the
// clock either. An FT4 UNDECODED marks no FT8 slot, whatever its number.
{
  const heard = Array(90).fill(20);
  let s = { act: { si: 0, bm: 0, lv: [] }, tallies: [], decodes: {}, paused: {} };
  for (let k = 0; k < 3; k++) {
    s = ctx.noteBandEvent(s, { d: 8, si: SI + k, bm: 160, lo: 0, hi: 0, v: heard, m: [] }, P);
    s = ctx.noteBandEvent(s, { d: 9, si: SI + k, sl: 150, why: 2 }, P);
  }
  s = ctx.noteBandEvent(s, { d: 8, si: SI + 3, bm: 160, lo: 0, hi: 0, v: heard, m: [] }, P);
  assert.strictEqual(s.tallies.every((t) => t.paused), true, 'a busy slot is marked not decoded');
  assert.strictEqual(ctx.clockCue(s.tallies), '', 'so it shows no clock cue');
  s = ctx.noteBandEvent(s, { d: 9, si: SI + 3, sl: 75, why: 1 }, P);
  assert.strictEqual(!!s.paused[SI + 3], false, 'an FT4 slot not decoded marks no FT8 slot');
}

console.log('band activity OK');
