#!/usr/bin/env node
// The CQ row (docs/architecture/webapp.md, The CQ row): op_queue.js's own cqCallModel(), cqCallShown(),
// cqMenuModel(), cqCallBody(), cqSendsChoices() and cqStatusText(), and op_clock.js's slotBarsModel(). A call names a
// channel, its mode and its dial in Hz, as the main board does (porta_proto_parse_cq_body()): a button per mode, CQ FT8
// and CQ FT4, while every channel that transmits is on one band, and Call CQ's drop-down, a row for each channel the
// station may transmit on (test_channels.js holds its rows), once they span more than one; none once a CQ is queued; the chooser
// offers a plain CQ, the named modifiers and any other, with a link beside CQ POTA and CQ SOTA to where the
// reference is set (cqRefLinkText()), and lifts over the on-screen keyboard (op_decodes.js's dvPanelLift()); the
// status line says an FT4 CQ's periods; the slot bar counts the armed TX's mode's slots.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const src = fs.readFileSync(path.join(__dirname, '..', 'app', 'app.html'), 'utf8');
const ctx = vm.createContext({ lastCfg: {} });
// The modifiers Type offers by name (CQ_MOD_PRESETS): settings_ui.js, loaded whole after helpers.js (esc()) and
// app_name.js, as the page loads them.
['helpers.js', 'app_name.js', 'settings_ui.js'].forEach((f) => vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', f), 'utf8'), ctx));
// The real band table.
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'bands.js'), 'utf8'), ctx);
vm.runInContext('var SLOT_MS = 15000;', ctx);
// The channels' functions: op_band.js, loaded whole.
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_band.js'), 'utf8'), ctx);
// The CQ row's functions: op_queue.js, loaded whole.
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_queue.js'), 'utf8'), ctx);
// slotBarsModel(), slotMuteUntil() and txModeOf(): op_clock.js, loaded whole.
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_clock.js'), 'utf8'), ctx);
const B20 = '5', B40 = '3';

const plain = (v) => JSON.parse(JSON.stringify(v));

// Call CQ: a row a channel on a band that transmits, its body the channel as the main board names it.
assert.deepStrictEqual(plain(ctx.cqMenuModel({ channels: 'FT8@14075.5 FT4@14080' })).rows.map((r) => r.body),
                       ['FT8 14075500', 'FT4 14080000'], "a channel's own dial, in whole Hz");
assert.deepStrictEqual(plain(ctx.cqMenuModel({ channels: 'FT8@7074 FT4@7047.5' })).rows.map((r) => r.body),
                       ['FT8 7074000', 'FT4 7047500'], "40 m's FT4 dial, below FT8's");
assert.deepStrictEqual(plain(ctx.cqMenuModel({ channels: 'FT4@21140' })).rows.map((r) => r.band + ' ' + r.mode + ' ' + r.mhz),
                       ['15m FT4 21.140'], 'FT4 alone on 15 m: its CQ calls at 21.140 MHz');

// The call buttons or Call CQ: a button per mode while every channel that transmits is on one band, as on a QMX;
// the drop-down once they span more than one. The list's rule, not the radio's.
const shown = (cfg, queued) => plain(ctx.cqCallShown(cfg, !!queued));
assert.deepStrictEqual(shown({ channels: 'FT8@14074' }), { menu: false, FT8: true, FT4: false }, 'FT8 alone: CQ FT8');
assert.deepStrictEqual(shown({ channels: 'FT4@21140' }), { menu: false, FT8: false, FT4: true }, 'FT4 alone: CQ FT4');
assert.deepStrictEqual(shown({ channels: 'FT8@14074 FT4@14080' }), { menu: false, FT8: true, FT4: true }, 'both: CQ FT8 and CQ FT4');
assert.deepStrictEqual(shown({ channels: 'FT8@14074 FT4@14080' }, true), { menu: false, FT8: false, FT4: false }, 'a CQ queued: none');
assert.deepStrictEqual(shown({}), { menu: false, FT8: true, FT4: false }, 'before the first config: one, to say No band yet');
assert.deepStrictEqual(shown({ radio: '6', channels: 'FT8@14074 FT4@14080' }), { menu: false, FT8: true, FT4: true },
                       'an HL2 on one band: the buttons too');
assert.deepStrictEqual(shown({ radio: '6', channels: 'FT8@14074 FT8@7074' }), { menu: true, FT8: false, FT4: false },
                       'two bands that transmit: Call CQ');
assert.deepStrictEqual(shown({ radio: '6', channels: 'FT8@14074 FT8@7074' }, true), { menu: false, FT8: false, FT4: false },
                       'a CQ queued: not Call CQ either');
assert.deepStrictEqual(shown({ radio: '6', channels: 'FT8@14074 FT4@14080 FT8@7074', rx_only_bands: '40' }),
                       { menu: false, FT8: true, FT4: true }, 'the other band receive only: one band transmits, the buttons');
assert.deepStrictEqual(plain(ctx.cqCallModel({ channels: 'FT8@14074 FT4@14080 FT8@7074', rx_only_bands: '40' })),
                       { menu: false, FT8: { mode: 'FT8', dial_hz: 14074000 }, FT4: { mode: 'FT4', dial_hz: 14080000 } },
                       "each button calls on its own mode's channel on the band that transmits");
assert.deepStrictEqual(plain(ctx.cqCallModel({ channels: 'FT8@7074 FT8@14074', rx_only_bands: '20' })),
                       { menu: false, FT8: { mode: 'FT8', dial_hz: 7074000 }, FT4: null }, '40 m transmits, 20 m listens');
assert.deepStrictEqual(plain(ctx.cqCallModel({ channels: 'FT8@7074', rx_only_bands: '40' })),
                       { menu: false, FT8: { mode: 'FT8', dial_hz: 7074000 }, FT4: null },
                       'none transmits: the radio\'s band\'s buttons, which the main board refuses with its reason');
assert.strictEqual(ctx.cqCallModel({}).FT8, null, 'no channel before the first config');

// The chooser: a plain CQ, the modifiers Settings › Station's Type names, and any other, one of them marked.
const choices = (mod) => plain(ctx.cqSendsChoices({ cq_mod: mod })).map((r) => [r.mod, r.label, r.on]);
assert.deepStrictEqual(choices(''), [['', 'CQ', true], ['DX', 'CQ DX', false], ['POTA', 'CQ POTA', false],
  ['SOTA', 'CQ SOTA', false], ['QRP', 'CQ QRP', false], ['*', 'Other\u2026', false]], 'a plain CQ');
assert.deepStrictEqual(choices('pota').filter((r) => r[2]), [['POTA', 'CQ POTA', true]], 'a named modifier, in any case');
assert.deepStrictEqual(choices('HI').filter((r) => r[2]), [['*', 'CQ HI', true]], "any other shows as the last row's own text");
assert.strictEqual(plain(ctx.cqSendsChoices({})).length, (src.split('<div id=cqSendsSheet')[1].split('</div>\n</div>')[0].match(/class=dvfopt/g) || []).length,
                   "a row in the sheet's markup for each choice");

// The link beside CQ POTA and CQ SOTA: the reference of that program, or the ask for one.
const link = (refs, program) => ctx.cqRefLinkText({ act_refs: refs }, program);
assert.strictEqual(link('', 'POTA'), 'Add a park reference \u203a');
assert.strictEqual(link('', 'SOTA'), 'Add a summit reference \u203a');
assert.strictEqual(link('POTA:US-1234', 'POTA'), 'US-1234 \u203a', 'the park set');
assert.strictEqual(link('POTA:US-1234', 'SOTA'), 'Add a summit reference \u203a', "a park is not a summit's reference");
assert.strictEqual(link('POTA:US-1234,SOTA:W7O/CC-001,POTA:US-5678', 'POTA'), 'US-1234 +1 \u203a', 'two parks: the first, and how many more');
assert.strictEqual(link('POTA:US-1234,SOTA:W7O/CC-001', 'SOTA'), 'W7O/CC-001 \u203a');
assert.strictEqual((src.split('<div id=cqSendsSheet')[1].split('</div>\n</div>')[0].match(/class=dvflink data-ref=(POTA|SOTA)/g) || []).length, 2,
                   'a link beside CQ POTA and CQ SOTA, and no other');

// The grid's box is in the chooser, selected whole on a tap as Settings › Station's is, with Set from GPS.
const sheet = src.split('<div id=cqSendsSheet')[1].split('<div id=dvRowsSheet')[0];
assert.ok(/<input id=cqGridInput data-select=all [^>]*maxlength=8/.test(sheet) && /id=cqGridSet/.test(sheet) && /id=cqGridGps/.test(sheet),
          "the chooser holds the grid's box, Set and Set from GPS");
assert.ok(ctx.SettingsUi.gridFormatOk('EM10') && ctx.SettingsUi.gridFormatOk('FN20aa') && !ctx.SettingsUi.gridFormatOk('ZZ99') && !ctx.SettingsUi.gridFormatOk('EM1'),
          "the chooser's check is Settings › Station's");

// The references sheet those links open lists a reference as Settings › Station does, from the same code.
const refRows = ctx.SettingsUi.actRefRowsHtml(ctx.SettingsUi.parseActRefs({ act_refs: 'POTA:US-1234,SOTA:W7O/CC-001' }));
assert.strictEqual((refRows.match(/class=qcancel data-ref="(POTA:US-1234|SOTA:W7O\/CC-001)"/g) || []).length, 2, 'a row and its x for each reference');
assert.ok(/<span>POTA US-1234<\/span>/.test(refRows) && /aria-label="Remove W7O\/CC-001"/.test(refRows));
assert.ok(/<div id=refsSheet role=dialog aria-modal=true[^>]* hidden>/.test(src) && /<input id=refsSheetAdd data-select=off:empty /.test(src),
          'the sheet is in the page, hidden, its box starting empty');

// A rising panel's foot (dvPanelLift(), op_decodes.js, loaded whole): above its bar, or above the on-screen
// keyboard once that covers the bar, with the room left in view.
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_decodes.js'), 'utf8'), ctx);
assert.deepStrictEqual(plain(ctx.dvPanelLift(568, 0, 568, 400)), { bottom: 168, lifted: false, room: 400 }, 'no keyboard: on its bar');
assert.deepStrictEqual(plain(ctx.dvPanelLift(568, 0, 308, 400)), { bottom: 260, lifted: true, room: 308 }, 'a keyboard over the bar: on the keyboard');
assert.deepStrictEqual(plain(ctx.dvPanelLift(568, 40, 268, 400)), { bottom: 260, lifted: true, room: 268 },
                       'the view scrolled down by the browser: still the keyboard\'s top, and less room');
assert.deepStrictEqual(plain(ctx.dvPanelLift(568, 0, 468, 400)), { bottom: 168, lifted: false, room: 400 },
                       'a short keyboard bar that stops below the bar: not lifted');

// The body the sidekick takes.
assert.strictEqual(ctx.cqCallBody({ mode: 'FT4', dial_hz: 14080000 }), 'FT4 14080000');
assert.strictEqual(ctx.cqCallBody({ mode: 'FT8', dial_hz: 7074000 }), 'FT8 7074000');

// The status line.
const cq8 = { dxcall: 'CQ', parity: 0, mode: 0, dial_hz: 14074000 };
const cq4 = { dxcall: 'CQ', parity: 1, mode: 1, dial_hz: 14080000 };
assert.strictEqual(ctx.cqStatusText(null, {}), 'Not calling');
assert.strictEqual(ctx.cqStatusText(cq8, { 1: cq8 }), 'FT8 14.074 · Calling · even', 'the channel first, then what it is doing');
assert.strictEqual(ctx.cqStatusText(cq4, { 1: cq4 }), 'FT4 14.080 · Calling · odd');
assert.strictEqual(ctx.cqStatusText(cq4, { 1: cq4, 2: { dxcall: 'K1ABC' } }),
                   'FT4 14.080 · Waits for the queue · odd', 'a QSO goes first');
assert.strictEqual(ctx.cqStatusText({ dxcall: 'CQ', parity: 0, mode: 0, dial_hz: 7047500 }, {}), 'FT8 7.0475 · Calling · even', "a band's own dial");
assert.strictEqual(ctx.cqStatusText({ dxcall: 'CQ', parity: 0, mode: 0, dial_hz: 0 }, {}), 'FT8 · Calling · even', 'no dial told: the mode alone');

// The slot bar's period.
// The slot bars: one per mode listened to, each on its own mode's slot, the armed TX's on its own channel's.
const T = 1795276807600;  // 7.6 s into an FT8 slot, 0.1 s into an FT4 period
const bars = (cfg, state, onAir) => plain(ctx.slotBarsModel(cfg, state, onAir, T)).map((b) =>
  [b.mode, b.period, b.armed, b.onAir]);
assert.deepStrictEqual(bars({}, null, false), [['FT8', 15000, false, false]], 'before any config: one FT8 bar');
assert.deepStrictEqual(bars({ channels: 'FT8@14074' }, null, false), [['FT8', 15000, false, false]], 'FT8 alone: one bar');
assert.deepStrictEqual(bars({ channels: 'FT4@14080' }, null, false), [['FT4', 7500, false, false]],
                       "FT4 alone: one bar on FT4's 7.5 s");
assert.deepStrictEqual(bars({ channels: 'FT8@7074 FT8@14074 FT8@28074' }, null, false), [['FT8', 15000, false, false]],
                       'FT8 on three bands: one bar, FT8 slots being the same on each');
assert.deepStrictEqual(bars({ channels: 'FT4@28180 FT8@14074' }, null, false),
                       [['FT8', 15000, false, false], ['FT4', 7500, false, false]], 'FT8 first, whichever band is the radio\'s');
assert.deepStrictEqual(bars({ channels: 'FT8@14074 FT4@14080' }, { hz: 0, md: 0 }, false),
                       [['FT8', 15000, false, false], ['FT4', 7500, false, false]], 'both: two bars, FT8 then FT4');
assert.deepStrictEqual(bars({ channels: 'FT8@14074 FT4@14080' }, { hz: 1500, md: 1 }, true),
                       [['FT8', 15000, false, false], ['FT4', 7500, true, true]],
                       "an FT4 call keyed beside FT8: FT4's bar red, FT8's not");
assert.deepStrictEqual(bars({ channels: 'FT8@14074 FT4@14080' }, { hz: 1500, md: 0 }, true),
                       [['FT8', 15000, true, true], ['FT4', 7500, false, false]], 'an FT8 call: FT8 bar red');
assert.deepStrictEqual(bars({ channels: 'FT8@14074 FT4@14080' }, { hz: 0, md: 0 }, true),
                       [['FT8', 15000, false, true], ['FT4', 7500, false, false]], 'Tune, with no mode: the first bar');
const muted = (state, onAir) => plain(ctx.slotBarsModel({ channels: 'FT8@14074 FT4@14080' }, state, onAir, T))
  .map((b) => b.muted);
assert.deepStrictEqual(muted({ hz: 1500, md: 1 }, true), [true, false], 'FT4 keyed: FT8 RX muted');
assert.deepStrictEqual(muted({ hz: 1500, md: 0 }, true), [false, true], 'FT8 keyed: FT4 RX muted');
assert.deepStrictEqual(muted({ hz: 0, md: 0 }, true), [false, true], 'Tune keys the first: the second RX muted');
assert.deepStrictEqual(muted({ hz: 1500, md: 1 }, false), [false, false], 'armed, not keyed: neither muted');
assert.deepStrictEqual(plain(ctx.slotBarsModel({ channels: 'FT8@14074' }, { hz: 1500, md: 0 }, true, T)).map((b) => b.muted),
                       [false], 'one channel: nothing to mute');
// The mute lasts to the end of each slot of the other channel the transmission touched, as the decoder skips it.
const BOTH = { channels: 'FT8@14074 FT4@14080' }, S0 = 1000 * 15000; // an FT8 slot's start, an FT4 period's too
const run = (md, keyFrom, keyTo, at) => { // keyed from keyFrom to keyTo ms into the FT8 slot; muted at at?
  let mu = {};
  const mode = md ? 'FT4' : 'FT8';
  for (let t = keyFrom; t < keyTo; t += 250) {
    mu = ctx.slotMuteUntil(ctx.slotBarsModel(BOTH, { hz: 1500, md }, true, S0 + t, mu, mode), S0 + t, mu, S0 + keyFrom);
  }
  return plain(ctx.slotBarsModel(BOTH, { hz: 0, md: 0 }, false, S0 + at, mu)).map((b) => b.muted);
};
assert.deepStrictEqual(run(1, 500, 5600, 9000), [true, false], "an FT4 TX in the first half: FT8's slot stays muted");
assert.deepStrictEqual(run(1, 500, 5600, 15100), [false, false], '... and counts again at the next FT8 slot');
assert.deepStrictEqual(run(1, 8000, 13100, 14000), [true, false], 'an FT4 TX in the second half: FT8 muted to its end');
assert.deepStrictEqual(run(0, 500, 13140, 14000), [false, true], "an FT8 TX: FT4's second period muted to its end");
assert.deepStrictEqual(run(0, 500, 13140, 15100), [false, false], '... and counts again after it');
// The page hears an FT8 transmission end up to 2 s late, past the FT4 period it ended in: that period's end still holds.
assert.deepStrictEqual(run(0, 1500, 15400, 15500), [false, false], 'an FT8 TX heard ending late mutes no third period');
// Whose bar: the channel the TX HUD names, the station's, then SLOT_STATE, else no bar while the mode is unknown.
assert.strictEqual(ctx.txModeOf({ x: 'CQ KB2SLO EM10', mode: 1, dial_hz: 14080000 }, null), 'FT4', "the HUD's channel's mode");
assert.strictEqual(ctx.txModeOf({ x: 'WC9I KB2SLO EM10', mode: 0, dial_hz: 14074000 }, { hz: 1500, md: 1 }), 'FT8',
  "the HUD's, over SLOT_STATE");
assert.strictEqual(ctx.txModeOf({ x: 'K1ABC KB2SLO 73', mode: 0, dial_hz: 0 }, { hz: 1500, md: 1 }), 'FT4', 'no channel named: SLOT_STATE');
assert.strictEqual(ctx.txModeOf({ x: 'CQ KB2SLO EM10', mode: 0, dial_hz: 0 }, { hz: 0, md: 0 }), null, 'neither: unknown');
assert.deepStrictEqual(plain(ctx.slotBarsModel(BOTH, { hz: 0, md: 0 }, true, T, {}, null)).map((b) => [b.onAir, b.muted]),
                       [[false, false], [false, false]], 'mode unknown: no bar red, none muted');
const two = plain(ctx.slotBarsModel({ channels: 'FT8@14074 FT4@14080' }, null, false, T));
assert.strictEqual(two[0].frac.toFixed(3), (7600 / 15000).toFixed(3), "FT8's bar fills over 15 s");
assert.strictEqual(two[1].frac.toFixed(3), (100 / 7500).toFixed(3), "FT4's over 7.5 s");
assert.strictEqual(two[1].parity, Math.floor(T / 7500) % 2, "FT4's parity counts its own periods");

// The row's markup: the CQ's text is the chooser's button, then CQ FT8, CQ FT4 and Call CQ, and no gear or mode button.
const row = src.slice(src.indexOf('<div id=opCqRow>'), src.indexOf('<div id=opTriesEdit'));
assert(row.indexOf('id=cqSendsBtn') > 0 && row.indexOf('id=cqSendsBtn') < row.indexOf('id=cqCallFt8') &&
       row.indexOf('id=cqCallFt8') < row.indexOf('id=cqCallFt4') && row.indexOf('id=cqCallFt4') < row.indexOf('id=cqCallBtn'),
       'the text, then the buttons');
assert(/id=cqCallFt8[^>]*>CQ FT8</.test(row) && /id=cqCallFt4[^>]*>CQ FT4</.test(row), "main's labels, CQ FT8 and CQ FT4");
assert(/id=cqCallBtn[^>]*>Call CQ &#9652;</.test(row), 'Call CQ ▴, a button that opens a menu');
assert(!/cqSettingsBtn|cqModeBtn/.test(src), 'no gear or mode button');
// Its drop-down is one of the Decodes bar's panels, rising from the CQ row as the Sends text's does.
assert(/DV_PANELS\.cqCallBtn = \{\s*sheet: 'cqCallSheet',\s*menu: true,\s*bar: 'opCqRow',\s*up: true/.test(
  fs.readFileSync(path.join(__dirname, '..', 'app', 'op_queue.js'), 'utf8')), 'a menu on the CQ row, rising');
assert(/<div id=cqCallSheet class="dvpanel up"/.test(src), 'its sheet');
console.log('PASS: CQ row');
