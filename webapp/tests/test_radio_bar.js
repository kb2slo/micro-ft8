#!/usr/bin/env node
// The radio bar's state priority (webapp.md, The radio bar): runs op_radio.js's own
// radioBarState() and noteTxHud(). On the air outranks everything, a radio problem included (CAT
// lost mid-transmission keeps Transmitting and its Stop); a transmission that did not go outranks
// no contact with the station, which outranks a radio problem; a problem outranks Ready. Stop is offered only while something is on the air.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');



const sb = {};
vm.createContext(sb);
const radioSrc = fs.readFileSync(path.join(__dirname, '..', 'app', 'op_radio.js'), 'utf8');
vm.runInContext(radioSrc, sb);  // op_radio.js, loaded whole
// A page of its own with a clock the test sets: the file loaded, then its state set (lastConfigOkMs is op_clock.js's).
const clocked = (state) => {
  const c = { now: 0 };
  vm.createContext(c);
  vm.runInContext('Date.now = function () { return now; };', c);
  vm.runInContext(radioSrc, c);
  return Object.assign(c, state);
};

const ctx = (o) => Object.assign({ tune: false, ourCq: false, band: '20m', freq: '14.074', radio: 'QMX',
                                   swrTrips: 0, act: '', wantMHz: '', linkLost: false, unpaired: false }, o || {});
const tx = (o) => Object.assign({ active: true, aborted: false, nk: false, wrblk: false, pw: 49, swr: 130,
                                  batt: -1, hz: 1500, reason: '', x: 'K9ABC KB2SLO R-09' }, o || {});
const bar = (chip, hud, o) => sb.radioBarState(chip, hud, ctx(o));

// 4. Ready is quiet, with the activation's refs and countdown when there is one.
let s = bar('ready', null);
assert.strictEqual(s.state, 'ready');
assert.strictEqual(s.tone, 'quiet');
assert.strictEqual(s.main, '20m · 14.074 MHz');
assert.strictEqual(s.sub, 'QMX ready');
assert.strictEqual(bar('ready', null, { vfo: '7.084', act: ' · 3 refs · 0000Z 3h12m' }).sub, 'QMX ready · VFO on 7.084 · 3 refs · 0000Z 3h12m',
  "a QMX's dial on no channel is said beside Ready");
assert.strictEqual(s.label, 'Band & radio');
assert.strictEqual(s.stop, '', 'nothing on the air, no Stop');
assert.strictEqual(bar('ready', null, { act: ' · 3 refs · 0000Z 3h12m' }).sub, 'QMX ready · 3 refs · 0000Z 3h12m');

// 3. A radio problem replaces Ready; its label is the way to its actions.
assert.deepStrictEqual(['found', 'drift', 'lost', 'none', 'unknown', 'nodecode'].map((c) => bar(c, null).tone),
  ['amber', 'amber', 'red', 'grey', 'grey', 'red']);
assert.strictEqual(bar('drift', null, { wantMHz: '14.08' }).sub, 'Radio is on 14.08 · tap to fix');
assert.strictEqual(bar('drift', null).label, 'Review ›');
assert.strictEqual(bar('lost', null).label, 'Radio ›');
assert.strictEqual(bar('lost', null).sub, 'CAT lost · cannot retune');
assert.strictEqual(bar('found', null).sub, 'QMX found · syncing');
assert.strictEqual(bar('rxonly', null).sub, 'Receive only · no transmit yet');
assert.strictEqual(bar('none', null).main, '20m · —', 'no radio: no frequency to claim');

// An HL2 whose output is under its setting (hl2.md, Transmit): amber where Ready would be, the band kept. Any
// radio problem outranks it, and on the air it is a word in the sub-line: the slot bar has the power read.
s = bar('ready', null, { radio: 'HL2', powerLow: 'reads 2.1 W, set 5 W' });
assert.deepStrictEqual([s.state, s.tone, s.main, s.sub, s.glyph, s.label, s.stop],
  ['powerlow', 'amber', '20m · 14.074 MHz', 'TX power low · reads 2.1 W, set 5 W', '!', 'Radio ›', '']);
assert.strictEqual(bar('ready', null, { powerLow: '' }).state, 'ready', 'nothing to say: Ready');
// An HL2's temperature against the one it will not transmit over (hl2.md, Safety): beside Ready, on the air, and
// beside low power; from the config reply, for an HL2 alone.
{
  const hl2 = (o) => Object.assign({ radio: '6', hl2_temp_c: '34', hl2_temp_max_c: '50' }, o || {});
  assert.strictEqual(sb.hl2TempText(hl2()), '34C/50C');
  assert.strictEqual(sb.hl2TempText(hl2({ hl2_temp_max_c: undefined })), '34C', 'firmware that does not transmit has no limit to show');
  assert.strictEqual(sb.hl2TempText(hl2({ hl2_temp_c: undefined })), '', 'no reading yet');
  assert.strictEqual(sb.hl2TempText(hl2({ hl2_temp_c: '0' })), '');
  assert.strictEqual(sb.hl2TempText(hl2({ radio: '2' })), '', 'not an HL2');
  assert.strictEqual(bar('ready', null, { radio: 'HL2', temp: '34C/50C' }).sub, 'HL2 ready · 34C/50C');
  assert.strictEqual(bar('ready', null, { radio: 'HL2', temp: '34C/50C', act: ' · 3 refs · 0000Z 3h12m' }).sub,
    'HL2 ready · 34C/50C · 3 refs · 0000Z 3h12m');
  assert(/ · 34C\/50C$/.test(bar('ready', tx(), { radio: 'HL2', temp: '34C/50C' }).sub), bar('ready', tx(), { temp: '34C/50C' }).sub);
  assert.strictEqual(bar('ready', null, { radio: 'HL2', powerLow: 'reads 2.1 W, set 5 W', temp: '41C/50C' }).sub,
    'TX power low · reads 2.1 W, set 5 W · 41C/50C');
  assert.strictEqual(bar('ready', null, { radio: 'QMX', temp: '' }).sub, 'QMX ready', 'a QMX reads as before');
}
for (const chip of ['found', 'busy', 'streamlost', 'nodecode', 'none']) {
  assert.strictEqual(bar(chip, null, { powerLow: 'reads 2.1 W, set 5 W' }).state, chip, chip + ' outranks low power');
}
assert.strictEqual(bar('ready', null, { powerLow: 'reads 2.1 W, set 5 W', unpaired: true }).state, 'unpaired');
assert.strictEqual(bar('ready', null, { powerLow: 'reads 2.1 W, set 5 W', swrTrips: 2 }).state, 'trip2');
assert.strictEqual(bar('ready', tx(), { powerLow: 'reads 2.1 W, set 5 W' }).sub, 'Sending K9ABC KB2SLO R-09 · 1500 Hz · power low');
assert.strictEqual(bar('ready', tx(), { powerLow: 'reads 2.1 W, set 5 W' }).stop, 'Stop TX');

// An HL2 that stopped because it read no forward power (hl2.md, Safety): TX aborted with the radio's reason, and
// not counted as an SWR trip, which it is not.
s = bar('ready', tx({ aborted: true, reason: 'no forward power read' }), { radio: 'HL2' });
assert.deepStrictEqual([s.state, s.tone, s.main, s.sub], ['aborted', 'red', 'TX aborted', 'no forward power read']);
{
  const track = { count: 0, cur: null, latched: false };
  sb.noteTxHud(track, tx({ aborted: true, reason: 'no forward power read' }));
  sb.noteTxHud(track, tx({ active: false }));
  assert.deepStrictEqual([track.count, track.latched], [0, false]);
}

// 1. On the air outranks everything, with power and SWR large and Stop its own target.
s = bar('ready', tx());
assert.strictEqual(s.state, 'tx');
assert.strictEqual(s.tone, 'red');
assert.strictEqual(s.main, '20m · 14.074 MHz', 'the band stays; power and SWR are in the slot bar');
assert.strictEqual(s.sub, 'Sending K9ABC KB2SLO R-09 · 1500 Hz');
assert.strictEqual(s.stop, 'Stop TX');
assert.strictEqual(s.label, '', 'Stop takes the label\'s place');
// With channels on several bands it names the one on the air, whichever band that is (channelBarLabel(), op_band.js).
assert.strictEqual(bar('ready', tx(), { txWhere: '10m · FT8 28.074 MHz' }).main, '10m · FT8 28.074 MHz',
                   'the channel transmitting, not the radio\'s band');
assert.strictEqual(bar('ready', null, { txWhere: '10m · FT8 28.074 MHz' }).main, '20m · 14.074 MHz', 'at rest, the radio\'s band');
assert.strictEqual(bar('ready', tx({ x: 'CQ KB2SLO FN30' }), { ourCq: true }).stop, 'Stop CQ');
// The readout inside the slot bar (txReadout()).
const ro = (hud, tuning, ms, pct) => sb.txReadout(tx(hud), !!tuning, ms === undefined ? 5000 : ms, pct);
assert.strictEqual(ro({}).text, '4.9 W · SWR 1.30');
assert.strictEqual(ro({}).dead, false);
assert.strictEqual(ro({ pw: -1, swr: -1 }).text, '— W · SWR —', 'no reading yet is not zero');
assert.strictEqual(ro({ wrblk: true }).text, 'Write blocked');
assert.strictEqual(ro({ x: 'TUNE' }, true).text, 'Tune · 4.9 W · SWR 1.30', 'Tune % not reported: not named');
assert.strictEqual(ro({ x: 'TUNE' }, true, 5000, '30').text, 'Tune 30% · 4.9 W · SWR 1.30', 'the radio\'s Tune % named');
assert.strictEqual(ro({}, false, 5000, '30').text, '4.9 W · SWR 1.30', 'only while tuning');
assert.strictEqual(ro({ pw: 0, swr: 445 }, false, sb.TX_NO_RF_AFTER_MS + 1).text, '0.0 W · no RF',
  'keyed past the first tone and meter reply at 0 W: no RF, and its SWR means nothing');
assert.strictEqual(ro({ pw: 0, swr: 445 }, false, sb.TX_NO_RF_AFTER_MS + 1).dead, true);
assert.strictEqual(ro({ pw: 0, swr: 163 }, false, 600).dead, false, 'the first poll comes before the first tone');
s = bar('ready', tx({ x: 'TUNE' }), { tune: true });
assert.strictEqual(s.state, 'tune');
assert.strictEqual(s.stop, 'Stop Tune');
assert(s.sub.indexOf('Tuning') === 0);

// The open question, decided 2026-10-25: CAT lost mid-transmission keeps Transmitting and Stop.
for (const chip of ['lost', 'drift', 'found', 'nodecode', 'none']) {
  s = bar(chip, tx());
  assert.strictEqual(s.state, 'tx', chip + ' mid-transmission keeps Transmitting');
  assert.strictEqual(s.stop, 'Stop TX', chip + ' mid-transmission keeps Stop');
}
assert(/· CAT lost$/.test(bar('lost', tx()).sub), 'and the sub-line says CAT is lost');
assert(!/CAT lost/.test(bar('ready', tx()).sub));

// 3, first: no contact with the station outranks a radio problem and Ready, but not the air.
s = bar('lost', null, { linkLost: true });
assert.strictEqual(s.state, 'nolink');
assert.strictEqual(s.tone, 'red');
assert.strictEqual(s.main, 'No contact with the station');
assert.strictEqual(bar('ready', null, { linkLost: true }).state, 'nolink');
assert.strictEqual(bar('ready', tx(), { linkLost: true }).state, 'tx', 'on the air keeps its Stop');
assert.strictEqual(bar('ready', null, { linkLost: false }).state, 'ready');

// Not paired comes after no contact and before a radio problem; on the air still wins.
s = bar('lost', null, { unpaired: true });
assert.strictEqual(s.state, 'unpaired');
assert.strictEqual(s.tone, 'amber');
assert.strictEqual(s.sub, 'Not paired · press the button on the sidekick');
assert.strictEqual(bar('ready', null, { unpaired: true, linkLost: true }).state, 'nolink');

assert.strictEqual(bar('ready', tx(), { unpaired: true }).state, 'tx');

// A sidekick with no main board (webapp.md, The radio bar): its own state, saying what to check. It outranks No
// contact, which cannot say which end is missing, and Not paired, since pairing would change nothing yet.
// A sweep running: said on every tab, with its Stop, whatever the chip (decided 2026-11-16: leaving the
// sweep page while it ran left no way to see or stop it).
s = bar('ready', null, { sweep: true });
assert.strictEqual(s.state, 'sweep');
assert.strictEqual(s.tone, 'red');
assert.strictEqual(s.stop, 'Stop sweep');
assert(/tap to open the sweep/.test(s.sub));
assert.strictEqual(bar('drift', null, { sweep: true }).state, 'sweep', 'over a radio-bar problem state');
assert.strictEqual(bar('ready', null, { sweep: true, unpaired: true }).state, 'sweep', 'unpaired still sees it');
assert.strictEqual(bar('ready', null, { sweep: true, linkLost: true }).state, 'nolink', 'a lost link knows nothing current');
assert.strictEqual(bar('ready', tx({ x: 'TUNE' }), { sweep: true, tune: true }).state, 'tune', 'a keyed transmission says itself');
assert.strictEqual(bar('ready', null, {}).state, 'ready', 'no sweep, no sweep state');

s = bar('none', null, { noMain: true });
assert.deepStrictEqual([s.state, s.tone, s.main, s.sub, s.stop],
  ['nomain', 'red', 'Main board not connected', 'Check the cable between the boards and the main board\u2019s power', '']);
assert.strictEqual(bar('ready', null, { noMain: true, linkLost: true }).state, 'nomain');
assert.strictEqual(bar('none', null, { noMain: true, unpaired: true }).state, 'nomain');
assert.strictEqual(bar('ready', null, { linkLost: true }).state, 'nolink', 'no word of a main board either way: No contact, as before');

// When it is said (mainBoardAway(), linkLost()), on the page's own functions with a clock.
{
  const w = clocked({ lastConfigOkMs: 0, sidekickAnswerMs: 0, mainBoardLinked: null, pageLoadedMs: 1000, now: 1000 });
  const at = (ms) => { w.now = ms; return [w.mainBoardAway(), w.linkLost()]; };
  assert.deepStrictEqual(at(5000), [false, false], 'a page just loaded says nothing yet');
  assert.deepStrictEqual(at(31001), [false, true], 'a page that never had an answer says No contact after 30 s (it said nothing, before)');
  // The sidekick answers that it has no main board: known from the first reply, with no good answer ever seen.
  w.now = 6000; w.noteSidekickAnswer({ ok: false, host_linked: '0' });
  assert.deepStrictEqual(at(6001), [true, false], 'Main board not connected, at once');
  assert.deepStrictEqual(at(16000), [true, false], 'and still, between replies that take the sidekick 5 s each');
  assert.deepStrictEqual(at(36001), [false, true], 'the sidekick went quiet too: No contact');
  // Plugged in: the next reply clears it.
  w.now = 40000; w.noteSidekickAnswer({ host_linked: '1' }); w.lastConfigOkMs = 40000;
  assert.deepStrictEqual(at(40001), [false, false], 'cleared by the reply that says a main board is linked');
  // A main board that is linked and stops answering config is not this state.
  w.now = 60000; w.noteSidekickAnswer({ ok: false, host_linked: '1' });
  assert.deepStrictEqual(at(71000), [false, true], 'linked but not answering for 30 s: No contact');
  // A sidekick from before it said (no host_linked) changes nothing.
  const o = clocked({ lastConfigOkMs: 0, sidekickAnswerMs: 0, mainBoardLinked: null, pageLoadedMs: 0, now: 0 });
  o.now = 1000; o.noteSidekickAnswer({ ok: false });
  assert.strictEqual(o.mainBoardAway(), false);
}


// 2. A transmission that did not go outranks a radio problem, and offers no Stop.
s = bar('lost', tx({ aborted: true, reason: 'SWR protection' }), { swrTrips: 1 });
assert.strictEqual(s.state, 'trip');
assert.strictEqual(s.tone, 'red');
assert.strictEqual(s.sub, 'Stopped, not sent · K9ABC tries next slot');
assert.strictEqual(s.stop, '');
s = bar('ready', tx({ aborted: true, reason: 'SWR protection' }), { swrTrips: 2 });
assert.strictEqual(s.state, 'trip2');
assert.strictEqual(s.sub, 'CQ ended · queue cleared · check the antenna');
assert.strictEqual(bar('ready', tx({ nk: true, reason: 'SWR protection' })).state, 'trip2',
  'a slot skipped for SWR protection is the stopped state');
assert.strictEqual(bar('ready', null, { swrTrips: 2 }).state, 'trip2', 'stopped stays said until the next transmission');
assert.strictEqual(bar('ready', null, { swrTrips: 1 }).state, 'ready', 'one trip is over when its slot is');
// The tap that starts a stopped station again is asked for, once for each stop (swrStopAsk()).
{
  let asked = 0;
  const yes = () => { asked++; return true; }, no = () => { asked++; return false; };
  const t = { count: 0, cur: null, latched: false, acked: false };
  assert(sb.swrStopAsk(t, no) && asked === 0, 'a station that is not stopped asks nothing');
  t.count = 1;
  assert(sb.swrStopAsk(t, no) && asked === 0, 'nor one trip, which the station retries');
  t.count = 2;
  assert(!sb.swrStopAsk(t, no) && asked === 1, 'stopped: the start is asked for, and No sends nothing');
  assert(!sb.swrStopAsk(t, no) && asked === 2, 'and is asked again');
  assert(sb.swrStopAsk(t, yes) && asked === 3, 'Yes goes on');
  assert(sb.swrStopAsk(t, no) && asked === 3, 'and the taps after it are not asked: several stations queued are one decision');
  // The next stop is asked for again.
  sb.noteTxHud(t, { active: false });
  sb.noteTxHud(t, { active: true, aborted: true, reason: 'SWR protection: latched' });
  assert(t.count >= 2 && !t.acked && !sb.swrStopAsk(t, no) && asked === 4, 'a new stop is asked for anew');
}
// A radio with a latch of its own (an HL2) stops the station at its first trip: never "tries next slot".
s = bar('ready', tx({ aborted: true, reason: 'SWR protection: latched' }), { swrTrips: 2, swrLatched: true });
assert.strictEqual(s.state, 'trip2');
assert.strictEqual(s.main, 'Stopped: high SWR');
assert.strictEqual(s.sub, 'CQ ended · queue cleared · check the antenna');
assert.strictEqual(bar('ready', tx({ aborted: true, reason: 'SWR protection: latched' })).main, 'Stopped: high SWR',
  'from the reason alone, before the count is in');
assert.strictEqual(bar('ready', tx({ nk: true, reason: 'SWR protection: latched' })).main, 'Stopped: high SWR',
  'a slot skipped while latched');
assert.strictEqual(bar('ready', null, { swrTrips: 2, swrLatched: true }).main, 'Stopped: high SWR', 'and after its slot');
assert.strictEqual(bar('ready', null, { swrTrips: 2 }).main, 'Stopped: SWR tripped twice', "a QMX's two trips keep their words");
// Tune ended by the main board on high SWR: said as itself, with the reading, and not counted as a trip.
s = bar('ready', tx({ aborted: true, reason: 'Tune: SWR 9.98 over 3.0', x: 'TUNE' }));
assert.strictEqual(s.state, 'tuneswr');
assert.strictEqual(s.tone, 'red');
assert.strictEqual(s.main, 'Tune stopped: high SWR');
assert.strictEqual(s.sub, 'SWR 9.98 over 3.0 \u00b7 check the antenna');
assert.strictEqual(s.stop, '', 'nothing on the air to stop');
{
  const track = { count: 0, cur: null };
  sb.noteTxHud(track, tx({ x: 'TUNE' }));
  sb.noteTxHud(track, tx({ aborted: true, reason: 'Tune: SWR 9.98 over 3.0', x: 'TUNE' }));
  assert.strictEqual(track.count, 0, "the main board's Tune stop is not a trip of the radio's protection");
}
s = bar('lost', tx({ nk: true, reason: 'CAT not ready' }));
assert.strictEqual(s.state, 'notkeyed');
assert.strictEqual(s.tone, 'amber');
assert(s.sub.indexOf('Not counted: CAT not ready') === 0);
assert.strictEqual(s.stop, '', 'not keyed: nothing on the air to stop');
assert.strictEqual(bar('ready', tx({ aborted: true, reason: 'low battery' })).state, 'aborted');

// noteTxHud counts tripped transmissions in a row, once per transmission, and a clean one resets.
const t = { count: 0, cur: null };
const feed = (...evs) => evs.forEach((e) => sb.noteTxHud(t, e));
const on = { active: true }, trip = { active: true, aborted: true, reason: 'SWR protection' }, off = { active: false };
feed(on, trip, trip, trip, off);
assert.strictEqual(t.count, 1, 'repeated HUD events of one tripped transmission count once');
feed(on, trip, off);
assert.strictEqual(t.count, 2, 'a second tripped transmission in a row');
feed(on, on, off);
assert.strictEqual(t.count, 0, 'a clean transmission resets the count');
feed(on, trip, off, { active: true, nk: true, reason: 'SWR protection' }, off);
assert.strictEqual(t.count, 1, 'a skipped slot is not a transmission');
feed(on, on, off);
const latch = { active: true, aborted: true, reason: 'SWR protection: latched' };
feed(on, latch, latch, off);
assert(t.count === 2 && t.latched === true, "a radio's own latch stops the station at one trip");
feed(on, on, off);
assert(t.count === 0 && t.latched === false, 'and a clean transmission clears it');

// A stop the main board made mid-slot stays said after its slot, until the bar is tapped or the next
// transmission starts (noteHeldStop()); radioBarState() says a held stop under a link or pairing problem.
{
  const watchdog = tx({ aborted: true, reason: 'keyed too long', x: '' });
  const tuneSwr = tx({ aborted: true, reason: 'Tune: SWR 9.98 over 3.0', x: 'TUNE' });
  // Feeds readings as renderRadioBar() does: each one's live state, then the held stop.
  const run = (readings, fresh = true) => {
    let held = null, prev = '';
    const shown = readings.map((r) => {
      if (r === 'tap') { held = null; return 'tap'; }
      const live = bar(r.chip || 'ready', r.hud);
      held = sb.noteHeldStop(held, live, prev, fresh);
      prev = live.state;
      return held ? bar(r.chip || 'ready', r.hud, { held }).state : live.state;
    });
    return { shown, held };
  };
  let r = run([{ hud: tx({ x: 'TUNE' }) }, { hud: watchdog }, { hud: watchdog }, { hud: null }, { hud: null }]);
  assert.deepStrictEqual(r.shown, ['tune', 'aborted', 'aborted', 'aborted', 'aborted'],
    'the watchdog\'s stop is still said after its slot');
  assert.strictEqual(r.held.sub, 'keyed too long');
  r = run([{ hud: tuneSwr }, { hud: null }]);
  assert.deepStrictEqual(r.shown, ['tuneswr', 'tuneswr'], 'Tune stopped on high SWR is held too');
  r = run([{ hud: watchdog }, { hud: null }, 'tap', { hud: null }]);
  assert.deepStrictEqual(r.shown, ['aborted', 'aborted', 'tap', 'ready'], 'a tap clears it');
  r = run([{ hud: watchdog }, 'tap', { hud: watchdog }, { hud: null }]);
  assert.deepStrictEqual(r.shown, ['aborted', 'tap', 'aborted', 'ready'],
    'a tap during its slot is not undone by the next reading of the same stop');
  r = run([{ hud: watchdog }, { hud: null }, { hud: tx() }, { hud: null }]);
  assert.deepStrictEqual(r.shown, ['aborted', 'aborted', 'tx', 'ready'], 'the next transmission clears it');
  r = run([{ hud: watchdog }, { hud: null }, { hud: tx({ x: 'TUNE' }) }]);
  assert.strictEqual(r.held, null, 'Tune clears it');
  r = run([{ hud: tx({ aborted: true, reason: 'SWR protection' }) }, { hud: null }]);
  assert.deepStrictEqual(r.shown, ['trip', 'ready'], 'a single SWR trip is over when its slot is');
  r = run([{ hud: tx({ nk: true, reason: 'CAT not ready' }) }, { hud: null }]);
  assert.deepStrictEqual(r.shown, ['notkeyed', 'ready'], 'not keyed is not held');
  r = run([{ hud: watchdog }, { hud: null }], false);
  assert.deepStrictEqual(r.shown, ['aborted', 'ready'], 'a stop replayed from an earlier visit\'s cache is not held');
  r = run([{ hud: watchdog }, { hud: null }, { hud: watchdog }]);
  assert.strictEqual(r.held.state, 'aborted', 'a second stop while one is held is still held');
  const held = bar('ready', watchdog);
  assert.strictEqual(bar('ready', null, { held, linkLost: true }).state, 'nolink', 'no contact outranks a held stop');
  assert.strictEqual(bar('ready', null, { held, unpaired: true }).state, 'unpaired', 'so does not paired');
  assert.strictEqual(bar('none', null, { held }).state, 'aborted', 'a held stop outranks a radio problem');
  assert.strictEqual(bar('ready', tx(), { held }).state, 'tx', 'on the air outranks it');
}

assert.strictEqual(sb.utcDayLeft(Date.UTC(2026, 9, 25, 20, 48, 0)), '3h12m');
assert.strictEqual(sb.utcDayLeft(Date.UTC(2026, 9, 25, 23, 59, 30)), '0h01m');

console.log('PASS: radio bar');
