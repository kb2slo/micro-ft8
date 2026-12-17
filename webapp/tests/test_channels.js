#!/usr/bin/env node
// The channels listened to (docs/architecture/webapp.md, Band and frequency): app.html's own listenMask(),
// bandBothFit(), bandChannels(), listenedChannels(), listenChipTap() and listenedLabel(), against the real
// bands.js. The same cases as station_plan() in host_mock/test_channel_entries.cpp: FT8 alone by default, FT4
// beside FT8 where a QMX's window holds both, FT4 alone on any band, 15 m and 10 m included, and both where they
// do not fit read as FT8 alone, on an HL2 as on a QMX. The app's window bounds are held to qmx_iq_channel.h's
// numbers and hl2_rx_frontend.h's.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const root = path.join(__dirname, '..', '..');
const src = fs.readFileSync(path.join(root, 'webapp', 'app', 'app.html'), 'utf8');
const ctx = vm.createContext({});
vm.runInContext(fs.readFileSync(path.join(root, 'webapp', 'app', 'bands.js'), 'utf8'), ctx);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'helpers.js'), 'utf8'), ctx);
// The channels' own functions and constants, bandFreq() among them: op_band.js, loaded whole.
const bandSrc = fs.readFileSync(path.join(__dirname, '..', 'app', 'op_band.js'), 'utf8');
vm.runInContext(bandSrc, ctx);
const plain = (v) => JSON.parse(JSON.stringify(v));
const B = { m40: 3, m20: 5, m15: 7, m10: 9 };

// The window: qmx_iq_channel.h puts FT8's channel 13.5 kHz above the LO, a channel 1.5 kHz either side, and the
// window's edge 21 kHz from the LO. FT4's dial may then sit from 33 kHz below FT8's to 6 kHz above it.
const hdr = fs.readFileSync(path.join(root, 'components', 'radio_control', 'include', 'qmx_iq_channel.h'), 'utf8');
const num = (n) => parseFloat(hdr.match(new RegExp(n + ' = ([0-9.]+)'))[1]);
const centre = num('kQmxIqFt8CenterHz'), edge = num('kQmxIqWindowEdgeHz'), half = num('kQmxIqChannelHalfHz');
assert.strictEqual(ctx.QMX_FT4_BESIDE_MAX_HZ, edge - half - centre, "the app's upper bound is the header's");
assert.strictEqual(ctx.QMX_FT4_BESIDE_MIN_HZ, -(edge - half) - centre, "the app's lower bound is the header's");

// Which bands hold both on a QMX: every band but 15 m and 10 m.
const fits = ctx.BANDS.filter((b) => ctx.bandBothFit({ radio: '2' }, b.i)).map((b) => b.name);
assert.deepStrictEqual(plain(fits), ['160m', '80m', '60m', '40m', '30m', '20m', '17m', '12m', '6m', '2m'],
                       'a QMX hears FT8 and FT4 together on every band but 15 m and 10 m');
// An HL2: the two dials up to 34 kHz apart, hl2_rx_frontend.h's edge less a channel's 3 kHz, twice, its NCO midway.
const hl2Hdr = fs.readFileSync(path.join(root, 'components', 'hl2_proto', 'include', 'hl2_rx_frontend.h'), 'utf8');
const hl2Num = (n) => parseFloat(hl2Hdr.match(new RegExp(n + ' = ([0-9.]+)'))[1]);
assert.strictEqual(ctx.HL2_FT4_BESIDE_MAX_HZ, 2 * (hl2Num('kHl2IqWindowEdgeHz') - 2 * hl2Num('kHl2IqChannelHalfHz')),
                   "the app's HL2 bound is the header's");
const hl2Fits = ctx.BANDS.filter((b) => ctx.bandBothFit({ radio: '6' }, b.i)).map((b) => b.name);
assert.deepStrictEqual(plain(hl2Fits), plain(fits), 'an HL2 hears both on the bands a QMX does');
assert.strictEqual(ctx.bandBothFit({ radio: '6', ft4band5: '14108' }, B.m20), true, 'an HL2, FT4 34 kHz above FT8: inside');
assert.strictEqual(ctx.bandBothFit({ radio: '6', ft4band5: '14108.1' }, B.m20), false, 'a tenth of a kHz more: outside');
assert.strictEqual(ctx.bandBothFit({ radio: '6', ft4band5: '14040' }, B.m20), true, 'and 34 kHz below');
assert.strictEqual(ctx.bandBothFit({ radio: '6', ft4band5: '14039.9' }, B.m20), false, 'but no further');
assert.strictEqual(ctx.bandBothFit({ radio: '9' }, B.m20), false, 'a radio not known hears one channel');

// The channels.
assert.deepStrictEqual(plain(ctx.bandChannels({}, B.m20)),
  [{ mode: 'FT8', khz: 14074, dial_hz: 14074000, on: true }, { mode: 'FT4', khz: 14080, dial_hz: 14080000, on: false }],
  'FT8 alone by default');
assert.deepStrictEqual(plain(ctx.bandChannels({ listen5: '3' }, B.m20)).map((c) => c.on), [true, true], 'both on 20 m');
assert.deepStrictEqual(plain(ctx.bandChannels({ listen7: '2' }, B.m15)).map((c) => c.on), [false, true],
                       'FT4 alone on 15 m');
assert.deepStrictEqual(plain(ctx.bandChannels({ listen7: '3' }, B.m15)).map((c) => c.on), [true, false],
                       'both where they do not fit read as FT8 alone, as the main board plans it');
assert.deepStrictEqual(plain(ctx.bandChannels({ listen5: '3', radio: '6' }, B.m20)).map((c) => c.on), [true, true],
                       'both on 20 m on an HL2');
assert.deepStrictEqual(plain(ctx.bandChannels({ listen7: '3', radio: '6' }, B.m15)).map((c) => c.on), [true, false],
                       'and on 15 m an HL2 too reads both as FT8 alone');
assert.deepStrictEqual(plain(ctx.bandChannels({ listen5: '9' }, B.m20)).map((c) => c.on), [true, false],
                       'anything but 1, 2 or 3 is FT8 alone');
assert.deepStrictEqual(plain(ctx.bandChannels({}, 99)), [], 'no band, no channels');
assert.deepStrictEqual(plain(ctx.listenedChannels({ band_sel: '9', listen9: '2' })),
                       [{ mode: 'FT4', khz: 28180, dial_hz: 28180000, on: true }], 'FT4 alone on 10 m, at 28.180');

// A tap on a chip.
const tap = (cfg, idx, mode) => plain(ctx.listenChipTap(cfg, idx, mode));
assert.deepStrictEqual(tap({}, B.m20, 'FT4'), { mask: 3, note: '' }, 'adding FT4 where it fits listens to both');
assert.deepStrictEqual(tap({ listen5: '3' }, B.m20, 'FT8'), { mask: 2, note: '' }, 'dropping FT8 leaves FT4 alone');
assert.strictEqual(tap({}, B.m20, 'FT8').mask, 1, 'the last channel stays on');
assert.strictEqual(tap({}, B.m20, 'FT8').note, 'The station listens to at least one channel.');
const sw = tap({}, B.m15, 'FT4');
assert.strictEqual(sw.mask, 2, 'on 15 m, FT4 replaces FT8');
assert.strictEqual(sw.note, 'On 15m FT8 and FT4 are 66 kHz apart, and the radio hears one at a time: FT4 replaces FT8, ' +
                   'and the dial moves to 21.140 MHz.');
assert.strictEqual(tap({ listen9: '2' }, B.m10, 'FT8').mask, 1, 'on 10 m, FT8 replaces FT4');

// FT4's own dial (ft4band<N>): it moves FT4's channel and decides whether both fit.
assert.strictEqual(ctx.bandFt4Khz({}, B.m20), 14080, 'unset: the band\'s standard FT4 dial');
assert.strictEqual(ctx.bandFt4Khz({ ft4band5: '14079.5' }, B.m20), 14079.5, 'set: its own');
assert.deepStrictEqual(plain(ctx.bandChannels({ listen5: '3', ft4band5: '14079.5' }, B.m20))[1],
                       { mode: 'FT4', khz: 14079.5, dial_hz: 14079500, on: true }, "FT4's channel at its own dial");
assert.strictEqual(ctx.bandBothFit({ ft4band5: '14080' }, B.m20), true, 'FT4 6 kHz above FT8: the edge, inside');
assert.strictEqual(ctx.bandBothFit({ ft4band5: '14081' }, B.m20), false, 'FT4 7 kHz above FT8: outside');
assert.deepStrictEqual(plain(ctx.bandChannels({ listen5: '3', ft4band5: '14090' }, B.m20)).map((c) => c.on), [true, false],
                       'both with FT4 moved out of the window read as FT8 alone');
assert.deepStrictEqual(plain(ctx.listenedChannels({ band_sel: '7', listen7: '2', ft4band7: '21142' })),
                       [{ mode: 'FT4', khz: 21142, dial_hz: 21142000, on: true }], 'FT4 alone on 15 m at a dial of its own');

// The radio bar's channels.
assert.strictEqual(ctx.listenedLabel({ band_sel: '5' }), 'FT8 14.074 MHz');
assert.strictEqual(ctx.listenedLabel({ band_sel: '5', listen5: '3' }), 'FT8 14.074 · FT4 14.080');
assert.strictEqual(ctx.listenedLabel({ band_sel: '3', listen3: '3' }), 'FT8 7.074 · FT4 7.0475');
assert.strictEqual(ctx.listenedLabel({}), '', 'no config yet');

// The radio bar's first line, split while two channels are listened to.
assert.deepStrictEqual(plain(ctx.radioBarSplit('20m \u00b7 FT8 14.074 \u00b7 FT4 14.080', '20m', { band_sel: '5', listen5: '3' })),
                       { groups: [{ band: '20m', lines: ['FT8 14.074', 'FT4 14.080'] }] }, 'both: the band, then a line a channel');
// An HL2 listening to another band names it too, with its own channels.
assert.deepStrictEqual(plain(ctx.radioBarSplit('40m \u00b7 FT8 7.074 MHz', '40m', { radio: '6', band_sel: '3', rx_bands: '20', listen5: '3' })),
                       { groups: [{ band: '40m', lines: ['FT8 7.074'] }, { band: '20m', lines: ['FT8 14.074', 'FT4 14.080'] }] },
                       'every band the station works, the operating band first');
assert.strictEqual(ctx.radioBarSplit('40m \u00b7 FT8 7.074 MHz', '40m', { radio: '2', band_sel: '3', rx_bands: '20' }), null, 'a QMX has no other band');
assert.strictEqual(ctx.radioBarSplit('20m \u00b7 FT8 14.074 MHz', '20m', { band_sel: '5' }), null, 'one channel: one line');
assert.strictEqual(ctx.radioBarSplit('SWR protection tripped', '20m', { band_sel: '5', listen5: '3' }), null,
                   "a state's own line is left whole");

// The VFO line: the radio's dial, and where each channel listened to sits from it.
assert.strictEqual(ctx.vfoLine({ band_sel: '5', listen5: '3' }, null), null, 'nothing reported yet: no line');
assert.deepStrictEqual(plain(ctx.vfoLine({ band_sel: '5', listen5: '3' }, { hz: 14074000 })),
                       { vfo: '14.074', notes: ['FT4 is heard 6 kHz above it'] }, 'both on 20 m: FT4 6 kHz above the VFO');
assert.deepStrictEqual(plain(ctx.vfoLine({ band_sel: '3', listen3: '3' }, { hz: 7074000 })),
                       { vfo: '7.074', notes: ['FT4 is heard 26.5 kHz below it'] }, "40 m: FT4 below FT8's dial");
assert.deepStrictEqual(plain(ctx.vfoLine({ band_sel: '5', listen5: '2' }, { hz: 14080000 })),
                       { vfo: '14.08', notes: [] }, 'FT4 alone: its dial is the VFO, nothing to explain');
assert.deepStrictEqual(plain(ctx.vfoLine({ band_sel: '5' }, { hz: 0, want: 14074000 })).vfo, '14.074',
                       'before the radio reports, the dial the main board set');

// The chips sit under the band grid, above the frequency row.
const grid = src.indexOf('<div id=opBandGrid');
assert(grid > 0 && src.indexOf('id=opListenChips', grid) < src.indexOf('<div id=opFreqRow class=frqrow>', grid),
       'the chips, between the band grid and the frequency row');
// A frequency row per channel: FT8's, then FT4's, each labelled with its mode.
const r8 = src.indexOf('<div id=opFreqRow class=frqrow>'), r4 = src.indexOf('<div id=opFt4FreqRow class=frqrow hidden>');
assert(r8 > 0 && r4 > r8, "FT8's row, then FT4's, hidden until FT4 is listened to");
assert(src.indexOf('<span class=frqmode>FT4</span>', r4) - r4 < 80, "FT4's row names its mode");
assert(/FT4: \{ row: 'opFt4FreqRow'[^}]*key: 'ft4band'/.test(bandSrc), "FT4's row writes ft4band<N>");
assert(/FT8: \{ row: 'opFreqRow'[^}]*key: 'band'/.test(bandSrc), "FT8's row writes band<N>");
// Other bands listened to, an HL2's second receiver (rx_bands): the model behind the drawer's second row of chips.
assert.strictEqual(ctx.HL2_RECEIVERS, hl2Num('kHl2RxReceivers'), "the app's receiver count is the header's");
const two = { radio: '6', band_sel: '3', active_bands: '80 40 30 20', rx_bands: '80', listen1: '3' };
assert.deepStrictEqual(plain(ctx.rxBandChips(two)).map((c) => c.band.name + (c.on ? '+' : '-') + ' ' + c.modes),
  ['80m+ FT8 + FT4', '30m- FT8', '20m- FT8'], 'a chip per active band but the operating one, with what each listens to');
assert.deepStrictEqual(plain(ctx.rxBandChips(Object.assign({}, two, { radio: '2' }))), [], 'none on a radio with one receiver');
assert.deepStrictEqual(plain(ctx.rxBandChips(Object.assign({}, two, { active_bands: '40 20' }))).map((c) => c.band.name + (c.on ? '+' : '-')),
  ['80m+', '20m-'], 'a band listened to that is no longer active keeps its chip, so it can be turned off');
assert.deepStrictEqual(plain(ctx.rxBandsListened(Object.assign({}, two, { rx_bands: '40 80m' }))).map((b) => b.name), ['80m'],
  'the operating band is not listened to beside itself');
assert.deepStrictEqual(plain(ctx.rxBandsListened(Object.assign({}, two, { radio: '2' }))), [], 'and a QMX listens to none');
assert.strictEqual(ctx.rxBandTap(two, 80).lines, 'rx_bands=', 'a tap on the band listened to turns it off');
assert.strictEqual(ctx.rxBandTap(two, 80).adds, null);
assert.strictEqual(ctx.rxBandTap(two, 30).lines, 'rx_bands=30', 'with both receivers in use, a tap on another band switches to it');
assert.strictEqual(ctx.rxBandTap(two, 30).adds.name, '30m');
assert.strictEqual(ctx.rxBandTap(Object.assign({}, two, { rx_bands: '' }), 20).lines, 'rx_bands=20', 'and a tap with none turns one on');
// The CQ band (cq_band): any band the station listens to, chosen without moving the radio or what it receives.
{
  const cq80 = Object.assign({}, two, { cq_band: '1' });  // the radio on 40 m, 80 m beside it and the CQ band
  assert.strictEqual(ctx.operatingBandIdx(two), 3, 'the radio\'s band until one is chosen');
  assert.strictEqual(ctx.operatingBandIdx(cq80), 1, 'another band listened to is the operating band');
  assert.strictEqual(ctx.radioBandIdx(cq80), 3, 'and the radio stays where it is');
  assert.strictEqual(ctx.operatingBandIdx(Object.assign({}, cq80, { rx_bands: '' })), 3, 'not a band no longer listened to');
  assert.strictEqual(ctx.operatingBandIdx(Object.assign({}, cq80, { radio: '2' })), 3, 'and never on a QMX');
  assert.deepStrictEqual(plain(ctx.rxBandsListened(cq80)).map((b) => b.name), ['40m'], 'the radio\'s own band is then the other band');
  assert.strictEqual(ctx.operatingBandLines(two, 1), 'cq_band=1', 'a band already listened to: one line, nothing retuned');
  assert.strictEqual(ctx.operatingBandLines(cq80, 3), 'cq_band=3', 'and back to the radio\'s band the same way');
  assert.strictEqual(ctx.operatingBandLines(two, 5), 'band_sel=5', 'a band not listened to replaces the operating band');
  assert.strictEqual(ctx.operatingBandLines(cq80, 5), 'rx_bands=20\ncq_band=5', 'and where the CQ band is the second receiver\'s, replaces that');
  assert.strictEqual(ctx.operatingBandLines(Object.assign({}, two, { radio: '2' }), 5), 'band_sel=5', 'a QMX changes band as ever');
  assert.strictEqual(ctx.rxBandTap(cq80, 40).lines, 'band_sel=1\nrx_bands=', 'turning the radio\'s band off leaves the CQ band as the radio\'s');
  assert.strictEqual(ctx.rxBandTap(cq80, 30).lines, 'band_sel=4\nrx_bands=80', 'and a tap on another band puts it in the radio\'s place');
  const split = ctx.radioBarSplit('80m \u00b7 FT8 3.573 \u00b7 FT4 3.575', '80m', cq80);
  assert.deepStrictEqual(plain(split).groups.map((g) => g.band), ['80m', '40m'], 'the bar names the CQ band first');
}
// An other band's channels change from its own row: what ends is what is queued on that band alone.
{
  ctx.txHud = null;
  ctx.queue = { 3: { dxcall: 'K1ABC', dial_hz: 3575000, mode: 1 }, 4: { dxcall: 'W9XYZ', dial_hz: 7047500, mode: 1 } };
  const ends = ctx.listenChangeEnds(two, 1, 1);  // 80 m from both to FT8 alone
  assert.deepStrictEqual(Array.from(ends.ids), ['3'], 'the FT4 entry on 80 m, not the one on 40 m');
  ctx.queue = {};
}
// Receive only (rx_only_bands): a band the station never keys on.
{
  const rx = Object.assign({}, two, { rx_only_bands: '80' });
  assert.strictEqual(ctx.bandRxOnly(rx, 1), true);
  assert.strictEqual(ctx.bandRxOnly(rx, 3), false);
  assert.strictEqual(ctx.rxOnlyValue(rx, 80, false), '', 'RX/TX again');
  assert.strictEqual(ctx.rxOnlyValue(two, 80, true), '80');
  assert.strictEqual(ctx.rxOnlyValue(rx, 30, true), '80 30', 'in band order');
  assert.strictEqual(plain(ctx.rxBandChips(rx))[0].rxOnly, true, 'its chip says so');
  assert.strictEqual(ctx.rxBandNoteText(rx), 'The station calls CQ on 40m. It listens to 80m and never transmits there.');
  assert.strictEqual(ctx.rxBandNoteText(two), 'The station calls CQ on 40m, and replies there and on 80m.');
}
// Transmit beside another band: the main board moves the radio's low-pass for a transmission, so the station goes
// on transmitting on the operating band whichever band it adds.
const band = (n) => ctx.BANDS.filter((b) => b.n === n)[0];
const opOn = (n, rx) => Object.assign({}, two, { band_sel: String(band(n).i), rx_bands: rx });
assert.strictEqual(ctx.rxBandAddText(opOn(80, ''), band(40)), 'The station replies to stations on 40m too, and goes on calling CQ on 80m.');
// Turning a band off ends the QSOs on it, and no others.
{
  const q = { 3: { dxcall: 'K1ABC', dial_hz: 3573000, mode: 0 }, 4: { dxcall: 'W9XYZ', dial_hz: 7074000, mode: 0 }, 5: { dxcall: 'CQ', dial_hz: 7074000, mode: 0 } };
  const off = ctx.rxBandOffEnds(q, 80);
  assert.deepStrictEqual(Array.from(off.ids), ['3'], 'the entry on 80 m');
  assert(/K1ABC/.test(off.ends.join(' ')) && !/W9XYZ|CQ/.test(off.ends.join(' ')), off.ends.join(' '));
  assert.strictEqual(ctx.rxBandOffEnds(q, 20).ids.length, 0, 'none on a band with no entry');
}
assert.strictEqual(ctx.rxBandHeard(two, 3573.0).name, '80m', 'a decode on the other band is replied to there');
assert.strictEqual(ctx.rxBandHeard(two, 7074.0), null, 'one on the operating band is not');
assert.strictEqual(ctx.rxBandHeard(two, 14074.0), null, 'nor one on a band not listened to');
const rxRow = src.indexOf('id=opRxBandChips');
assert(rxRow > src.indexOf('id=opListenChips') && rxRow < r8, "the other bands' chips, under the channel chips");
console.log('PASS: channels');
