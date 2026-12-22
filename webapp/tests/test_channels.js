#!/usr/bin/env node
// The channels listened to (docs/architecture/webapp.md, Band and frequency): Station's `channels`, one list, as
// op_band.js reads and writes it against the real bands.js. The list parsed and written back; grouped by band in band
// order; the station's band_room and band_alone read; each change to the list (a band tap's add or replace, +'s add
// and the Replace it offers after a refusal, a removal, a new frequency); what a change ends, and only that; the
// channel on the air and Tune's, as the station names them; the channels Call CQ offers; the radio bar's first line,
// one band and several; the VFO line; a typed frequency; and the drawer, one for every radio: what a band chip does
// with one band listened to and with several, the chips per band (any number of channels of a mode) and what a tap on
// one writes, a band's +, a frequency row, and what Tune tunes. No radio test is in it: no receiver count or window,
// nor how many channels of a mode a band holds: the station's band_room, band_alone and refusals say the rest.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const app = path.join(__dirname, '..', 'app');
const src = fs.readFileSync(path.join(app, 'app.html'), 'utf8');
const ctx = vm.createContext({});
vm.runInContext(fs.readFileSync(path.join(app, 'bands.js'), 'utf8'), ctx);
vm.runInContext(fs.readFileSync(path.join(app, 'helpers.js'), 'utf8'), ctx);
const bandSrc = fs.readFileSync(path.join(app, 'op_band.js'), 'utf8');
vm.runInContext(bandSrc, ctx);
const queueSrc = fs.readFileSync(path.join(app, 'op_queue.js'), 'utf8');
vm.runInContext(queueSrc, ctx);
const plain = (v) => JSON.parse(JSON.stringify(v));
const toks = (list) => ctx.serializeChannels(list);
const L = (text) => ctx.parseChannels(text);
const band = (n) => ctx.BANDS.filter((b) => b.n === n)[0];

// ---- The list, read and written ----
assert.deepStrictEqual(plain(L('FT8@14074 FT4@14080')).map((c) => [c.mode, c.khz, c.dial_hz, c.band.name]),
  [['FT8', 14074, 14074000, '20m'], ['FT4', 14080, 14080000, '20m']], 'each a mode, a dial and the band it is on');
assert.deepStrictEqual(plain(L('FT4@7047.5')).map((c) => c.dial_hz), [7047500], 'a tenth of a kHz');
assert.deepStrictEqual(plain(L('')), [], 'no list yet');
assert.deepStrictEqual(plain(L('FT8@14074  JT65@14076 FT4@14080.25 FT8@ ft8@7074 FT4@28180')).map((c) => c.mode + c.khz),
  ['FT814074', 'FT428180'], 'what is not a channel is skipped: another mode, two decimals, no dial, lower case');
assert.strictEqual(toks(L('FT8@14074 FT4@7047.5 FT8@28074.0')), 'FT8@14074 FT4@7047.5 FT8@28074',
  'written back with at most one decimal, none for a whole kHz');
assert.strictEqual(ctx.khzText(14074.04), '14074', 'kept to a tenth');
assert.strictEqual(ctx.radioBandIdx({ channels: 'FT8@28074 FT8@14074' }), 9, "the radio's band is the first channel's");
assert.strictEqual(ctx.radioBandIdx({}), -1, 'none before the config');
assert.strictEqual(ctx.currentDockFreqKhz({ channels: 'FT4@21140 FT8@7074' }), 21140, "the radio's dial: the first channel's");
assert.strictEqual(ctx.currentDockFreqKhz({}), null);
assert.strictEqual(ctx.listenedChannels({ channels: 'FT8@14074 FT4@14080 FT8@28074' }).length, 3,
  'every channel, on every band');

// Normalized as the station keeps it: the radio's band first, FT8 then FT4, then the other bands in band order.
assert.strictEqual(toks(ctx.normalizeChannels(L('FT8@28074 FT4@7047.5 FT4@28180 FT8@7074 FT8@3573'))),
  'FT8@28074 FT4@28180 FT8@3573 FT8@7074 FT4@7047.5');

// Grouped by band in band order, whichever band is the radio's, each saying whether it is receive only.
const groups = (cfg) => plain(ctx.channelGroups(cfg)).map((g) => g.band.name + (g.rxOnly ? '(rx)' : '') + ':' +
  g.channels.map((c) => c.mode + '@' + c.khz).join(','));
assert.deepStrictEqual(groups({ channels: 'FT8@28074 FT8@14074 FT4@14080', rx_only_bands: '10' }),
  ['20m:FT8@14074,FT4@14080', '10m(rx):FT8@28074']);
assert.deepStrictEqual(groups({}), []);

// ---- band_room: what the station would take beside the list, by band; the page reads it and decides nothing ----
assert.deepStrictEqual(plain(ctx.bandRoom({ band_room: '80:2 40:2 30:2 20:0 15:1 10:1 bad 6:9' })),
  { 80: 2, 40: 2, 30: 2, 20: 0, 15: 1, 10: 1 });
assert.deepStrictEqual(plain(ctx.bandRoom({})), {}, 'none said: undefined for every band');
assert.deepStrictEqual(plain(ctx.bandAlone({ band_alone: '40:2 20:2 15:1 10:1' })), { 40: 2, 20: 2, 15: 1, 10: 1 },
  'band_alone: the same format');
['HL2_RECEIVERS', 'bandBothFit', 'rxBandsOffered', 'QMX_FT4_BESIDE_MIN_HZ', 'HL2_FT4_BESIDE_MAX_HZ', 'operatingBandIdx',
 'cq_band', 'band_sel', 'rx_bands', 'ft4band', "'listen'"].forEach((n) => {
  assert(bandSrc.indexOf(n) < 0, 'op_band.js decides nothing about capacity and names no removed key: ' + n);
});
// One drawer for every radio: what it offers follows from the list and band_room, never from which radio it is.
assert.strictEqual((bandSrc.match(/radio\)? *[!=]={1,2} *'\d'/g) || []).length, 0, 'no radio test in op_band.js');
['channelListDrawer', 'addChannelModel', 'addChoice', 'replaceBandOptions', 'renderChannelList', 'choices'].forEach((n) => {
  assert(bandSrc.indexOf(n) < 0, 'the channel list drawer, its Add channel sheet and its "in place of?" are gone: ' + n);
});
// What the station says is not worked out here: no second write on a refusal, no channel guessed from the queue, and
// nothing that knows a band holds one channel of a mode (maintainer, 2026-12-17).
['fallback', 'plusChoice', 'tuneDial', 'not built yet', 'a second is'].forEach((n) => {
  assert(bandSrc.indexOf(n) < 0, 'op_band.js does not carry: ' + n);
});

// ---- Changes to the list, each the whole list to write ----
const list = L('FT8@14074 FT4@14080 FT8@28074');
const ft8 = (khz) => ctx.makeChannel('FT8', khz), ft4 = (khz) => ctx.makeChannel('FT4', khz);
assert.strictEqual(toks(ctx.channelsAdd(list, ft8(7074))), 'FT8@14074 FT4@14080 FT8@7074 FT8@28074', 'a band added, in its place');
assert.strictEqual(toks(ctx.channelsAdd([], ft8(7074))), 'FT8@7074', 'the first channel');
assert.strictEqual(toks(ctx.channelsAdd(list, ft4(28180))), 'FT8@14074 FT4@14080 FT8@28074 FT4@28180', 'a mode added on a band');
assert.strictEqual(toks(ctx.channelsRemove(list, ft4(14080))), 'FT8@14074 FT8@28074');
assert.strictEqual(toks(ctx.channelsRemove(list, ft8(14074))), 'FT4@14080 FT8@28074', "the radio's band keeps its place while it has one");
assert.strictEqual(toks(ctx.channelsRemove(L('FT8@14074 FT8@28074'), ft8(14074))), 'FT8@28074', 'and the next band is the radio\'s then');
assert.strictEqual(toks(ctx.channelsRetune(list, ft4(14080), 14081.5)), 'FT8@14074 FT4@14081.5 FT8@28074', 'a new frequency, in place');
assert.strictEqual(toks(ctx.channelsReplace(list, ft8(28074), ft4(28180))), 'FT8@14074 FT4@14080 FT4@28180', "+'s replace");

// ---- What a change ends: what is on a channel it removes, by dial and mode, and nothing else ----
{
  const q = { 1: { dxcall: 'K9ABC', dial_hz: 14074000, mode: 0 }, 2: { dxcall: 'W1AW', dial_hz: 14080000, mode: 1 },
              3: { dxcall: 'CQ', dial_hz: 28074000, mode: 0 }, 4: { dxcall: 'N0CALL', dial_hz: 14074000, mode: 1 } };
  const ends = (after, air) => plain(ctx.channelChangeEnds(q, list, after, air || null));
  assert.deepStrictEqual(ends(ctx.channelsRemove(list, ft4(14080))),
    { ids: ['2'], tx: false, ends: ['ends your QSO with W1AW'] }, 'FT4 dropped: the FT4 entry there, not FT8\'s');
  assert.deepStrictEqual(ends(ctx.channelsRemove(list, ft8(28074))).ends, ['ends your CQ'], 'the CQ on the channel removed');
  assert.deepStrictEqual(ends(ctx.channelsAdd(list, ft8(7074))), { ids: [], tx: false, ends: [] }, 'adding ends nothing');
  assert.deepStrictEqual(ends(ctx.channelsRetune(list, ft8(14074), 14075)).ids, ['1'],
    'a new frequency drops the old dial: what is on it ends');
  assert.strictEqual(ends(ctx.channelsRemove(list, ft8(28074)), { mode: 'FT8', dial_hz: 28074000 }).tx, true,
    'a transmission on the air on the channel dropped is stopped');
  assert.strictEqual(ends(ctx.channelsRemove(list, ft8(28074)), { mode: 'FT8', dial_hz: 14074000 }).tx, false,
    'one on another channel is not');
  assert.deepStrictEqual(plain(ctx.channelChangeEnds({ 5: { dxcall: 'K1ABC', dial_hz: 0, mode: 0 } }, list, [], null)).ids, [],
    'an entry with no dial is on no channel');
  // Receive only is the band's: every entry on the band ends.
  const off = ctx.rxBandOffEnds(q, 20);
  assert.deepStrictEqual(Array.from(off.ids), ['1', '2', '4']);
  assert.strictEqual(ctx.rxBandOffEnds(q, 40).ids.length, 0);
}
assert.strictEqual(ctx.rxOnlyValue({ rx_only_bands: '80' }, 30, true), '80 30', 'in band order');
assert.strictEqual(ctx.rxOnlyValue({ rx_only_bands: '80 30' }, 80, false), '30', 'TX on again');
assert.strictEqual(ctx.bandRxOnly({ rx_only_bands: '80m 30' }, 1), true);

// ---- The channel on the air, as the station names it: the TX HUD's channel, else Tune's from the config ----
{
  const on = (x, mode, dial) => ({ active: true, aborted: false, x: x, mode: mode, dial_hz: dial });
  assert.deepStrictEqual(plain(ctx.txChannelOf(on('CQ KB2SLO EM10', 0, 28074000), {})), { mode: 'FT8', dial_hz: 28074000 },
    "the HUD's channel");
  assert.deepStrictEqual(plain(ctx.txChannelOf(on('K9ABC KB2SLO -12', 1, 14080000), {})), { mode: 'FT4', dial_hz: 14080000 });
  assert.strictEqual(ctx.txChannelOf(on('W1AW KB2SLO -12', 0, 0), {}), null, 'no dial named: not known');
  assert.strictEqual(ctx.txChannelOf(Object.assign(on('CQ KB2SLO EM10', 0, 7074000), { aborted: true }), {}), null,
    'an abort is not on the air');
  assert.strictEqual(ctx.txChannelOf(null, {}), null);
  assert.deepStrictEqual(plain(ctx.txChannelOf(null, { tune: '1', tune_channel: 'FT4@7047.5' })), { mode: 'FT4', dial_hz: 7047500 },
    "Tune, wherever it was started: the station's tune_channel");
  assert.deepStrictEqual(plain(ctx.txChannelOf(on('TUNE', 0, 14074000), { tune: '1', tune_channel: 'FT8@14074' })),
    { mode: 'FT8', dial_hz: 14074000 }, 'its HUD names it too');
  assert.strictEqual(ctx.tuneChannelOn({ tune: '0', tune_channel: '' }), null, 'Tune off: no channel');
  assert.strictEqual(ctx.channelBarLabel({ mode: 'FT8', dial_hz: 28074000 }), '10m · FT8 28.074 MHz');
}

// ---- Call CQ's drop-down: every channel on a band that transmits, a line for the bands left out ----
{
  const cfg = { channels: 'FT8@14074 FT4@14080 FT8@7074 FT8@28074 FT4@28180', rx_only_bands: '40' };
  const m = plain(ctx.cqMenuModel(cfg));
  assert.deepStrictEqual(m.rows.map((r) => [r.band, r.mode, r.mhz, r.body]),
    [['20m', 'FT8', '14.074', 'FT8 14074000'], ['20m', 'FT4', '14.080', 'FT4 14080000'],
     ['10m', 'FT8', '28.074', 'FT8 28074000'], ['10m', 'FT4', '28.180', 'FT4 28180000']], 'in band order, 40m left out');
  assert.strictEqual(m.note, '40m is receive only.');
  assert.strictEqual(plain(ctx.cqMenuModel(Object.assign({}, cfg, { rx_only_bands: '80 40 10' }))).note,
    '40m and 10m are receive only.', 'only bands listened to are named');
  assert.strictEqual(ctx.rxOnlyBandsLine({ channels: 'FT8@3573 FT8@7074 FT8@14074', rx_only_bands: '80 40 20' }),
    '80m, 40m and 20m are receive only.');
  assert.deepStrictEqual(plain(ctx.cqMenuModel({})), { rows: [], note: '' });
  // Two channels of a mode on one band: a CQ FT8 button would not say which, so the drop-down, its rows by frequency.
  const twice = { channels: 'FT8@14074 FT8@14090 FT4@14080' };
  assert.strictEqual(ctx.cqCallModel(twice).menu, true, 'two FT8 channels: the drop-down');
  assert.deepStrictEqual(plain(ctx.cqMenuModel(twice)).rows.map((r) => r.mode + ' ' + r.mhz),
    ['FT8 14.074', 'FT8 14.090', 'FT4 14.080']);
  assert.strictEqual(ctx.cqCallModel({ channels: 'FT8@14074 FT4@14080' }).menu, false, 'one of each: the two buttons');
  // A queue row's tag: the frequency where its band has two channels of its mode.
  const tag = (cfg, mode, dial) => ctx.queueModeTag(cfg, { mode: mode, dial_hz: dial });
  assert.strictEqual(tag(twice, 0, 14090000), '<span class=qmode>FT8 14.090</span>', 'two FT8: by its frequency');
  assert.strictEqual(tag(twice, 1, 14080000), '<span class=qmode>FT4</span>', 'one FT4: its mode');
  assert.strictEqual(tag({ channels: 'FT8@14074 FT8@14090 FT8@7074' }, 0, 14074000), '<span class=qmode>20m FT8 14.074</span>',
    'several bands: its band too');
  assert.strictEqual(tag({ channels: 'FT8@14074' }, 0, 14074000), '', 'one channel: no tag');
}

// ---- The radio bar's first line ----
assert.strictEqual(ctx.listenedLabel({ channels: 'FT8@14074' }), 'FT8 14.074 MHz');
assert.strictEqual(ctx.listenedLabel({ channels: 'FT8@14074 FT4@14080' }), 'FT8 14.074 · FT4 14.080');
assert.strictEqual(ctx.listenedLabel({ channels: 'FT8@7074 FT4@7047.5' }), 'FT8 7.074 · FT4 7.0475');
assert.strictEqual(ctx.listenedLabel({ channels: 'FT8@14074 FT8@28074' }), 'FT8 14.074 MHz', "the radio's band's alone");
assert.strictEqual(ctx.listenedLabel({}), '', 'no config yet');
// One band: as before, split while it has two channels.
const one2 = { channels: 'FT8@14074 FT4@14080' };
assert.deepStrictEqual(plain(ctx.radioBarSplit('20m · FT8 14.074 · FT4 14.080', '20m', one2)),
  { groups: [{ band: '20m', lines: ['FT8 14.074', 'FT4 14.080'] }] }, 'one band, two channels: the band, then a line a channel');
assert.strictEqual(ctx.radioBarSplit('20m · FT8 14.074 MHz', '20m', { channels: 'FT8@14074' }), null, 'one channel: one line');
assert.strictEqual(ctx.radioBarSplit('SWR protection tripped', '20m', one2), null, "a state's own line is left whole");
// More than one band: each band over its modes, no frequencies, a receive-only band marked.
const many = { channels: 'FT8@14074 FT4@14080 FT8@3573 FT8@7074 FT8@28074', rx_only_bands: '80' };
assert.deepStrictEqual(plain(ctx.radioBarSplit('20m · FT8 14.074 · FT4 14.080', '20m', many)),
  { cols: [{ band: '80m', modes: 'FT8 · rx', rx: true }, { band: '40m', modes: 'FT8', rx: false },
           { band: '20m', modes: 'FT8 FT4', rx: false }, { band: '10m', modes: 'FT8', rx: false }] },
  'every band in band order, the receive-only one dimmed');
assert.strictEqual(ctx.radioBarSplit('10m · FT8 28.074 MHz', '20m', many), null, 'on the air: the channel transmitting, whole');
// Two channels of a mode: one band's lines give each frequency; several bands' columns count them.
assert.deepStrictEqual(plain(ctx.radioBarSplit('20m · FT8 14.074 · FT8 14.090', '20m', { channels: 'FT8@14074 FT8@14090' })),
  { groups: [{ band: '20m', lines: ['FT8 14.074', 'FT8 14.090'] }] });
assert.deepStrictEqual(plain(ctx.radioBarSplit('20m · FT8 14.074 · FT8 14.090 · FT4 14.080', '20m',
  { channels: 'FT8@14074 FT8@14090 FT4@14080 FT8@7074' })).cols.map((c) => c.modes), ['FT8', 'FT8\u00d72 FT4']);
assert.strictEqual(ctx.channelAmbiguous({ channels: 'FT8@14074 FT8@14090 FT8@7074' }, ctx.makeChannel('FT8', 14090)), true);
assert.strictEqual(ctx.channelAmbiguous({ channels: 'FT8@14074 FT8@14090 FT8@7074' }, ctx.makeChannel('FT8', 7074)), false);

// ---- The VFO line: the radio's dial, and where each channel on its band sits from it ----
assert.strictEqual(ctx.vfoLine(one2, null), null, 'nothing reported yet: no line');
assert.deepStrictEqual(plain(ctx.vfoLine(one2, { hz: 14074000 })), { vfo: '14.074', notes: ['FT4 is heard 6 kHz above it'], placed: false });
assert.deepStrictEqual(plain(ctx.vfoLine({ channels: 'FT8@7074 FT4@7047.5' }, { hz: 7074000 })),
  { vfo: '7.074', notes: ['FT4 is heard 26.5 kHz below it'], placed: false }, "40 m: FT4 below FT8's dial");
assert.deepStrictEqual(plain(ctx.vfoLine({ channels: 'FT8@14074 FT8@28074' }, { hz: 14074000 })).notes, [],
  "another band's channel is not the VFO's to explain");
assert.strictEqual(plain(ctx.vfoLine({ channels: 'FT8@14074' }, { hz: 0, want: 14074000 })).vfo, '14.074',
  'before the radio reports, the dial the main board set');
assert.deepStrictEqual(plain(ctx.vfoLine({ channels: 'FT8@14074 FT8@14090' }, { hz: 14074000 })).notes,
  ['FT8 14.090 is heard 16 kHz above it'], 'two of a mode: the one meant, by its frequency');
{
  const placed = (channels, hz, want) => plain(ctx.vfoLine({ channels }, { hz, want })).placed;
  assert.strictEqual(placed('FT8@7074 FT8@7090', 7084000, 7084000), true, 'set on no channel, to hear them all');
  assert.strictEqual(placed('FT8@7056 FT8@7074', 7074000, 7074000), false, 'on one of them');
  assert.strictEqual(placed('FT8@7074', 7080000, 7074000), false, 'a knob turned is not the station placing it');
  assert.strictEqual(placed('FT8@7074 FT8@7090', 7074000, 7074000), false, "a transmission's retune is on its channel");
}

// ---- A typed frequency, in either drawer: a plain number, MHz under 1000, on an active amateur band ----
{
  const t = (raw, cfg) => plain(ctx.typedFreq(raw, cfg || {}));
  assert.deepStrictEqual(Object.keys(t('14.0755')), ['khz', 'band']);
  assert.strictEqual(t('14.0755').khz, 14075.5, 'MHz, kept to a tenth of a kHz');
  assert.strictEqual(t('7047.5').khz, 7047.5, 'kHz from 1000 up');
  assert.strictEqual(t('7047.5').band.name, '40m', 'and its band');
  assert.deepStrictEqual(t('14,074'), { why: 'Enter a frequency.' }, 'not a plain number');
  assert.deepStrictEqual(t(''), { why: 'Enter a frequency.' });
  assert.deepStrictEqual(t('13.9'), { why: '13.900 MHz is outside every amateur band.' });
  assert.deepStrictEqual(t('14.080', { active_bands: '40 15' }),
    { why: '14.080 MHz is on 20m, which is not an active band. Add it in Settings > Radio & bands.' });
}

// ---- The drawer: the band chips ----
{
  const chipsOf = (cfg) => { const m = plain(ctx.bandChipsModel(cfg)); return [m.chips.map((c) => c.band.name + (c.lit ? '*' : '') + ':' + c.act).join(' '), m.why]; };
  // One band listened to, no room beside it (a QMX: band_room 0 on every other band): a tap changes band.
  assert.deepStrictEqual(chipsOf({ channels: 'FT8@14074 FT4@14080', active_bands: '40 20 15', band_room: '40:0 20:0 15:0' }),
    ['40m:change 20m*:standard 15m:change', ''], 'one band: a band change, the lit one back to standard');
  assert.deepStrictEqual(chipsOf({ channels: 'FT8@14074', active_bands: '40 20', band_room: '40:2 20:1' }),
    ['40m:add 20m*:standard', ''], 'one band, room for another (an HL2): added');
  assert.deepStrictEqual(chipsOf({ channels: 'FT8@14074', active_bands: '40 20' }),
    ['40m:change 20m*:standard', ''], 'band_room not said, one band: a band change, as before band_room');
  // Several: a lit band turns off; one with room is added; one without is dimmed, and why says so.
  const many = { channels: 'FT8@14074 FT8@7074', active_bands: '80 40 20 10', band_room: '80:0 40:1 20:1 10:1' };
  assert.deepStrictEqual(chipsOf(many), ['80m:none 40m*:off 20m*:off 10m:add',
    'The station has no room for another band: turn a band off to add one.'], 'several: a toggle, or dimmed with why');
  assert.deepStrictEqual(chipsOf({ channels: 'FT8@14074 FT8@7074', active_bands: '40 20 10' }),
    ['40m*:off 20m*:off 10m:add', ''], 'band_room not said, several: added, the station answering');
  assert.deepStrictEqual(chipsOf({ active_bands: '40 20' }), ['40m:change 20m:change', ''], 'before the config: a band each');

  const plan = (cfg, n) => { const p = ctx.bandTapPlan(cfg, band(n)); return [p.act, p.after ? toks(p.after) : null]; };
  // A band change is one write: both modes carried across only where band_alone says the station takes both there.
  const qmx = { channels: 'FT8@14074 FT4@14080', active_bands: '40 20 15', band_room: '40:0 20:0 15:0',
                band_alone: '40:2 20:2 15:1' };
  assert.deepStrictEqual(plan(qmx, 40), ['change', 'FT8@7074 FT4@7047.5'], 'band_alone 2: the modes on now, on their standard dials');
  assert.deepStrictEqual(plan(qmx, 15), ['change', 'FT8@21074'], 'band_alone 1: FT8 alone, in one write');
  assert.deepStrictEqual(plan(Object.assign({}, qmx, { band_alone: '' }), 40), ['change', 'FT8@7074'], 'band_alone not said: FT8 alone');
  assert.deepStrictEqual(plan(Object.assign({}, qmx, { channels: 'FT4@14080' }), 15), ['change', 'FT4@21140'], 'FT4 alone stays FT4');
  assert.deepStrictEqual(plan(Object.assign({}, qmx, { channels: 'FT8@14090' }), 40), ['change', 'FT8@7074'], 'one channel');
  assert.deepStrictEqual(plan(Object.assign({}, qmx, { channels: 'FT8@14090 FT4@14081' }), 20), ['standard', 'FT8@14074 FT4@14080'],
    'the band it is on: back to its standard dials');
  assert.deepStrictEqual(plan(qmx, 20), ['standard', null], 'already there: nothing to write');
  assert.deepStrictEqual(plan({ active_bands: '40 20' }, 20), ['change', 'FT8@14074'], 'before the config: the band');
  assert.deepStrictEqual(plan(many, 10), ['add', 'FT8@14074 FT8@7074 FT8@28074'], 'room: its standard FT8 added');
  assert.deepStrictEqual(plan(many, 20), ['off', 'FT8@7074'], 'a lit band of several: off, the next the radio\'s');
  assert.deepStrictEqual(plan(many, 80), ['none', null], 'dimmed: nothing');
}

// ---- The drawer: Listening to's chips, and what a tap on one writes ----
{
  const lines = (cfg) => plain(ctx.listenLines(cfg)).map((l) => l.band.name + (l.rxOnly ? '(rx)' : '') + ': ' +
    l.chips.map((c) => c.mode + ' ' + c.khz + (c.on ? '*' : '')).join(', '));
  assert.deepStrictEqual(lines({ channels: 'FT8@14074 FT8@7074 FT4@7047.5', rx_only_bands: '40' }),
    ['40m(rx): FT8 7074*, FT4 7047.5*', '20m: FT8 14074*, FT4 14080'], 'a line per band, in band order, its standard chips');
  assert.deepStrictEqual(lines({ channels: 'FT8@14090.5 FT8@7074' }), ['40m: FT8 7074*, FT4 7047.5', '20m: FT8 14074, FT8 14090.5*, FT4 14080'],
    "a channel off its standard dial beside that mode's standard chip");
  // Any number of channels of a mode: each a lit chip, by dial after its mode's standard one.
  assert.deepStrictEqual(lines({ channels: 'FT8@14074 FT8@14095 FT8@14090 FT4@14080 FT4@14082 FT8@7074' }),
    ['40m: FT8 7074*, FT4 7047.5', '20m: FT8 14074*, FT8 14090*, FT8 14095*, FT4 14080*, FT4 14082*']);
  assert.strictEqual(toks(ctx.normalizeChannels(L('FT8@14095 FT4@14080 FT8@14074 FT8@7074 FT8@14090'))),
    'FT8@14074 FT8@14090 FT8@14095 FT4@14080 FT8@7074', 'normalized: the radio\'s band first, each mode by dial');
  assert.strictEqual(toks(ctx.channelsRemove(L('FT8@14074 FT8@14090 FT4@14080'), ft8(14090))), 'FT8@14074 FT4@14080',
    'a tap on the second takes that one alone');

  const chips = (cfg) => { const m = plain(ctx.radioBandChips(cfg)); return [m.band && m.band.name, m.chips.map((c) => c.mode + ' ' + c.khz + (c.on ? '*' : '')).join(', '), m.note]; };
  assert.deepStrictEqual(chips({ channels: 'FT8@14074', band_room: '20:1' }),
    ['20m', 'FT8 14074*, FT4 14080', 'Tap the other to listen to both.'], "one band: its two channels, FT8 listened to");
  assert.deepStrictEqual(chips({ channels: 'FT8@14074 FT4@14080' }), ['20m', 'FT8 14074*, FT4 14080*', 'Both fit in the radio\u2019s window on 20m.']);
  assert.deepStrictEqual(chips({ channels: 'FT4@21140', band_room: '15:0' }),
    ['15m', 'FT8 21074, FT4 21140*', 'On 15m the radio hears one channel at a time.'], 'no room for both: one at a time');
  assert.strictEqual(chips({ channels: 'FT8@7074 FT8@7090', band_room: '40:0' })[2], 'FT4 doesn\u2019t fit beside these on 40m.',
    'two of a mode are heard at once: what does not fit is the other mode');
  assert.strictEqual(chips({ channels: 'FT8@7090 FT8@7100', band_room: '40:0' })[2],
    'FT8 7.074 and FT4 don\u2019t fit beside these on 40m.', 'neither standard channel fits');
  assert.strictEqual(chips({ channels: 'FT8@14074 FT8@14090', band_room: '20:1' })[2], 'Tap the other to listen to both.', 'FT4 still fits');
  assert.deepStrictEqual(chips({ channels: 'FT8@14090.5' }), ['20m', 'FT8 14074, FT8 14090.5*, FT4 14080', 'Tap the other to listen to both.'],
    "a channel at its own dial, beside its mode's standard chip");
  assert.deepStrictEqual(chips({ channels: 'FT8@14074 FT8@14090' }), ['20m', 'FT8 14074*, FT8 14090*, FT4 14080', 'Tap the other to listen to both.'],
    'two FT8 channels, a QMX on one band: both chips lit');
  assert.strictEqual(chips({ channels: 'FT8@7074', rx_only_bands: '40' })[2], 'Listened to and never keyed: a tap on a 40m decode is refused.');
  assert.deepStrictEqual(chips({}), [null, '', ''], 'nothing before the config');

  const tap = (cfg, n, mode, khz, on) => { const r = ctx.chipTap(cfg, band(n), mode, khz, on); return [r.after ? toks(r.after) : null, r.note]; };
  assert.deepStrictEqual(tap({ channels: 'FT8@14074', band_room: '20:1' }, 20, 'FT4', 14080, false), ['FT8@14074 FT4@14080', ''], 'FT4 added beside FT8');
  assert.deepStrictEqual(tap({ channels: 'FT8@14074 FT4@14080' }, 20, 'FT8', 14074, true), ['FT4@14080', ''], 'FT8 dropped, FT4 stays');
  assert.deepStrictEqual(tap({ channels: 'FT8@14074' }, 20, 'FT8', 14074, true), [null, 'The station listens to at least one channel.'], 'the last stays');
  assert.deepStrictEqual(tap({ channels: 'FT8@21074', band_room: '15:0' }, 15, 'FT4', 21140, false), ['FT4@21140',
    'On 15m FT8 and FT4 are 66 kHz apart, and the radio hears one at a time: FT4 replaces FT8, and the dial moves to 21.140 MHz.'],
    'one band, no room for both: the other takes its place, and says where the dial goes');
  assert.deepStrictEqual(tap({ channels: 'FT8@14074' }, 20, 'FT4', 14080, false), ['FT8@14074 FT4@14080', ''], 'band_room not said: added, the station answers');
  const two = { channels: 'FT8@14074 FT8@7074 FT4@7047.5', band_room: '40:0 20:0' };
  assert.deepStrictEqual(tap(two, 20, 'FT8', 14074, true), ['FT8@7074 FT4@7047.5', ''], "several: a band's last channel takes the band");
  assert.deepStrictEqual(tap(two, 40, 'FT4', 7047.5, true), ['FT8@14074 FT8@7074', ''], 'or the one channel');
  assert.deepStrictEqual(tap(two, 20, 'FT4', 14080, false), ['FT4@14080 FT8@7074 FT4@7047.5',
    'On 20m the station has room for one of FT8 and FT4: FT4 replaces FT8.'], 'several, no room for both: replaced, in the station\'s terms');
  assert.deepStrictEqual(tap({ channels: 'FT8@14074 FT8@14090 FT4@14080' }, 20, 'FT8', 14090, true), ['FT8@14074 FT4@14080', ''],
    'the second FT8 chip turns that channel off');
  assert.deepStrictEqual(tap({ channels: 'FT8@14090', band_room: '20:1' }, 20, 'FT8', 14074, false), ['FT8@14074 FT8@14090', ''],
    "an unlit standard chip beside another of its mode: added, and the station answers");
}

// ---- The drawer: a band's +, which adds, and the Replace it offers once the station refuses ----
{
  const two = { channels: 'FT8@14074 FT4@14080 FT8@7074', band_room: '40:1 20:0 15:0' };
  const set = (cfg, n, mode, raw) => { const r = ctx.plusList(cfg, band(n), mode, ctx.typedFreq(raw, cfg)); return r.why || (r.after ? toks(r.after) : null); };
  assert.strictEqual(set(two, 20, 'FT8', '14.090'), 'FT8@14074 FT8@14090 FT4@14080 FT8@7074',
    'a second FT8 is tried beside the first: the station says whether it holds one');
  assert.strictEqual(set(two, 40, 'FT4', '7.0480'), 'FT8@14074 FT4@14080 FT8@7074 FT4@7048', 'an add');
  assert.strictEqual(set(two, 20, 'FT8', '14074'), null, 'a channel it has: nothing to write');
  assert.strictEqual(set(two, 40, 'FT8', '14.090'), '14.090 MHz is on 20m, not 40m.', "a band's + stays on its band");
  assert.strictEqual(set(two, 40, 'FT8', '13.9'), '13.900 MHz is outside every amateur band.');
  const rep = (cfg, n, mode, khz) => { const r = ctx.plusReplace(cfg, band(n), ctx.makeChannel(mode, khz)); return r ? [r.label, toks(r.after)] : null; };
  assert.deepStrictEqual(rep(two, 20, 'FT8', 14090), ['Replace FT8 14.074', 'FT8@14090 FT4@14080 FT8@7074'],
    'refused: in place of the band\'s channel in that mode');
  assert.strictEqual(rep(two, 40, 'FT4', 7048), null, 'the band has none in that mode: nothing to offer');
  assert.deepStrictEqual(rep({ channels: 'FT8@14090 FT8@14074' }, 20, 'FT8', 14080), ['Replace FT8 14.074', 'FT8@14080 FT8@14090'],
    'two of the mode: the first by dial');
}

// ---- The drawer: a frequency row, with one band ----
{
  const freq = (cfg, mode, khz) => { const r = ctx.freqRowList(cfg, mode, khz, ctx.bandForKhz(khz)); return r ? [toks(r.after), r.band && r.band.name] : null; };
  const both = { channels: 'FT8@14074 FT4@14080' };
  assert.deepStrictEqual(freq(both, 'FT4', 14081), ['FT8@14074 FT4@14081', null], "a row's channel moves on its band");
  assert.deepStrictEqual(freq(both, 'FT8', 7074), ['FT8@7074', '40m'], 'another band: a band change, to that channel alone');
  assert.deepStrictEqual(freq(both, 'FT4', 7047.5), ['FT4@7047.5', '40m'], "in the row's mode");
  assert.strictEqual(freq(both, 'FT8', 14074), null, 'where it is: nothing to write');
  assert.deepStrictEqual(freq({ channels: 'FT8@14090 FT8@14074 FT4@14080' }, 'FT8', 14075), ['FT8@14075 FT8@14090 FT4@14080', null],
    "two FT8: the row is the band's first, the other left as it is");
}

// ---- Tune: the channel that transmits, while they are on one band ----
{
  const tune = (cfg) => { const c = ctx.tuneChannel(cfg); return c ? c.mode + '@' + c.dial_hz : null; };
  assert.strictEqual(tune({ channels: 'FT8@14074 FT4@14080' }), 'FT8@14074000', "the radio's first channel");
  assert.strictEqual(tune({ channels: 'FT8@7074 FT8@14074', rx_only_bands: '40' }), 'FT8@14074000', 'not a receive-only band');
  assert.strictEqual(tune({ channels: 'FT8@7074', rx_only_bands: '40' }), 'FT8@7074000', 'every band receive only: the station refuses it');
  assert.strictEqual(tune({}), null);
  assert.strictEqual(ctx.cqCallModel({ channels: 'FT8@14074 FT8@7074' }).menu, true, 'two bands that transmit: a pick list, as Call CQ\'s');
  assert.deepStrictEqual(plain(ctx.cqMenuModel({ channels: 'FT8@14074 FT8@7074' })).rows.map((r) => r.chan),
    [{ mode: 'FT8', dial_hz: 7074000 }, { mode: 'FT8', dial_hz: 14074000 }], 'each row its channel');
}

// The drawer's markup, one for every radio: the band grid, why a band is dimmed, Listening to with a band's + box,
// the frequency rows, then the VFO line; Tune on Ready's line, with its pick list beside Call CQ's.
{
  const at = (needle) => src.indexOf(needle);
  assert(at('<div id=opBandDrawer>') > 0 && at('<div id=opBandGrid') > at('<div id=opBandDrawer>') &&
         at('id=opBandWhy') > at('<div id=opBandGrid') && at('id=opListenChips') > at('id=opBandWhy') &&
         at('<div id=opPlusBox') > at('id=opListenChips') && at('<div id=opFreqRow') > at('<div id=opPlusBox') &&
         at('<div id=opFt4FreqRow') > at('<div id=opFreqRow') && at('id=opVfoLine') > at('<div id=opFt4FreqRow'),
         'the band grid, why, Listening to, the + box, the frequency rows, the VFO line');
  assert(/id=opTune type=button disabled hidden>Tune: Off</.test(src), 'the one Tune');
  assert(/<div id=tuneSheet class="dvpanel up"/.test(src) && at('id=tuneRows') > at('<div id=tuneSheet'), "Tune's pick list");
  ['opListDrawer', 'opChannels', 'opAddChan', 'addChanSheet', 'askChoices', 'askchoice', 'opRxBandChips', 'opRxBandStates', 'chadd'].forEach((id) =>
    assert(src.indexOf(id) < 0, 'gone: ' + id));
}
console.log('PASS: channels');
