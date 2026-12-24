#!/usr/bin/env node
// listen_core.js (docs/architecture/listen.md): the stretch of a band asked for, the stream's bytes, the
// signals found in a waterfall and the audio's way to the browser's rate, run under node without a page.
// bands.js is loaded first, as listen.html does.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');

const app = path.join(__dirname, '..', 'app');
const root = path.join(__dirname, '..', '..');
const ctx = vm.createContext({});
vm.runInContext(fs.readFileSync(path.join(app, 'bands.js'), 'utf8'), ctx);
vm.runInContext(fs.readFileSync(path.join(app, 'listen_clean.js'), 'utf8'), ctx);
vm.runInContext(fs.readFileSync(path.join(app, 'listen_core.js'), 'utf8'), ctx);
const L = vm.runInContext('ListenCore', ctx);

let failed = false;
function check(ok, msg) {
  if (!ok) { console.error('FAIL: ' + msg); failed = true; }
}
function same(a, b, msg) {
  check(JSON.stringify(a) === JSON.stringify(b), msg + ' (got ' + JSON.stringify(a) + ', want ' + JSON.stringify(b) + ')');
}

// The firmware's numbers, read from its own headers: a copy here that drifts would misread the stream.
const proto = fs.readFileSync(path.join(root, 'components', 'porta_proto', 'include', 'porta_proto.h'), 'utf8');
const dsp = fs.readFileSync(path.join(root, 'components', 'listen_dsp', 'include', 'listen_dsp.h'), 'utf8');
const define = (text, name) => {
  const m = text.match(new RegExp('#define\\s+' + name + '\\s+\\(?(-?\\d+)'));
  if (!m) { check(false, name + ' is in the header'); return NaN; }
  return Number(m[1]);
};
check(L.STATUS_LEN === define(proto, 'PORTA_LISTEN_STATUS_LEN'), 'STATUS_LEN equals PORTA_LISTEN_STATUS_LEN');
check(L.AUDIO_RATE === define(dsp, 'LISTEN_AUDIO_RATE_HZ'), 'AUDIO_RATE equals LISTEN_AUDIO_RATE_HZ');
check(L.AM_RATE === define(dsp, 'LISTEN_AM_RATE_HZ'), 'AM_RATE equals LISTEN_AM_RATE_HZ');
check(L.AM_LOW === define(dsp, 'LISTEN_WIDE_LOW_HZ') && L.AM_HIGH === define(dsp, 'LISTEN_WIDE_HIGH_HZ'), 'AM\'s band is the wide channel\'s');
check(/PORTA_LISTEN_SIDE_UPPER = 0,\s+PORTA_LISTEN_SIDE_LOWER = 1,\s+PORTA_LISTEN_SIDE_AM = 2,/.test(proto), 'the sides are numbered as the page reads them');
check(L.STEPS_PER_DB === define(dsp, 'LISTEN_ROW_STEPS_PER_DB'), 'STEPS_PER_DB equals LISTEN_ROW_STEPS_PER_DB');

// ---- What a QMX tunes to (docs/architecture/radio.md): its bands' ranges, and inside them only the amateur
// bands unless the radio says it may leave them. A centre is the radio's oscillator, 12 kHz below its dial.
{
  const qmx = { radio: '2', radio_rx_outside: '0',
    radio_band_hz: '4000000-6000000 6000000-7500000 7500000-10500000 10500000-14500000 14500000-20000000 20000000-24000000' };
  check(L.reachOf({ radio: '6', radio_band_hz: qmx.radio_band_hz }) === null, 'an HL2 has no reach: it tunes anywhere');
  check(L.reachOf({ radio: '2' }) === null && L.reachOf({ radio: '2', radio_band_hz: '? ?' }) === null,
    'a radio whose ranges were not read is not held to any');
  const kept = L.reachOf(qmx);
  check(kept.kept === true, 'a radio that stays in the amateur bands says so');
  same(kept.spans, [[5318000, 5395000], [6988000, 7288000], [10088000, 10138000], [13988000, 14338000], [18056000, 18156000], [20988000, 21438000]],
    'kept in: each amateur band inside a range, 12 kHz down');
  const out = L.reachOf(Object.assign({}, qmx, { radio_rx_outside: '1' }));
  same(out.spans, [[3988000, 23988000]], 'let out: the ranges, which join end to end');
  check(out.kept === false && L.reachOf(Object.assign({}, qmx, { radio_rx_outside: '?' })).kept === false,
    'a setting not read is not held against the radio');
  check(L.reachOffers(kept, 14150000, 14350000) && L.reachOffers(kept, 7000000, 7125000), 'kept in: 20 m phone and 40 m CW are offered');
  check(!L.reachOffers(kept, 5900000, 6200000) && !L.reachOffers(kept, 28000000, 29700000) && !L.reachOffers(kept, 3500000, 4000000),
    'kept in: not 49 m, and not a band the radio has no range for');
  check(L.reachOffers(out, 5900000, 6200000) && !L.reachOffers(out, 28000000, 29700000) && !L.reachOffers(out, 530000, 1700000),
    'let out: 49 m, but still not 10 m or medium wave');
  check(L.reachOffers(null, 530000, 1700000), 'no reach offers everything');
  const v = { rate: 48000, center: 14172000, viewLo: 14150000, viewHi: 14194160 };
  check(L.reachView(kept, v) === v && L.reachView(null, v) === v, 'a view in reach is left alone');
  same(L.reachView(kept, { rate: 48000, center: 14350000, viewLo: 14328000, viewHi: 14372000 }),
    { rate: 48000, center: 14338000, viewLo: 14316000, viewHi: 14360000 }, 'a view dragged past the band stops at its edge, moved whole');
  same(L.reachView(kept, { rate: 48000, center: 13950000, viewLo: 13930000, viewHi: 13970000 }).center, 13988000, 'and at its low edge');
  same(L.reachView(out, { rate: 48000, center: 24500000, viewLo: 24480000, viewHi: 24520000 }).center, 23988000, 'let out: at the last range\'s end');
  check(L.reachHolds(kept, 14285000, 48000) && L.reachHolds(kept, 14350000, 48000), 'a frequency in a band can be gone to, its top edge too');
  check(!L.reachHolds(kept, 9500000, 48000) && L.reachHolds(out, 9500000, 48000) && !L.reachHolds(out, 1000000, 48000) && L.reachHolds(null, 1000000, 48000),
    '9,500 kHz only when let out, medium wave never on this radio, anything with no reach');
}

// ---- Where to listen.
same(L.sections(20).map((s) => [s.key, s.lo, s.hi]), [['cw', 14000, 14150], ['phone', 14150, 14350]], '20 m is CW to 14.150 and phone above');
same(L.sections(30).map((s) => s.key), ['cw'], '30 m has no phone');
same(L.sections(60).map((s) => s.key), ['phone'], '60 m is all channels');
same(L.sections(999), [], 'no such band, no stretches');

// Who may transmit where, in the US (planAt(), planIn()): read by a listener, checked by nothing.
const plan = (khz) => (L.planAt(khz * 1000) || {}).text;
same(plan(14010), '20 m \u00b7 CW & data \u00b7 US: Extra only', "20 m's first 25 kHz are Extra's alone");
same(plan(14025), '20 m \u00b7 CW & data \u00b7 US: General and up', 'a stretch holds its low edge');
same(plan(14160), '20 m \u00b7 Phone \u00b7 US: Extra only', "and the first 25 kHz of 20 m's phone");
same(plan(14200), '20 m \u00b7 Phone \u00b7 US: Extra, and Advanced', 'Advanced is said second, where it has what General has not');
same(plan(14225), '20 m \u00b7 Phone \u00b7 US: General and up', "General's phone starts at 14.225");
same(plan(14350), '20 m \u00b7 Phone \u00b7 US: General and up', "the band's top edge is inside it");
same(plan(7100), '40 m \u00b7 CW & data \u00b7 US: General and up, Technician on CW', 'a Technician has CW on 40 m, and no more');
same(plan(28400), '10 m \u00b7 Phone \u00b7 US: General and up, Technician on sideband', "10 m's phone to 28.5 is a Technician's as sideband");
same(plan(28100), '10 m \u00b7 CW & data \u00b7 US: Technician and up', "10 m's CW and data is a Technician's whole");
same(plan(28600), '10 m \u00b7 Phone \u00b7 US: General and up', 'and above 28.5 is not');
same(plan(10120), '30 m \u00b7 CW & data \u00b7 US: General and up', '30 m is General and up, with no phone');
same(plan(5357), '60 m \u00b7 Channels \u00b7 US: General and up', '60 m is channels');
same([plan(9500), plan(14350.5), plan(27185)], [undefined, undefined, undefined], 'outside the ham bands there is no line');
check(Object.keys(L.US_PLAN).every((n) => {
  const r = L.US_PLAN[n], e = L.edgesOf(+n);
  return r[0][0] === e[0] && r[r.length - 1][1] === e[1] && r.every((x, i) => x[0] < x[1] && (!i || r[i - 1][1] === x[0]));
}), "each band's stretches run edge to edge with no gap and no overlap");
check(Object.keys(L.US_PLAN).every((n) => L.US_PLAN[n].every((x) => x[2] !== 'T' || +n === 10)), 'a Technician leads no HF stretch but on 10 m');
same(L.planIn(14140000, 14180000).map((s) => [s.lo / 1000, s.hi / 1000, s.cls]), [[14025, 14150, 'G'], [14150, 14175, 'E'], [14175, 14225, 'E']],
  'the stretches a view touches, for the axis');
same(L.labelsIn(14050000, 14110000).map((l) => l.text), ['Beacons', 'FT8', 'FT4', 'QRP CW', 'WSPR'],
  "the ham bands' marks come after the places, and not where a place is named already");
// Shortwave broadcast, beside the ham bands.
same(L.groups().map((g) => g.key), ['ham', 'bc', 'util', 'ota'], 'the groups of bands');
same(L.groupBands('bc').map((b) => b.name), ['US AM broadcast', '90 m', '60 m', '49 m', '41 m', '31 m', '25 m', '22 m', '19 m', '16 m', '13 m', '11 m'], 'the broadcast bands offered');
same(L.groupBands('util').map((b) => b.name), ['CB 11 m', 'Time signals', 'Aviation', 'Military', 'Marine', 'Beacons & nets'], 'and the rest of HF');
same([L.groupOf(20), L.groupOf('bc49'), L.groupOf('cb'), L.groupOf('time')], ['ham', 'bc', 'util', 'util'], 'each band\'s group');
same(L.sections('bc41'), [{ key: 'am', name: 'Broadcast', lo: 7300, hi: 7600 }], 'a broadcast band is one stretch');
same(L.sections('bc49').map((x) => [x.lo, x.hi]), [[5800, 6055], [6050, 6300]], '49 m is two: it is as wide as its stations are, not as its allocation');
same([L.tapTune(5850300, []), L.tapTune(9394800, []), L.tapTune(7489000, []), L.tapTune(5130100, [])].map((t) => t.hz), [5850000, 9395000, 7490000, 5130000],
  'a tap on a broadcaster outside the allocation (5,850, 9,395, 7,490, 5,130) is its channel, its carrier');
same(L.sections('mw'), [{ key: 'am0', name: 'Broadcast', lo: 530, hi: 830 }, { key: 'am1', name: 'Broadcast', lo: 820, hi: 1120 },
  { key: 'am2', name: 'Broadcast', lo: 1110, hi: 1410 }, { key: 'am3', name: 'Broadcast', lo: 1400, hi: 1700 }],
  'the US AM band, three times a stream wide, is four stretches that share a channel with the next');
same(L.sections('cb'), [{ key: 'am0', name: 'CB', lo: 26960, hi: 27190 }, { key: 'am1', name: 'CB', lo: 27180, hi: 27410 }], 'CB is two');
same(L.sections('bc19').map((x) => [x.lo, x.hi]), [[15100, 15345], [15340, 15585], [15580, 15830]], '19 m is three, on its 5 kHz channels');
for (const key of L.groupBands('bc').map((x) => x.key).concat(['cb'])) {
  const st = L.sections(key), e = L.edgesOf(key), flat = 384000 * L.USABLE;
  check(st[0].lo === e[0] && st[st.length - 1].hi === e[1] && st.every((x) => (x.hi - x.lo) * 1000 <= flat) &&
    st.every((x, i) => i === 0 || (x.lo < st[i - 1].hi && x.lo > st[i - 1].lo)),
    key + '\'s stretches cover it edge to edge, each within a stream, each overlapping the last');
  const plan = st.map((x) => L.planSection(x.lo * 1000, x.hi * 1000, 384000));
  check(plan.every((v, i) => v.viewLo === st[i].lo * 1000 && v.viewHi === st[i].hi * 1000), 'and each opens whole (' + key + ')');
}
// Places: each a stretch of its own, 24 kHz about one frequency, that says what to tune.
same(L.sections('time')[2], { key: 'p2', name: 'WWV 5', lo: 4988, hi: 5012, tune: { hz: 5000000, mode: 'am' } }, 'a place is a narrow view and a tune, a time signal as AM');
same(L.sections('nets').filter((s) => s.tune.mode !== 'usb').map((s) => s.name + ' ' + s.tune.mode).slice(0, 3),
     ['W1AW code 3,581.5 cw', 'SSTV 3,845 lsb', 'W1AW code 7,047.5 cw'], 'code practice is CW, and what is on 80 m the lower sideband');
same(L.sections('nets').filter((s) => /^SSTV /.test(s.name)).map((s) => s.tune.hz / 1000 + ' ' + s.tune.mode),
     ['3845 lsb', '7171 lsb', '14230 usb', '21340 usb', '28680 usb'], 'slow-scan\'s five frequencies are places, each on its band\'s sideband');
check(L.sections('nets').find((s) => s.name === 'W1AW code 3,581.5').tune.hz === 3581500, 'a place on a half kilohertz is tuned to it');
['time', 'air', 'mil', 'sea', 'nets'].forEach((k) => {
  const v = L.sections(k).map((s) => L.planSection(s.lo * 1000, s.hi * 1000, 384000));
  check(v.every((x) => x.rate === 48000 && x.viewHi - x.viewLo === 24000), k + ': every place opens as 24 kHz of the slowest stream');
  check(L.sections(k).every((s) => s.tune.hz > 1000000 && s.tune.hz < 30000000 && /\d/.test(s.name)), k + ': every place is on HF and names its frequency');
});
// What opens: the low bands after dark, the high ones by day.
same([L.groupOpens('bc', 22), L.groupOpens('bc', 12), L.groupOpens('util', 12)], ['bc49', 'bc25', 'time'], 'broadcast opens on 49 m at night and 25 m by day; utility on the time signals');
same([L.sectionOpens('time', 22), L.sectionOpens('time', 12), L.sectionOpens(20, 12)].map((k) => k && L.sections('time').find((s) => s.key === k).name),
     ['WWV 5', 'WWV 10', null], 'and the time signals on 5 MHz at night, 10 by day; a ham band leaves it to the page');
// Activators: POTA's and SOTA's spots as places. Voice and CW on the HF ham bands, half an hour old at most,
// newest first, one for a call and frequency; POTA's time is UTC though it does not say so.
{
  const now = Date.parse('2026-12-23T03:00:00Z');
  const pota = [
    { activator: 'k1abc', frequency: '14285', mode: 'SSB', reference: 'US-1234', name: 'Some Park', locationDesc: 'US-VA', spotTime: '2026-12-23T02:55:00' },
    { activator: 'K1ABC', frequency: '14285.2', mode: 'SSB', reference: 'US-1234', locationDesc: 'US-VA', spotTime: '2026-12-23T02:40:00' },
    { activator: 'W2X', frequency: '7035.5', mode: 'CW', reference: 'US-1', locationDesc: 'US-NY,US-NJ', spotTime: '2026-12-23T02:58:00' },
    { activator: 'W3Y', frequency: '14074', mode: 'FT8', spotTime: '2026-12-23T02:58:00' },
    { activator: 'W4Z', frequency: '7200', mode: 'SSB', spotTime: '2026-12-23T01:00:00' },
    { activator: 'W5Q', frequency: '146520', mode: 'FM', spotTime: '2026-12-23T02:58:00' },
    { activator: 'W6R', frequency: '5357', mode: 'SSB', spotTime: '2026-12-23T02:57:00' }
  ];
  const sota = [
    { activatorCallsign: 'G4ABC/P', frequency: 7.118, mode: 'ssb', summitCode: 'G/LD-001', timeStamp: '2026-12-23T02:50:00.5Z' },
    { activatorCallsign: 'G4OLD', frequency: 7.1, mode: 'SSB', summitCode: 'DEPRECATED', timeStamp: '2026-12-23T02:50:00Z' }
  ];
  const got = L.parseSpots(pota, sota, now);
  same(got.map((x) => x.name), ['W2X 7,035.5 CW', 'W6R 5,357 SSB', 'K1ABC 14,285 SSB \u00b7 US-VA', 'G4ABC/P 7,118 SSB'], 'the spots worth a tap, newest first');
  same(got.map((x) => x.mode), ['cw', 'usb', 'usb', 'lsb'], 'CW as CW, phone as the band\'s sideband, 60 m the upper');
  same(L.parseSpots(null, sota, now).length, 1, 'one programme that did not answer leaves the other\'s');
  // From a station in Texas: nearest first, with how far; one with no position last.
  {
    const here = { lat: 30.27, lon: -97.79 };
    const p2 = [
      { activator: 'JA1FAR', frequency: '14250', mode: 'SSB', locationDesc: 'JP-TK', spotTime: '2026-12-23T02:59:00', latitude: 35.7, longitude: 139.7 },
      { activator: 'W5NEAR', frequency: '7200', mode: 'SSB', locationDesc: 'US-TX', spotTime: '2026-12-23T02:40:00', latitude: 31.0, longitude: -97.0 },
      { activator: 'K9MID', frequency: '14285', mode: 'SSB', locationDesc: 'US-IL', spotTime: '2026-12-23T02:50:00', latitude: 41.9, longitude: -87.6 },
      { activator: 'N0WHERE', frequency: '14290', mode: 'SSB', spotTime: '2026-12-23T02:58:00' }
    ];
    same(L.parseSpots(p2, null, now, here, 'mi').map((x) => x.name),
         ['W5NEAR 7,200 SSB \u00b7 US-TX \u00b7 69 mi', 'K9MID 14,285 SSB \u00b7 US-IL \u00b7 983 mi', 'JA1FAR 14,250 SSB \u00b7 JP-TK \u00b7 6,547 mi', 'N0WHERE 14,290 SSB'],
         'from the station\'s grid: nearest first, in its unit, the unplaced last');
    check(/ 111 km$/.test(L.parseSpots(p2, null, now, here, 'km')[0].name), 'or in kilometres');
    same(L.parseSpots(p2, null, now).map((x) => x.label), ['JA1FAR', 'N0WHERE', 'K9MID', 'W5NEAR'], 'with no grid, newest first and no distance');
  }
  same(L.sections('ota'), [], 'no spots, no places');
  L.setSpots(got);
  same(L.sections('ota')[0], { key: 'p0', name: 'W2X 7,035.5 CW', lo: 7023.5, hi: 7047.5, tune: { hz: 7035500, mode: 'cw' } }, 'a spot is a place: 24 kHz about it, tuned');
  same([L.groupOf('ota'), L.groupOpens('ota', 3), L.sectionOpens('ota', 3)], ['ota', 'ota', 'p0'], 'Parks opens on the newest');
  // Names over the waterfall: the activator, then the places; CB's numbers only close in.
  same(L.labelsIn(14150000, 14350000).map((x) => x.hz / 1000 + ' ' + x.text), ['14285 K1ABC', '14230 SSTV', '14300 Maritime net', '14325 Hurricane net'], 'who and what is on 20 m phone');
  same(L.labelsIn(4988000, 5012000), [{ hz: 5000000, text: 'WWV' }], 'a place is named without its frequency');
  same([L.labelsIn(27150000, 27250000).length, L.labelsIn(26960000, 27313280).length], [9, 0], 'CB\'s channels are numbered when 100 kHz is in view, not 350');
  L.setSpots([]);
}
// Scan: the next signal on the air, in the list's order, round and round; quiet ones are passed over.
{
  const sg = (hz, active, mode) => ({ tune: { hz, mode: mode || 'usb' }, active });
  const list = [sg(14200000, true), sg(14230000, false), sg(14250000, true), sg(14300000, true)];
  same(L.scanNext(list, null), { hz: 14200000, mode: 'usb' }, 'from nothing, the first on the air');
  same(L.scanNext(list, { hz: 14200000, mode: 'usb' }), { hz: 14250000, mode: 'usb' }, 'then the next, past one gone quiet');
  same(L.scanNext(list, { hz: 14300000, mode: 'usb' }), { hz: 14200000, mode: 'usb' }, 'and from the last, round to the first');
  same(L.scanNext(list, { hz: 14260000, mode: 'usb' }), { hz: 14300000, mode: 'usb' }, 'from a frequency not in the list, the next above it');
  same(L.scanNext(list, { hz: 14400000, mode: 'usb' }), { hz: 14200000, mode: 'usb' }, 'or, above them all, the first');
  same([L.scanNext([sg(14200000, true)], { hz: 14200000, mode: 'usb' }), L.scanNext([sg(14200000, false)], null), L.scanNext([], null)], [null, null, null],
       'nowhere to go with one signal that is the one heard, or none on the air');
}
// A frequency typed, and the band it is in.
same(['14285', '14,285.5', '7.2', ' 0.81 ', '810', '99', 'abc', '', '-5', '31000', '50'].map(L.parseFreq),
     [14285000, 14285500, 7200000, 810000, 810000, 0, 0, 0, 0, 0, 0], 'kilohertz, or megahertz under 100; nothing off HF');
same([14285000, 6000000, 27185000, 8992000, 810000].map(L.bandFor), [20, 'bc49', 'cb', null, 'mw'], 'the band a frequency belongs to, if any');
// CB: channels 10 kHz apart from 26,965, named by number.
same([L.channelName(27185000), L.channelName(26965000), L.channelName(27405000), L.channelName(27235000), L.channelName(27195000), L.channelName(6000000)],
     ['Ch 19', 'Ch 1', 'Ch 40', 'Ch 24', '', ''], 'a CB channel\'s number, and none between channels or elsewhere');
same(L.tapTune(27187000, []), { hz: 27185000, mode: 'am' }, 'a tap on CB lands on the channel, as AM');
same(L.tapTune(27384000, [{ lo: 27382200, hi: 27384800, db: 20, kind: 'voice', tune: { hz: 27385000, mode: 'lsb' } }]), { hz: 27385000, mode: 'lsb' }, 'but on a sideband voice found there, that voice');
same(L.tapTune(1012000, []), { hz: 1010000, mode: 'am' }, 'medium wave is 10 kHz channels');
same([L.tuneSteps('usb', 1010000), L.tuneSteps('usb', 27185000)], [[100, 10000], [100, 10000]], 'and steps by them, as CB does');
same([L.edgesOf('bc41'), L.edgesOf(20), L.edgesOf('nope')], [[7300, 7600], [14000, 14350], null], 'a band\'s edges, ham or broadcast');
check(L.modeAt(6000000) === 'am' && L.modeAt(7350000) === 'am' && L.modeAt(1010000) === 'am' && L.modeAt(7250000) === 'lsb', 'a broadcast station is AM; 40 m phone stays the lower sideband');
same(L.tapTune(6012300, []), { hz: 6010000, mode: 'am' }, 'a tap in a broadcast band lands on the 5 kHz channel');
same([L.tuneSteps('usb', 6010000), L.tuneSteps('usb', 14200000), L.tuneSteps('cw')], [[100, 5000], [100, 1000], [20, 200]], 'and its step is a channel');
check(L.modeAt(14200000) === 'usb', 'phone on 20 m is the upper sideband');
check(L.modeAt(7200000) === 'lsb', 'phone on 40 m is the lower sideband');
check(L.modeAt(3800000) === 'lsb', 'phone on 80 m is the lower sideband');
check(L.modeAt(5357000) === 'usb', '60 m is the upper sideband, by rule');
check(L.modeAt(14030000) === 'cw', 'the bottom of 20 m is CW');
check(L.modeAt(10120000) === 'cw', '30 m is CW');
check(L.modeAt(8000000) === 'usb' && L.modeAt(11000000) === 'usb' && L.modeAt(3900000) === 'lsb', 'outside the ham bands a voice is the upper sideband, as aircraft and ships are');

let v = L.planSection(14150000, 14350000, 384000);
same(v, { rate: 384000, center: 14250000, viewLo: 14150000, viewHi: 14350000 }, '20 m phone is one 384 kHz stream');
v = L.planSection(7125000, 7300000, 384000);
check(v.rate === 192000 && v.viewLo === 7125000 && v.viewHi === 7300000, '40 m phone fits 192 kHz, the finer waterfall');
v = L.planSection(10100000, 10150000, 384000);
check(v.rate === 96000, '30 m fits 96 kHz');
v = L.planSection(28300000, 29700000, 384000);
check(v.rate === 384000 && v.viewLo === 28300000 && v.viewHi - v.viewLo === Math.floor(384000 * L.USABLE),
      '10 m phone is wider than any stream: its low end, a stream wide');
v = L.planSection(14150000, 14350000, 48000);
check(v.rate === 48000 && v.viewHi - v.viewLo === Math.floor(48000 * L.USABLE), 'a station that streams 48 kHz shows that much');

// Panning keeps the receiver still while the view is inside the stream's flat part, and moves it otherwise.
const start = L.planSection(14150000, 14350000, 384000);
let closer = L.zoomView(start, 0.25, 0.5);
check(closer.viewHi - closer.viewLo === 50000 && closer.center === start.center, 'zooming in keeps the receiver where it is');
check(Math.abs((closer.viewLo + closer.viewHi) / 2 - 14250000) <= 1, 'and keeps the middle in the middle');
let moved = L.panView(closer, 1);
check(moved.viewLo === closer.viewLo + 50000 && moved.center === start.center, 'a pan inside the stream does not retune');
for (let i = 0; i < 4; i++) moved = L.panView(moved, 1);
check(moved.center !== start.center && moved.center % 1000 === 0, 'a pan past the stream retunes, to a whole kilohertz');
check(moved.viewLo >= moved.center - 384000 * L.USABLE / 2 && moved.viewHi <= moved.center + 384000 * L.USABLE / 2, 'and the view is inside the new stream');
check(L.zoomView(start, 0.0001, 0.5).viewHi - L.zoomView(start, 0.0001, 0.5).viewLo === L.MIN_SPAN_HZ, 'a view is never narrower than 6 kHz');
const wide = L.zoomView(start, 100, 0.5);
check(wide.viewHi - wide.viewLo === Math.floor(384000 * L.USABLE), 'nor wider than the stream');
const low = L.placeView({ rate: 384000, center: 0, viewLo: 0, viewHi: 100000 });
check(low.center >= 192000, 'the receiver never asks for a negative frequency');

same(L.requestBody(start, null), 'on 384000 14250000 14150000 14350000 0 usb', 'no tune: a waterfall and no audio');
same(L.requestBody(start, { hz: 14200000, mode: 'usb' }), 'on 384000 14250000 14150000 14350000 14200000 usb', 'an upper sideband tune');
same(L.requestBody(start, { hz: 7200000, mode: 'lsb' }).split(' ').slice(5), ['7200000', 'lsb'], 'a lower sideband tune');
same(L.requestBody(start, { hz: 14030000, mode: 'cw' }).split(' ').slice(5), [String(14030000 - L.CW_PITCH), 'usb'],
     'CW is the upper sideband from a pitch below the signal');
same(L.heardBand({ hz: 14200000, mode: 'usb' }), { lo: 14200150, hi: 14202850 }, 'the upper sideband is heard above its carrier');
same(L.heardBand({ hz: 7200000, mode: 'lsb' }), { lo: 7197150, hi: 7199850 }, 'the lower below');
same(L.requestBody(start, { hz: 14200000, mode: 'am' }).split(' ').slice(5), ['14200000', 'am'], 'an AM tune');
same(L.heardBand({ hz: 6000000, mode: 'am' }), { lo: 5995500, hi: 6004500 }, 'AM is heard each side of its carrier, and wider');
same(L.fmtKhz(14200000), '14,200.0', 'a frequency in kHz');
same(L.fmtKhz(7074150), '7,074.2', 'rounded to 100 Hz');
same(L.fmtKhz(14199960), '14,200.0', 'a round-up carries');

// ---- The stream.
function status(gen, bins, viewLo, viewHi, flags) {
  const p = new Uint8Array(29), d = new DataView(p.buffer);
  p[0] = 1; p[1] = gen; p[2] = 3;
  d.setUint32(3, 14250000, true); d.setUint32(7, viewLo, true); d.setUint32(11, viewHi, true);
  d.setUint32(15, 14200000, true); p[19] = 0; d.setUint16(20, bins, true); d.setInt16(22, -103, true);
  d.setInt8(24, -20); d.setInt8(25, 14); p[26] = flags; d.setUint16(27, 3, true);
  return p;
}
function rowPart(gen, number, offset, bytes) {
  const p = new Uint8Array(6 + bytes.length), d = new DataView(p.buffer);
  p[0] = 2; p[1] = gen; d.setUint16(2, number, true); d.setUint16(4, offset, true); p.set(bytes, 6);
  return p;
}
function audio(first, bytes) {
  const p = new Uint8Array(5 + bytes.length), d = new DataView(p.buffer);
  p[0] = 3; d.setUint32(1, first, true); p.set(bytes, 5);
  return p;
}
// The rows' ring has its own place: here always seven past the audio's.
function reply(next, flags, records) {
  let n = 9;
  records.forEach((r) => { n += 1 + r.length; });
  const out = new Uint8Array(n), d = new DataView(out.buffer);
  d.setUint32(0, next, true); d.setUint32(4, next + 7, true); out[8] = flags;
  let at = 9;
  records.forEach((r) => { out[at] = r.length; out.set(r, at + 1); at += 1 + r.length; });
  return out;
}
const fill = (n, v) => new Uint8Array(n).fill(v);

let rd = L.newReader();
same(L.readerQuery(rd), 'since=4294967280&rows=4294967280', 'the first read asks from a place no ring holds');
let got = L.readReply(rd, reply(1000, 1, [status(7, 500, 14150000, 14350000, 2), rowPart(7, 1, 0, fill(249, 60)),
                                        rowPart(7, 1, 249, fill(249, 61)), rowPart(7, 1, 498, fill(2, 62)), audio(100, fill(40, 0xFF))]));
check(!got.lost, 'the first read is not a loss, though the ring says the place was gone');
same(L.readerQuery(rd), 'since=1000&rows=1007', 'the next read is from where the reply ended, in each ring');
const st = got.status;
check(st && st.gen === 7 && st.rate === 384000 && st.center === 14250000 && st.viewLo === 14150000 && st.viewHi === 14350000 &&
      st.carrier === 14200000 && st.side === 'usb' && st.audioRate === 6000 && st.bins === 500 && st.floorDb === -103 && st.levelDb === -20 && st.lnaDb === 14 &&
      !st.overload && st.audio && st.lost === 3, 'the status, field by field: ' + JSON.stringify(st));
check(got.rows.length === 1 && got.rows[0].bytes.length === 500 && got.rows[0].bytes[0] === 60 && got.rows[0].bytes[249] === 61 &&
      got.rows[0].bytes[499] === 62 && got.rows[0].viewLo === 14150000, 'a row in three parts is one row, with its view');
check(got.audio.length === 1 && got.audio[0].gap === 0 && got.audio[0].ulaw.length === 40, 'audio, with no gap before the first');

// A row split across two replies, and audio that carries on.
got = L.readReply(rd, reply(1300, 0, [rowPart(7, 2, 0, fill(249, 70)), audio(140, fill(10, 0xFF))]));
check(got.rows.length === 0 && got.audio[0].gap === 0, 'half a row is no row yet');
got = L.readReply(rd, reply(1600, 0, [rowPart(7, 2, 249, fill(249, 70)), rowPart(7, 2, 498, fill(2, 70)), audio(160, fill(10, 0xFF))]));
check(got.rows.length === 1, 'the other half arrives in the next reply');
check(got.audio[0].gap === 10, 'ten samples went missing');
// A row with a part missing is dropped; so is one of another generation.
got = L.readReply(rd, reply(1900, 0, [rowPart(7, 3, 0, fill(249, 70)), rowPart(7, 3, 498, fill(2, 70)),
                                      rowPart(8, 4, 0, fill(249, 70)), rowPart(7, 5, 0, fill(249, 1)), rowPart(7, 5, 249, fill(249, 1)),
                                      rowPart(7, 5, 498, fill(2, 1))]));
check(got.rows.length === 1 && got.rows[0].bytes[0] === 1, 'a row missing its middle is dropped, and the next whole one kept');
// The rows' ring lapped: the row in hand is dropped, and it is no loss of audio.
got = L.readReply(rd, reply(2000, 0, [rowPart(7, 9, 0, fill(249, 70))]));
got = L.readReply(rd, reply(2100, 2, [rowPart(7, 9, 249, fill(249, 70)), rowPart(7, 9, 498, fill(2, 70)), audio(170, fill(10, 0xFF))]));
check(!got.lost && got.rows.length === 0 && got.audio[0].gap === 0, 'rows lost are a hole in the waterfall, not in the audio');
got = L.readReply(rd, reply(9000, 1, [rowPart(7, 6, 249, fill(249, 70))]));
check(got.lost && got.rows.length === 0, 'a reader that fell out of the audio\'s ring is told so');
got = L.readReply(rd, reply(9100, 0, [audio(5, fill(10, 0xFF))]));
check(got.audio[0].gap === -1, 'audio that starts again from the beginning is a restart, not a gap');
got = L.readReply(rd, new Uint8Array(3));
check(got.rows.length === 0 && L.readerQuery(rd) === 'since=9100&rows=9107', 'a short reply changes nothing');
got = L.readReply(rd, reply(9100, 0, [new Uint8Array([9, 9, 9])]));
check(got.rows.length === 0 && got.audio.length === 0, 'a record of a kind not known is skipped');
check(L.readReply(rd, new Uint8Array(3600)).full && !L.readReply(L.newReader(), reply(1, 0, [])).full, 'a long reply says to read again at once');

// Before Listen starts, what the ring holds is passed over.
rd = L.newReader();
check(L.readerSkip(rd, new Uint8Array(3600).fill(0, 0, 4)) === true && L.readerQuery(rd) === 'since=0&rows=0', 'a long reply passed over says there is more');
check(L.readerSkip(rd, reply(5000, 1, [audio(77, fill(10, 0xFF))])) === false && L.readerQuery(rd) === 'since=5000&rows=5007', 'a short one is the end of it');
got = L.readReply(rd, reply(5100, 0, [audio(300, fill(10, 0xFF))]));
check(!got.lost && got.audio[0].gap === 0, 'and what follows starts afresh');

// ---- Signals. A 200 kHz view of 20 m phone in 1,000 bins (200 Hz each) over a floor of 64, and the same
// width of 40 m; then 20 kHz of 20 m CW in 1,000 bins (20 Hz each).
function holdOf(bins, floor, marks) {
  const h = L.newHold(bins, 15), row = new Uint8Array(bins);
  for (let j = 0; j < bins; j++) row[j] = floor + (j * 7 % 3);
  marks.forEach((m) => { for (let j = m[0]; j < m[1]; j++) row[j] = floor + m[2] * 2; });
  for (let r = 0; r < 3; r++) L.holdRow(h, row);  // three looks: one is not yet a signal
  return h;
}
let h = holdOf(1000, 64, [[250, 263, 30], [500, 513, 12], [700, 701, 40], [800, 840, 30]]);
check(L.floorOf(h.peak) >= 64 && L.floorOf(h.peak) <= 66, 'the floor is the noise, not the signals');
let sig = L.findSignals(h, 14150000, 14350000, 0);
same(sig.map((s) => s.kind), ['voice', 'voice'], 'two voices; a lone carrier and an 8 kHz slab are neither');
same(sig[0].tune, { hz: 14200000, mode: 'usb' }, 'a voice from 14,200.0 up is the upper sideband of 14,200');
same(sig[1].tune, { hz: 14250000, mode: 'usb' }, 'and the weaker one of 14,250');
check(sig[0].db > sig[1].db && L.bars(sig[0].db) > L.bars(sig[1].db), 'strongest first');
check(L.findSignals(h, 14150000, 14350000, 1).length === 1, 'no more than asked for');

h = holdOf(1000, 64, [[362, 375, 25]]);
sig = L.findSignals(h, 7125000, 7325000, 0);
same(sig[0].tune, { hz: 7200000, mode: 'lsb' }, 'a voice ending at 7,200.0 is the lower sideband of 7,200');

// A voice between syllables: a hold of rows, each with part of it, is still one signal.
h = L.newHold(1000, 15);
for (let r = 0; r < 6; r++) {
  const row = fill(1000, 64);
  for (let j = 250 + (r % 3) * 4; j < 254 + (r % 3) * 4 + 1; j++) row[j] = 120;
  L.holdRow(h, row);
}
sig = L.findSignals(h, 14150000, 14350000, 0);
check(sig.length === 1 && sig[0].kind === 'voice' && sig[0].tune.hz === 14200000, 'a voice is found from its syllables: ' + JSON.stringify(sig));
for (let r = 0; r < 15; r++) L.holdRow(h, fill(1000, 64));
check(L.findSignals(h, 14150000, 14350000, 0).length === 0, 'and forgotten once it has gone');

h = holdOf(1000, 64, [[500, 503, 30], [700, 830, 25]]);
sig = L.findSignals(h, 14020000, 14040000, 0);
same(sig.map((s) => s.kind), ['cw', 'data'], 'in the CW stretch: a narrow signal is CW, a wide one data');
check(sig[0].tune.mode === 'cw' && Math.abs(sig[0].tune.hz - 14030030) <= 20, 'CW is tuned on the signal itself');
check(sig[1].tune.mode === 'usb' && sig[1].tune.hz === 14034000 - 1000 + 1000 - 0 || sig[1].tune.hz % 1000 === 0, 'data is the upper sideband from a whole kilohertz');
check(sig[1].tune.hz <= sig[1].lo && sig[1].lo - sig[1].tune.hz < 1000 + 300, 'and that kilohertz is just below it');
check(L.findSignals(holdOf(1000, 0, []), 14150000, 14350000, 0).length === 0, 'an empty waterfall has no signals');
// A broadcast band, 5,900 to 6,100 in 200 Hz bins: stations are found by channel. One at 6,000 with its
// sidebands, a weak carrier at 6,050, a strong one at 5,950 whose sidebands cover the channels beside it, and
// a carrier on no channel. The weak one fades, as a station on shortwave does: one that does not is below.
{
  const bc = L.newHold(1000, 15);
  for (let r = 0; r < 20; r++) {
    const fade = r % 10 < 5 ? 12 : 18;
    L.holdRow(bc, holdOf(1000, 64, [[475, 525, 20], [500, 501, 40], [750, 751, fade], [220, 280, 30], [250, 251, 45], [610, 611, 30]]).rows[0]);
  }
  const am = L.findSignals(bc, 5900000, 6100000, 0);
  same(am.map((x) => x.kind + ' ' + x.tune.hz + ' ' + x.tune.mode), ['am 5950000 am', 'am 6000000 am', 'am 6050000 am'],
       'stations on their 5 kHz channels, strongest first, as upper sideband; splatter and an off-channel carrier are not');
  const tr = L.newTracks();
  L.trackSignals(tr, am, 1000);
  check(L.trackSignals(tr, [], 50000).length === 3 && L.trackSignals(tr, [], 70000).length === 0, 'a station that fades stays in the list a minute');
}
// The same band over time, a row at a time: a carrier at 6,000 that does not move and has nothing beside it,
// one at 5,950 that fades 8 dB, and one at 6,050 that does not move and has sidebands.
{
  const rowAt = (r) => {
    const row = new Uint8Array(1000);
    for (let j = 0; j < 1000; j++) row[j] = 64 + (j * 7 + r) % 3;
    row[500] = 64 + 50 + r % 2;
    row[250] = 64 + 50 + (r % 40 < 20 ? 0 : 16);
    for (let j = 735; j < 766; j++) row[j] = 64 + 20;
    row[750] = 64 + 50;
    return row;
  };
  const listed = (h, lo, hi) => L.findSignals(h, lo, hi, 0).map((x) => x.tune.hz).sort((a, b) => a - b);
  const bc = L.newHold(1000, 15);
  for (let r = 0; r < 18; r++) L.holdRow(bc, rowAt(r));
  same(listed(bc, 5900000, 6100000), [6050000], 'on shortwave a still carrier with sidebands is a station at once; one with none is not yet');
  for (let r = 18; r < 45; r++) L.holdRow(bc, rowAt(r));
  same(listed(bc, 5900000, 6100000), [5950000, 6050000], 'the one that fades is a station once it has, and the one that never moves is none');
  for (let r = 45; r < 400; r++) L.holdRow(bc, rowAt(r));
  same(listed(bc, 5900000, 6100000), [5950000, 6050000], 'and so it stays');
  // A view's first rows are the radio arriving, 20 dB under what follows: they are not a carrier moving.
  const late = L.newHold(1000, 15);
  for (let r = 0; r < 60; r++) {
    const row = rowAt(r);
    if (r < 5) row[500] = 64 + 10;
    L.holdRow(late, row);
  }
  same(listed(late, 5900000, 6100000), [5950000, 6050000], 'nor do a view\'s first rows, the radio still arriving, make a still carrier a station');
  const mw = L.newHold(1000, 15);
  for (let r = 0; r < 15; r++) L.holdRow(mw, rowAt(r));
  same(listed(mw, 900000, 1100000), [950000, 1000000, 1050000], 'on medium wave a still carrier is a station');
}
// CB, 27,100 to 27,300 in 200 Hz bins: an AM signal on channel 19 (27,185: bin 425) is found by its carrier, and
// a sideband voice with none, under 27,265 (bins 812 to 825), as the lower sideband of that channel.
{
  const cb = holdOf(1000, 64, [[410, 440, 20], [425, 426, 40], [812, 825, 25]]);
  const got = L.findSignals(cb, 27100000, 27300000, 0).map((x) => x.kind + ' ' + x.tune.hz + ' ' + x.tune.mode).sort();
  same(got, ['am 27185000 am', 'voice 27265000 lsb'], 'CB: AM by its channel, sideband by its voice');
}
// One row's spike of noise is not CW; the same bin up in three rows is.
h = L.newHold(1000, 15);
for (let r = 0; r < 15; r++) { const row = fill(1000, 64); if (r === 4) row[300] = 90; if (r % 4 === 0) row[600] = 90; L.holdRow(h, row); }
sig = L.findSignals(h, 14020000, 14040000, 0);
check(sig.length === 1 && sig[0].kind === 'cw' && Math.abs(sig[0].tune.hz - 14032010) <= 20, 'a spike in one row is noise, a bin up in four is a signal: ' + JSON.stringify(sig));

// A strong voice's skirts do not move its carrier: the run over the floor is wide, the voice's own edges are
// where its average falls away.
h = holdOf(1000, 64, [[244, 250, 6], [250, 263, 40], [263, 270, 6]]);
sig = L.findSignals(h, 14150000, 14350000, 0);
check(sig.length === 1 && sig[0].tune.hz === 14200000 && Math.abs(sig[0].lo - 14200000) < 150 && Math.abs(sig[0].hi - 14202600) < 150,
      'skirts 34 dB down are not the voice: ' + JSON.stringify(sig));
same(L.voiceCarrier(14200120), 14200000, 'a carrier read near a whole kilohertz is on it');
same(L.voiceCarrier(7199620), 7200000, 'from either side');
same(L.voiceCarrier(7199480), 7199500, 'and one read between two is taken as read, to 100 Hz');
// A strong lower sideband voice on 7,133 in 200 Hz bins from 7,100: its bass against the carrier, the rest
// tailing off below, and splatter past the carrier 14 dB under it. The carrier is at the cliff, not at
// where the skirt ends.
{
  const loud = holdOf(1000, 64, [[150, 165, 28], [161, 165, 40], [165, 171, 26], [171, 174, 12]]);
  const v = L.findSignals(loud, 7100000, 7300000, 0).filter((x) => x.kind === 'voice');
  same(v.map((x) => x.tune.hz + ' ' + x.tune.mode), ['7133000 lsb'], 'a strong voice\'s splatter past its carrier does not move the carrier');
  const up = holdOf(1000, 64, [[505, 520, 28], [505, 509, 40], [499, 505, 26], [496, 499, 12]]);
  same(L.findSignals(up, 14100000, 14300000, 0).filter((x) => x.kind === 'voice').map((x) => x.tune.hz + ' ' + x.tune.mode), ['14201000 usb'], 'nor an upper sideband voice\'s, below it');
}

// The list: frequencies in use, steady under the finger.
let tr = L.newTracks();
const seen = (hz, mode, kind, db) => ({ lo: hz, hi: hz + 2500, db: db || 20, kind: kind || 'voice', tune: { hz: hz, mode: mode || 'usb' } });
let list = L.trackSignals(tr, [seen(14250000), seen(14200000)], 1000);
same(list.map((t) => [t.tune.hz, t.active]), [[14200000, true], [14250000, true]], 'in order of frequency');
list = L.trackSignals(tr, [seen(14200000)], 9000);
same(list.map((t) => [t.tune.hz, t.active]), [[14200000, true], [14250000, false]], 'one gone quiet stays, marked');
list = L.trackSignals(tr, [seen(14201000)], 10000);
list = L.trackSignals(tr, [seen(14201000)], 11000);
same(list.map((t) => t.tune.hz), [14200000, 14250000], 'two looks that say a kilohertz up do not move it');
list = L.trackSignals(tr, [seen(14200000)], 12000);
list = L.trackSignals(tr, [seen(14201000)], 13000);
list = L.trackSignals(tr, [seen(14201000)], 14000);
same(list.map((t) => t.tune.hz), [14200000, 14250000], 'nor do two more after it was seen where it is');
list = L.trackSignals(tr, [seen(14201000)], 15000);
same(list.map((t) => t.tune.hz), [14201000, 14250000], 'three running do');
list = L.trackSignals(tr, [seen(14201000, 'usb', 'voice'), seen(14203500, 'usb', 'voice')], 16000);
same(list.map((t) => t.tune.hz), [14201000, 14203500, 14250000], 'a voice 2.5 kHz away is another station');
L.trackSignals(tr, [seen(14203500)], 60000);
list = L.trackSignals(tr, [], 16000 + 91000);
same(list.map((t) => t.tune.hz), [14203500], 'a voice not heard for a minute and a half is dropped');
tr = L.newTracks();
L.trackSignals(tr, [seen(14030000, 'cw', 'cw'), seen(14030400, 'cw', 'cw')], 0);
same(L.trackSignals(tr, [], 21000).length, 0, 'CW is kept for less, and 400 Hz apart is two signals');
tr = L.newTracks();
for (let i = 0; i < 20; i++) L.trackSignals(tr, [seen(14150000 + i * 5000, 'usb', 'voice', i)], i);
check(L.trackSignals(tr, [], 30).length === 14, 'the list holds no more than fourteen');

// The dial.
same(L.dialDrag('usb', 14200000, -100), 14200500, 'a drag of 100 pixels to the left tunes a voice up 500 Hz');
same(L.dialDrag('usb', 14200000, 3), 14199990, 'in steps of 10 Hz');
same(L.dialDrag('cw', 14030000, 100), 14029800, 'CW moves 2 Hz a pixel');
same(L.fmtKhzFine(14200250), '14,200.25', 'what is tuned reads to 10 Hz');
same(L.fmtKhzFine(7199996), '7,200.00', 'and rounds across a kilohertz');

// Taps.
sig = L.findSignals(holdOf(1000, 64, [[250, 263, 30]]), 14150000, 14350000, 0);
same(L.tapTune(14201300, sig), { hz: 14200000, mode: 'usb' }, 'a tap on a signal tunes that signal');
same(L.tapTune(14199800, sig), { hz: 14200000, mode: 'usb' }, 'so does a tap a little off it');
same(L.tapTune(14301500, sig), { hz: 14300000, mode: 'usb' }, 'a tap on nothing is taken as the middle of a voice');
same(L.tapTune(7201500, []), { hz: 7203000, mode: 'lsb' }, 'below 10 MHz that voice is the lower sideband');
same(L.tapTune(14030120, []), { hz: 14030120, mode: 'cw' }, 'a tap in the CW stretch is CW, where tapped');
same(L.tuneSteps('cw'), [20, 200], 'CW tunes in small steps');

// ---- Colours.
const pal = L.palette();
check(pal.length === 1024 && pal[3] === 255, 'a colour for each byte, opaque');
let rising = true;
for (let i = 1; i < 256; i++) {
  const lum = (k) => 0.2126 * pal[k * 4] + 0.7152 * pal[k * 4 + 1] + 0.0722 * pal[k * 4 + 2];
  if (lum(i) < lum(i - 1) - 0.01) rising = false;
}
check(rising, 'the palette only gets lighter');
const col = L.colourRow(new Uint8Array([0, 64, 64 + 36 * 2, 255, 40]), 64, new Uint8Array(5));
check(col[0] === 0 && col[1] > 0 && col[1] < 40 && col[2] === 255 && col[3] === 255 && col[4] === 0,
      'no reading is black, the floor is dim, 36 dB over is full: ' + Array.from(col));

// ---- Audio. mu-law, as the firmware encodes it: check the table against the reference decode of G.711.
check(L.ULAW[0xFF] === 0 && L.ULAW[0x7F] === 0, 'both zeros are zero');
check(Math.abs(L.ULAW[0x80] - 32124 / 32768) < 1e-6 && Math.abs(L.ULAW[0x00] + 32124 / 32768) < 1e-6, 'full scale, both signs');
check(L.ULAW[0xF0] > 0 && L.ULAW[0x70] < 0 && L.ULAW[0xEF] > L.ULAW[0xF0], 'the table rises with the code');
function ulawOf(x) {  // G.711 mu-law of a sample in -1..1
  let s = Math.round(x * 32767), sign = 0;
  if (s < 0) { s = -s; sign = 0x80; }
  s = Math.min(s, 32635) + 0x84;
  let exp = 7;
  for (let mask = 0x4000; (s & mask) === 0 && exp > 0; mask >>= 1) exp--;
  return ~(sign | (exp << 4) | ((s >> (exp + 3)) & 0x0F)) & 0xFF;
}
let worst = 0;
for (let x = -0.99; x < 0.99; x += 0.013) worst = Math.max(worst, Math.abs(L.ULAW[ulawOf(x)] - x) / Math.max(Math.abs(x), 0.02));
check(worst < 0.07, 'decoding an encoded sample gives it back to within mu-law\'s step: ' + worst.toFixed(3));

function tone(hz, n, amp, from) {
  const out = new Uint8Array(n);
  for (let i = 0; i < n; i++) out[i] = ulawOf(amp * Math.sin(2 * Math.PI * hz * (i + (from || 0)) / L.AUDIO_RATE));
  return out;
}
// The strength of a tone near `hz` in x (sampled at rate), as an amplitude: the strongest within 1.5%, since
// the player trims its rate by up to a percent, which moves a tone with it.
function strength(x, rate, hz, from, to) {
  let best = 0;
  for (let f = hz * 0.985; f <= hz * 1.015; f += 2) {
    let re = 0, im = 0;
    for (let i = from; i < to; i++) {
      const w = 0.5 - 0.5 * Math.cos(2 * Math.PI * (i - from) / (to - from));
      re += x[i] * w * Math.cos(2 * Math.PI * f * i / rate);
      im += x[i] * w * Math.sin(2 * Math.PI * f * i / rate);
    }
    best = Math.max(best, 4 * Math.hypot(re, im) / (to - from));
  }
  return best;
}
// Plays `seconds` of a tone, pushed in bursts of `burst` samples as polls deliver them and pulled in blocks
// of 2,048 as a browser asks; returns the samples out.
function play(p, hz, seconds, burst, outRate) {
  const out = [], block = new Float32Array(2048);
  let pushed = 0, owed = 0;
  const total = seconds * L.AUDIO_RATE;
  while (pushed < total || out.length < seconds * outRate) {
    if (pushed < total) {
      L.playerPush(p, tone(hz, burst, 0.5, pushed), 0);
      pushed += burst;
      owed += burst * outRate / L.AUDIO_RATE;
    } else {
      owed += 2048;
    }
    while (owed >= 2048) {
      L.playerPull(p, block);
      for (let i = 0; i < 2048; i++) out.push(block[i]);
      owed -= 2048;
    }
  }
  return out;
}
[48000, 44100].forEach((rate) => {
  const p = L.newPlayer(rate);
  const out = play(p, 1000, 4, 1200, rate);
  const a = strength(out, rate, 1000, 2 * rate, 2.1 * rate);
  check(Math.abs(a - 0.5) < 0.03, rate + ' Hz: a 1 kHz tone comes out at its level (' + a.toFixed(3) + ')');
  // The images of 6 kHz sampling (5 and 7 kHz) and the trim's wobble are far below it.
  const image = Math.max(strength(out, rate, 5000, 2 * rate, 2.1 * rate), strength(out, rate, 7000, 2 * rate, 2.1 * rate));
  check(image < 0.5 * 0.003, rate + ' Hz: the images of 6 kHz are 50 dB down (' + (20 * Math.log10(image / 0.5)).toFixed(0) + ' dB)');
  check(p.underruns === 0 && p.skipped === 0, rate + ' Hz: steady bursts neither run dry nor skip');
  check(out.slice(0, 1000).every((x) => x === 0), rate + ' Hz: silence while the queue fills');
  const q = L.playerQueuedMs(p);
  check(q >= 0 && q < 900, rate + ' Hz: the queue stays near its target (' + q + ' ms)');
});
// A high tone near the top of the passband survives the interpolator.
{
  const p = L.newPlayer(48000);
  const out = play(p, 2700, 3, 1200, 48000);
  const a = strength(out, 48000, 2700, 96000, 100800);
  check(a > 0.5 * 0.8, 'a 2.7 kHz tone is not rolled off (' + a.toFixed(3) + ')');
}
// A browser whose clock runs half a percent fast drains the queue, and the trim holds it.
{
  const p = L.newPlayer(48000), block = new Float32Array(480);
  let lowest = 1e9;
  for (let ms = 0; ms < 60000; ms += 10) {
    if (ms % 200 === 0) L.playerPush(p, tone(800, 1200, 0.3, ms * 6), 0);
    if (ms % 2000 === 0 && ms > 0) L.playerPull(p, new Float32Array(2));  // a little more than its share
    L.playerPull(p, block);
    if (ms > 5000) lowest = Math.min(lowest, p.count);
  }
  check(p.underruns === 0 && lowest > 300, 'a fast clock is followed, not run dry (lowest ' + lowest + ' samples, ' + p.underruns + ' underruns)');
}
// Running dry: silence, then playing again once the queue has filled.
{
  const p = L.newPlayer(48000), block = new Float32Array(4800);
  L.playerPush(p, tone(800, 3000, 0.3), 0);
  for (let i = 0; i < 6; i++) L.playerPull(p, block);
  check(p.underruns === 1 && !p.playing, 'the queue ran dry');
  L.playerPush(p, tone(800, 600, 0.3), 0);
  L.playerPull(p, block);
  check(block.every((x) => x === 0), 'a little audio is not played until there is enough of it');
  L.playerPush(p, tone(800, 3000, 0.3), 0);
  L.playerPull(p, block);
  check(block.some((x) => x !== 0), 'then it plays');
}
// A poll that takes 1.5 s, as weak WiFi gives now and then: heard once, and after it the queue is deep enough
// that the next is not. Then, with none for some minutes, the target comes back down.
{
  const p = L.newPlayer(48000), block = new Float32Array(480);
  let at = 0, owed = 0, zeros = 0;
  const run = (ms, stallAt) => {
    zeros = 0;
    for (let t = 0; t < ms; t += 10) {
      owed += 60;
      const stalled = stallAt !== undefined && t >= stallAt && t < stallAt + 1500;
      if (t % 100 === 0 && !stalled) { L.playerPush(p, tone(800, owed, 0.3, at), 0); at += owed; owed = 0; }
      L.playerPull(p, block);
      if (t > 1000 && block.every((x) => x === 0)) zeros++;
    }
  };
  run(10000, 5000);
  check(p.underruns === 1 && p.skipped === 0, 'a 1.5 s pause runs the queue dry once, and nothing is thrown away (' + p.underruns + ', ' + p.skipped + ')');
  check(zeros >= 95 && zeros <= 125, 'the silence is the pause less what was queued (' + zeros * 10 + ' ms)');
  check(p.target > 1.6 * L.AUDIO_RATE && p.target <= 2.0 * L.AUDIO_RATE, 'the target grew to cover it (' + p.target + ' samples)');
  run(10000, 5000);
  check(p.underruns === 1 && zeros === 0, 'the next pause like it is not heard');
  run(600000);
  check(p.target < 0.6 * L.AUDIO_RATE && p.underruns === 1 && p.skipped === 0, 'ten quiet minutes later the target is back near its base (' + Math.round(p.target) + ')');
  check(L.playerQueuedMs(p) < 900, 'and the queue with it (' + L.playerQueuedMs(p) + ' ms)');
}
// A retune's silence is not a pause in the polls: the target stays.
{
  const p = L.newPlayer(48000), block = new Float32Array(4800);
  L.playerPush(p, tone(800, 3000, 0.3), 0);
  L.playerPull(p, block);
  L.playerFlush(p);
  for (let i = 0; i < 20; i++) L.playerPull(p, block);
  L.playerPush(p, tone(800, 3000, 0.3), 0);
  L.playerPull(p, block);
  check(p.target === p.base && p.playing, 'a flush and two seconds of nothing leave the target alone');
}
// A stall that then catches up: the backlog is cut to the target.
{
  const p = L.newPlayer(48000);
  L.playerPush(p, tone(800, 12000, 0.3), 0);
  check(p.skipped === 1 && L.playerQueuedMs(p) < 600, 'two seconds at once is cut back (' + L.playerQueuedMs(p) + ' ms)');
  L.playerPush(p, tone(800, 100, 0.3), 30);
  check(p.count === p.target + 130, 'a short gap is filled, so what follows is on time');
  L.playerPush(p, tone(800, 100, 0.3), -1);
  check(p.count === 100 && !p.playing, 'a restart empties the queue');
  L.playerFlush(p);
  check(p.count === 0, 'and so does a retune');
}
// CW: the filter passes the pitch and takes down a signal 600 Hz away.
{
  const on = L.newPlayer(48000), off = L.newPlayer(48000);
  L.playerMode(on, true);
  L.playerMode(off, true);
  // Both tones at once would be levelled together; apart, compare each against the same tone unfiltered,
  // with the levelling's gain divided out.
  const a = play(on, L.CW_PITCH, 3, 1200, 48000), b = play(off, L.CW_PITCH + 600, 3, 1200, 48000);
  const pass = strength(a, 48000, L.CW_PITCH, 120000, 129600) / on.gain;
  const stop = strength(b, 48000, L.CW_PITCH + 600, 120000, 129600) / off.gain;
  check(pass > 0.5 * 0.85 && pass < 0.5 * 1.1, 'CW: the pitch passes at its level (' + pass.toFixed(3) + ')');
  check(stop < pass * 0.06, 'CW: 600 Hz off is 24 dB down (' + (20 * Math.log10(stop / pass)).toFixed(0) + ' dB)');
  const loud = strength(a, 48000, L.CW_PITCH, 120000, 129600);
  check(loud > 0.3 && loud < 0.75, 'CW: levelled to a steady loudness (' + loud.toFixed(2) + ')');
}

// AM: the status names the side, the audio after it is at 12 kHz, and the player follows.
{
  const amStatus = status(9, 500, 5900000, 6100000, 2);
  amStatus[19] = 2;
  const r = L.newReader();
  let g = L.readReply(r, reply(100, 0, [audio(0, fill(10, 0xFF)), amStatus, audio(10, fill(20, 0xFF))]));
  check(g.status.side === 'am' && g.status.audioRate === 12000 && !g.status.locked, 'a status of AM');
  amStatus[26] = 6;
  check(L.readReply(L.newReader(), reply(100, 0, [amStatus])).status.locked, 'and of AM locked to its carrier');
  check(L.readReply(L.newReader(), reply(100, 0, [amStatus])).status.alone === '', 'heard by both sidebands');
  amStatus[26] = 6 | 8;
  check(L.readReply(L.newReader(), reply(100, 0, [amStatus])).status.alone === 'upper', 'or by the upper alone');
  amStatus[26] = 6 | 16;
  check(L.readReply(L.newReader(), reply(100, 0, [amStatus])).status.alone === 'lower', 'or the lower');
  same(g.audio.map((x) => x.rate), [6000, 12000], 'audio before it is at a sideband\'s rate and audio after it at AM\'s');
  const p = L.newPlayer(48000), out = [], block = new Float32Array(2048);
  L.playerPush(p, tone(800, 3000, 0.5), 0);
  const tone12 = (hz, n, from) => { const o = new Uint8Array(n); for (let i = 0; i < n; i++) o[i] = ulawOf(0.5 * Math.sin(2 * Math.PI * hz * (i + from) / 12000)); return o; };
  for (let pushed = 0; pushed < 36000; pushed += 2400) {
    L.playerPush(p, tone12(4000, 2400, pushed), 0, 12000);
    for (let k = 0; k < 9600 / 2048 + (pushed % 4800 ? 1 : 0); k++) { L.playerPull(p, block); for (let i = 0; i < 2048; i++) out.push(block[i]); }
  }
  check(p.rate === 12000 && Math.abs(L.playerQueuedMs(p) - 450) < 400, 'the player takes the new rate, its queue as long in time (' + L.playerQueuedMs(p) + ' ms)');
  const a4 = strength(out, 48000, 4000, 96000, 100800);
  const want4 = 0.5 * vm.runInContext('ListenClean', ctx).deemphasisCurve(4000);
  check(Math.abs(a4 - want4) < 0.03, 'and a 4 kHz tone, past what a sideband carries, comes out as AM\'s de-emphasis leaves it (' + a4.toFixed(3) + ', want ' + want4.toFixed(3) + ')');
  check(strength(out, 48000, 800, 96000, 100800) < 0.005, 'with nothing left of what was queued at the old rate');
}

// The tape: the last seconds heard, as a WAV file.
{
  const t = L.newTape(2);
  check(L.tapeSeconds(t) === 0 && L.tapeWav(t).length === 44, 'an empty tape is a header alone');
  L.tapePush(t, tone(800, 6000, 0.3), 0);
  check(L.tapeSeconds(t) === 1, 'a second pushed is a second kept');
  L.tapePush(t, tone(800, 600, 0.3), 300);
  check(t.count === 6900, 'a short gap is kept as silence, so the file keeps time');
  const mark = new Uint8Array(9000).fill(0x80);     // full scale negative
  L.tapePush(t, mark, 0);
  check(t.count === 12000 && L.tapeSeconds(t) === 2, 'it holds no more than its length');
  const w = L.tapeWav(t), v = new DataView(w.buffer);
  const text = (at) => String.fromCharCode(w[at], w[at + 1], w[at + 2], w[at + 3]);
  check(text(0) === 'RIFF' && text(8) === 'WAVE' && text(12) === 'fmt ' && text(36) === 'data', 'the file is a WAV');
  check(v.getUint32(4, true) === w.length - 8 && v.getUint32(40, true) === 24000 && w.length === 24044, 'its lengths are right');
  check(v.getUint16(20, true) === 1 && v.getUint16(22, true) === 1 && v.getUint32(24, true) === 6000 &&
    v.getUint32(28, true) === 12000 && v.getUint16(32, true) === 2 && v.getUint16(34, true) === 16, '16-bit mono at 6 kHz');
  check(v.getInt16(44 + 2 * 11999, true) === Math.round(L.ULAW[0x80] * 32768) && v.getInt16(44 + 2 * 2999, true) !== v.getInt16(44 + 2 * 11999, true),
    'the newest sample is last and the oldest kept is the tone');
  L.tapePush(t, tone(800, 10, 0.3), -1);
  check(t.count === 10, 'a long gap starts it again');
  L.tapeClear(t);
  check(t.count === 0, 'and a retune empties it');
  check(L.tapeName(14285000, 'usb', Date.UTC(2026, 11, 23, 3, 15, 7)) === 'listen-14285.0kHz-usb-20261223-031507Z.wav', 'the file is named for where, how and when');
  // AM's audio is at 12 kHz: the tape starts over at the new rate and its file says so.
  L.tapePush(t, tone(800, 600, 0.3), 0);
  L.tapePush(t, tone(800, 12000, 0.3), 0, L.AM_RATE);
  check(t.count === 12000 && L.tapeSeconds(t) === 1, 'audio at another rate starts the tape over');
  L.tapePush(t, tone(800, 24000, 0.3), 0, L.AM_RATE);
  check(L.tapeSeconds(t) === 2 && new DataView(L.tapeWav(t).buffer).getUint32(24, true) === 12000, 'it holds its length at 12 kHz, and the file is at 12 kHz');
  check(L.tapeName(7030400, 'cw', Date.UTC(2026, 0, 2, 13, 4, 5)) === 'listen-7030.4kHz-cw-20260102-130405Z.wav', 'to a tenth of a kHz');
}

// A short gap is carried across: the sound before it fades out, and what follows fades in, with no step.
{
  const p = L.newPlayer(48000), at = (i) => p.q[(p.head + i) % p.cap];
  L.playerPush(p, tone(800, 3000, 0.3), 0);
  const before = p.count, lastReal = at(before - 1);
  L.playerPush(p, tone(800, 600, 0.3), 400);
  check(p.count === before + 1000, 'the gap is as long as what was lost');
  check(at(before) === lastReal && Math.abs(at(before + 1) - at(before - 2)) < 0.01, 'the fill starts where the sound left off, going back the way it came');
  let step = 0, loud = 0, tail = 0;
  for (let i = before - 50; i < before + 999; i++) step = Math.max(step, Math.abs(at(i + 1) - at(i)));
  for (let i = 0; i < 100; i++) loud = Math.max(loud, Math.abs(at(before + i)));
  for (let i = 300; i < 400; i++) tail = Math.max(tail, Math.abs(at(before + i)));
  // 800 Hz at 0.3 moves 0.3 * 2 * pi * 800 / 6000 = 0.25 a sample at its steepest: no step is more than the wave's own.
  check(step < 0.27, 'no step anywhere across it (' + step.toFixed(3) + ')');
  check(loud > 0.15 && tail === 0, 'it fades from the sound to silence in 50 ms');
  check(Math.abs(at(before + 400)) < 0.01 && Math.abs(at(before + 401)) < 0.03, 'and what follows fades in');
  let full = 0;
  for (let i = 440; i < 600; i++) full = Math.max(full, Math.abs(at(before + i)));
  check(full > 0.27, 'to its whole level within 5 ms (' + full.toFixed(2) + ')');
  const q = L.newPlayer(48000);
  L.playerPush(q, tone(800, 10, 0.3), 200);
  check(q.count === 210, 'a gap with nothing before it is silence');
}

// Reads given up: at once for a lost packet, slower while the station is out of reach.
{
  check([0, 1, 2, 3, 9].map(L.giveUpAfter).join() === '800,1600,3200,3200,3200', 'a read is given up after 0.8 s, then 1.6, then 3.2 at most');
  let t = 0, n = 0;
  while (t < 12000) t += L.giveUpAfter(n++);
  check(n === 5, 'twelve seconds out of reach is five reads given up, not fifteen (' + n + ')');
}

// Kept frequencies: the star keeps and lets go, the browser's copy is checked, and the chips are in order.
{
  let k = [];
  k = L.keptToggle(k, { hz: 14285000, mode: 'usb' });
  k = L.keptToggle(k, { hz: 5000000, mode: 'usb' });
  k = L.keptToggle(k, { hz: 7030000, mode: 'cw' });
  check(k.length === 3 && L.keptFind(k, 14285060) === 0 && L.keptFind(k, 14285200) === -1, 'kept, and found within 100 Hz');
  check(L.keptShown(k).map((x) => x.name).join('|') === '5,000.0 USB|7,030.0 CW|14,285.0 USB', 'shown in order of frequency');
  k = L.keptToggle(k, { hz: 14284950, mode: 'usb' });
  check(k.length === 2 && L.keptFind(k, 14285000) === -1, 'the star again lets it go, tuned a little off or not');
  check(JSON.stringify(L.keptParse(JSON.stringify(k))) === JSON.stringify(k), 'what the browser kept reads back');
  check(L.keptParse('not json').length === 0 && L.keptParse('{"hz":1}').length === 0 && L.keptParse(null).length === 0, 'nonsense reads as none');
  check(L.keptParse('[{"hz":7100000,"mode":"fm"},{"hz":50,"mode":"usb"},{"hz":7100000.5,"mode":"usb"},null,{"hz":7100000,"mode":"lsb","x":1}]').length === 1,
    'and an entry that is no frequency or mode is dropped');
  let many = [];
  for (let i = 0; i < L.KEPT_MOST + 3; i++) many = L.keptToggle(many, { hz: 7000000 + i * 1000, mode: 'lsb' });
  check(many.length === L.KEPT_MOST && many[0].hz === 7003000, 'past the most kept, the oldest goes');
}

// ---- Noise reduction and de-emphasis (listen_clean.js) in the player and in the saved file
{
  const rate = 12000, seconds = 6;
  let seed = 5;
  const rnd = () => { seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0; return seed / 4294967296 - 0.5; };
  const hiss = new Uint8Array(seconds * rate);
  for (let i = 0; i < hiss.length; i++) hiss[i] = ulawOf(0.2 * rnd());
  const heard = (nr) => {
    const p = L.newPlayer(48000, { nr }), out = [], block = new Float32Array(2048);
    for (let at = 0; at < hiss.length; at += 2400) {
      L.playerPush(p, hiss.subarray(at, at + 2400), 0, rate);
      for (let k = 0; k < 5; k++) { L.playerPull(p, block); for (let i = 0; i < 2048; i++) out.push(block[i]); }
    }
    let s = 0;
    for (let i = out.length - 48000; i < out.length; i++) s += out[i] * out[i];
    return { p, db: 10 * Math.log10(s / 48000) };
  };
  const off = heard(false), on = heard(true);
  check(off.db - on.db > 8, 'hiss through the player with noise reduction on is ' + (off.db - on.db).toFixed(1) + ' dB quieter than with it off');
  L.playerNr(on.p, false);
  check(!on.p.nr && !on.p.clean.dn && on.p.clean.de, 'turned off, the player cleans no more, and AM keeps its de-emphasis');
  L.playerNr(on.p, true);
  L.playerFlush(on.p);
  check(on.p.nr && on.p.clean.dn && on.p.clean.dn.frames === 0, 'a retune keeps the choice and forgets the noise it had learnt');
  const sideband = L.newPlayer(48000, { nr: true });
  check(sideband.clean.dn && !sideband.clean.de && sideband.clean.dn.n === 128, 'a sideband has noise reduction too, and no de-emphasis');

  const t = L.newTape();
  L.tapePush(t, hiss.subarray(0, 4 * rate), 0, rate);
  const level = (wav) => { let s = 0; const n = (wav.length - 44) / 2, v = new DataView(wav.buffer); for (let i = n - rate; i < n; i++) { const x = v.getInt16(44 + 2 * i, true) / 32768; s += x * x; } return 10 * Math.log10(s / rate); };
  const plain = level(L.tapeWav(t)), cleaned = level(L.tapeWav(t, { nr: true }));
  check(plain - cleaned > 8, 'the saved file is as it is heard: ' + (plain - cleaned).toFixed(1) + ' dB less hiss with noise reduction on');
  const t4 = L.newTape(), tone4 = new Uint8Array(rate);
  for (let i = 0; i < rate; i++) tone4[i] = ulawOf(0.5 * Math.sin(2 * Math.PI * 4000 * i / rate));
  L.tapePush(t4, tone4, 0, rate);
  const want = 20 * Math.log10(0.5 / Math.SQRT2 * vm.runInContext('ListenClean', ctx).deemphasisCurve(4000));
  check(Math.abs(level(L.tapeWav(t4)) - want) < 0.5, 'and an AM file has AM\'s de-emphasis: 4 kHz at ' + level(L.tapeWav(t4)).toFixed(1) + ' dB, want ' + want.toFixed(1));
}

if (failed) process.exit(1);
// ---- The signal meter
{
  const near = (got, want, by, msg) => check(Math.abs(got - want) <= by, msg + ' (got ' + got + ', want ' + want + ')');
  same(L.FFT_SIZE, define(dsp, 'LISTEN_FFT_SIZE'), 'the transform a row is made from is listen_dsp.h\'s');
  // A row of a 48 kHz stream seen 6 kHz across: one transform bin a byte (48000 / 8192 = 6000 / 1024). Noise
  // at -100 dBFS a bin, and a signal's bytes over it.
  const flat = (db) => new Uint8Array(1024).fill(Math.round((db + 135) * 2));
  const quiet = flat(-100);
  const p = L.bandPowerDb(quiet, 7000000, 7006000, 7001000, 7003700, 48000, -135);
  // 2,700 Hz of bins each reading -100: 460.8 bins, less the window's 1.5: -100 + 10 log10(460.8 / 1.5).
  near(p.db, -100 + 10 * Math.log10(2700 / (48000 / 8192) / 1.5), 0.05, 'a stretch\'s power is its bins summed, less what the window spreads');
  same(p.top, false, 'and no byte was full');
  const wide = L.bandPowerDb(quiet, 7000000, 7006000, 7000300, 7005700, 48000, -135);
  near(wide.db - p.db, 10 * Math.log10(2), 0.05, 'twice the width of noise is 3 dB more');
  const tone = flat(-100);
  tone[400] = Math.round((-40 + 135) * 2);
  near(L.bandPowerDb(tone, 7000000, 7006000, 7001000, 7003700, 48000, -135).db, -40 - 10 * Math.log10(1.5), 0.05, 'a strong bin is the stretch\'s power');
  same(L.bandPowerDb(quiet, 7000000, 7006000, 6990000, 6999000, 48000, -135), null, 'a stretch the row holds none of has no reading');
  near(L.bandPowerDb(quiet, 7000000, 7006000, 6999000, 7002700, 48000, -135).db, p.db, 0.05, 'one partly in view is read from what is in view');
  same(L.bandPowerDb(new Uint8Array(1024), 7000000, 7006000, 7001000, 7003700, 48000, -135), null, 'nor one the stream holds nothing in');
  const full = flat(-100);
  full[400] = 255;
  same(L.bandPowerDb(full, 7000000, 7006000, 7001000, 7003700, 48000, -135).top, true, 'a full byte is said');
  // Eight bins a byte: the sum is corrected to between a tone's and noise's (rowSumGain()).
  near(10 * Math.log10(L.rowSumGain(1)), -1.76, 0.01, 'one bin a byte: the window\'s 1.5');
  near(10 * Math.log10(L.rowSumGain(8)), 1.66, 0.01, 'eight: between a tone, right as summed, and noise, 2.9 dB under');
  near(10 * Math.log10(L.rowSumGain(0.5)), -1.76 - 3.01, 0.01, 'half a bin a byte: each bin is there twice');

  same(L.meterDbm(-89, 0, '6'), -73, 'an HL2 with no gain reads S9 at -89 dBFS');
  same(L.meterDbm(-60, 20, '7'), null, 'a radio whose full scale is not known has no meter');
  near(L.meterDbm(-60, 20, '6') - L.meterDbm(-60, 8, '6'), -12, 1e-9, 'the radio\'s gain comes off the reading');

  same(L.sMeter(-73).text, 'S9', 'S9 is -73 dBm');
  same(L.sMeter(-79).text, 'S8', 'an S unit is 6 dB');
  same(L.sMeter(-121).text, 'S1', 'S1 is -121 dBm');
  same(L.sMeter(-140).text, 'S0', 'and nothing reads under S0');
  same(L.sMeter(-53).text, 'S9+20', 'over S9, in decibels');
  same(L.sMeter(-75.9).text, 'S9', 'a reading is the nearest S unit');
  near(L.sMeter(-73).at, 0.6, 1e-9, 'S9 is six tenths along the scale');
  near(L.sMeter(-13).at, 1, 1e-9, 'S9+60 its end');
  near(L.sMeter(0).at, 1, 1e-9, 'which nothing passes');
  near(L.sMeter(-130).at, 0, 1e-9, 'nor its start');

  let m = L.meterStep(null, -90, 200);
  same(m.dbm, -90, 'the needle starts on the signal');
  m = L.meterStep(m, -70, 200);
  same(m.dbm, -70, 'goes up with it at once');
  m = L.meterStep(m, -100, 500);
  near(m.dbm, -76, 1e-9, 'and comes down 12 dB a second');
  m = L.meterStep(m, -77, 1000);
  same(m.dbm, -77, 'to the signal and no further');
}

console.log('listen_core: all passed');
