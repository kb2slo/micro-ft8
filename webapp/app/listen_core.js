// Listen's logic, without the page (docs/architecture/listen.md): which stretch of a band to ask the station
// for, what its stream's bytes mean, where the signals in a waterfall are and how each would be tuned, and the
// audio's way from 6 kHz mu-law bytes to the samples a browser plays. listen.html draws and plays what this
// returns; webapp/tests/test_listen_core.js runs this file under node.
//
// Needs bands.js first (BANDS, BAND_EDGES_KHZ) and listen_clean.js (ListenClean). Plain global, like
// swr_core.js: no module system.
var ListenCore = (function () {
  'use strict';

  // ---- The stream's shape: components/porta_proto (the Listen section) and components/listen_dsp, whose
  // headers the test reads, failing if these drift from them.
  var AUDIO_RATE = 6000, AM_RATE = 12000;   // a sideband's audio, and AM's
  var SIDES = ['usb', 'lsb', 'am'];          // porta_listen_side_t, in its order
  var RATES = [48000, 96000, 192000, 384000];
  var KIND_STATUS = 1, KIND_ROW = 2, KIND_AUDIO = 3;
  var STATUS_LEN = 29, ROW_HEADER = 6, AUDIO_HEADER = 5;
  var FLAG_OVERLOAD = 1, FLAG_AUDIO = 2, FLAG_LOCKED = 4, FLAG_UPPER = 8, FLAG_LOWER = 16;
  var REPLY_HEADER = 9, REPLY_LOST = 1, REPLY_ROWS_LOST = 2;
  var STEPS_PER_DB = 2;
  // The audio is one sideband's 150 to 2,850 Hz (iq_frontend.h's channel at 6 kHz).
  var AUDIO_LOW = 150, AUDIO_HIGH = 2850;
  // AM's is wider, the upper sideband's 100 to 4,500 Hz (listen_dsp.h's wide channel).
  var AM_LOW = 100, AM_HIGH = 4500;

  // The part of a stream's width that is flat: its last few percent at each edge fall away into the
  // decimating filter (bench, 2026-12-22: 5 dB down in the last 1% of a 384 kHz stream).
  var USABLE = 0.92;
  var MIN_SPAN_HZ = 6000;

  // CW is heard as a tone of this pitch: the carrier asked for sits that far below the signal.
  var CW_PITCH = 600;
  var CW_WIDTH = 300;

  // ---- Where to listen ------------------------------------------------------------------------------------------
  //
  // A band's stretches, in kHz: where phone is, and the rest, which is CW and data. The edges are the US
  // band plan's (ARRL), a guide to where to look and to which mode a tap means, never a limit on what is
  // heard: the view pans anywhere. Phone is the lower sideband below 10 MHz and the upper above, by
  // convention, but for 60 m, upper by rule.
  var PHONE_FROM = { 160: 1843, 80: 3600, 60: 5330, 40: 7125, 20: 14150, 17: 18110, 15: 21200, 12: 24930, 10: 28300 };

  // Who may transmit where, in the United States, in kHz: [lo, hi, who, note]. `who` is the lowest of today's
  // three licence classes with the stretch: 'E' Amateur Extra alone, 'G' General and up, 'T' Technician and up.
  // `note` is what the class letter leaves out: 'A', the stretches an Advanced licence also has (a class not
  // issued since 2000, so said second); 'Tcw', General's stretches where a Technician has CW alone; 'Tssb', 10 m's
  // phone stretch to 28.5, where a Technician has sideband voice and no other phone. A Technician has nothing else on
  // HF, which is why "all classes" is said nowhere. From 47 CFR 97.301 and 97.305 and the ARRL's chart of them
  // (listen.md, Where to listen); 60 m is 97.303(h)'s four channels and the 15 kHz between them given in 2026.
  // Something for a listener to read, never a check: Listen does not transmit, and the station's own transmit
  // rules know nothing of this table.
  var US_PLAN = {
    160: [[1800, 2000, 'G']],
    80: [[3500, 3525, 'E'], [3525, 3600, 'G', 'Tcw'], [3600, 3700, 'E'], [3700, 3800, 'E', 'A'], [3800, 4000, 'G']],
    60: [[5330, 5407, 'G']],
    40: [[7000, 7025, 'E'], [7025, 7125, 'G', 'Tcw'], [7125, 7175, 'E', 'A'], [7175, 7300, 'G']],
    30: [[10100, 10150, 'G']],
    20: [[14000, 14025, 'E'], [14025, 14150, 'G'], [14150, 14175, 'E'], [14175, 14225, 'E', 'A'], [14225, 14350, 'G']],
    17: [[18068, 18168, 'G']],
    15: [[21000, 21025, 'E'], [21025, 21200, 'G', 'Tcw'], [21200, 21225, 'E'], [21225, 21275, 'E', 'A'], [21275, 21450, 'G']],
    12: [[24890, 24990, 'G']],
    10: [[28000, 28300, 'T'], [28300, 28500, 'T', 'Tssb'], [28500, 29700, 'G']]
  };
  var PLAN_WHO = { E: 'Extra only', G: 'General and up', T: 'Technician and up' };
  var PLAN_NOTE = { A: 'Extra, and Advanced', Tcw: 'General and up, Technician on CW', Tssb: 'General and up, Technician on sideband' };

  // Where activity of a kind gathers, in kHz, by convention and not by rule: the beacons of the NCDXF/IARU chain,
  // slow-scan pictures, the low-power calling frequencies, WSPR's dials, and 60 m's four channels by their dials
  // (each 1.5 kHz under its centre). FT8's and FT4's dials are the station's own (bands.js). Names over the
  // waterfall, after the places and the activators.
  var HAM_SPOTS = [[5330.5, 'Ch 1'], [5346.5, 'Ch 2'], [5371.5, 'Ch 4'], [5403.5, 'Ch 5'], [5351.5, '15 kHz band'],
    [7030, 'QRP CW'], [7038.6, 'WSPR'], [7171, 'SSTV'], [7285, 'QRP SSB'],
    [10106, 'QRP CW'], [10138.7, 'WSPR'],
    [14060, 'QRP CW'], [14095.6, 'WSPR'], [14100, 'Beacons'], [14230, 'SSTV'], [14285, 'QRP SSB'],
    [18096, 'QRP CW'], [18104.6, 'WSPR'], [18110, 'Beacons'],
    [21060, 'QRP CW'], [21094.6, 'WSPR'], [21150, 'Beacons'], [21340, 'SSTV'], [21385, 'QRP SSB'],
    [24906, 'QRP CW'], [24924.6, 'WSPR'], [24930, 'Beacons'],
    [28060, 'QRP CW'], [28124.6, 'WSPR'], [28200, 'Beacons'], [28385, 'QRP SSB'], [28680, 'SSTV'],
    [3560, 'QRP CW'], [3568.6, 'WSPR'], [3845, 'SSTV'], [3985, 'QRP SSB'], [1836.6, 'WSPR'], [1810, 'QRP CW']];

  // What a frequency in a ham band is, for the line under the readout: { band, what, who, text }, or null outside
  // them. `text` is "20 m · Phone · US: General and up".
  function planAt(hz) {
    var khz = hz / 1000, n = bandOfHz(hz), rows = US_PLAN[n];
    if (!rows) return null;
    for (var i = 0; i < rows.length; i++) {
      // A stretch holds its low edge and not its high one, but the band's own top edge.
      if (khz >= rows[i][0] && (khz < rows[i][1] || (i === rows.length - 1 && khz <= rows[i][1]))) {
        var from = PHONE_FROM[n];
        var what = n === 60 ? 'Channels' : n === 160 ? 'CW, data & phone' : from !== undefined && khz >= from ? 'Phone' : 'CW & data';
        var who = rows[i][3] ? PLAN_NOTE[rows[i][3]] : PLAN_WHO[rows[i][2]];
        return { band: n, what: what, who: who, cls: rows[i][2], text: n + ' m \u00b7 ' + what + ' \u00b7 US: ' + who };
      }
    }
    return null;
  }
  // The licence stretches of the bands between viewLo and viewHi (Hz), for the waterfall's axis: { lo, hi, cls }
  // in Hz, cls 'E', 'G' or 'T'.
  function planIn(viewLo, viewHi) {
    var out = [];
    Object.keys(US_PLAN).forEach(function (n) {
      US_PLAN[n].forEach(function (r) {
        if (r[1] * 1000 > viewLo && r[0] * 1000 < viewHi) out.push({ lo: r[0] * 1000, hi: r[1] * 1000, cls: r[2] });
      });
    });
    return out;
  }

  // ---- Outside the ham bands ------------------------------------------------------------------------------------
  //
  // Bands whose stations sit on channels, in kHz: a channel is offset + a multiple of step, in Hz. There is no
  // AM detector: an AM station is heard as its upper sideband from its carrier, which is the same speech, and
  // exact since the dial is set on the channel.
  //   Broadcast: the US AM band, medium wave (10 kHz channels, as in the Americas; 9 kHz elsewhere is not
  //     known here), and the
  //     shortwave broadcast bands, 5 kHz. 41 m starts where 40 m ends in the Americas. A band here is as wide
  //     as its stations are, not as its allocation: broadcasters sit on both shoulders of most (5,850 under
  //     49 m, 7,490 over 41 m, 9,265 to 9,395 and 9,930 to 9,980 about 31 m), and a tap there is a station's
  //     carrier too. Edges from where EiBi's winter 2026 schedule still lists five or more broadcast
  //     frequencies in 50 kHz beside the band.
  //   CB, 11 m: forty channels 10 kHz apart from 26,965, AM on most and sideband, the lower by custom, on the
  //     top few. `ssb` says voices with no carrier are looked for too, as that sideband.
  var CHANNELLED = [
    { key: 'mw', group: 'bc', name: 'US AM broadcast', lo: 530, hi: 1700, step: 10000, offset: 0 },
    { key: 'bc90', group: 'bc', name: '90 m', lo: 3200, hi: 3400, step: 5000, offset: 0 },
    { key: 'bc60', group: 'bc', name: '60 m', lo: 4750, hi: 5150, step: 5000, offset: 0 },
    { key: 'bc49', group: 'bc', name: '49 m', lo: 5800, hi: 6300, step: 5000, offset: 0 },
    { key: 'bc41', group: 'bc', name: '41 m', lo: 7300, hi: 7600, step: 5000, offset: 0 },
    { key: 'bc31', group: 'bc', name: '31 m', lo: 9250, hi: 10000, step: 5000, offset: 0 },
    { key: 'bc25', group: 'bc', name: '25 m', lo: 11500, hi: 12200, step: 5000, offset: 0 },
    { key: 'bc22', group: 'bc', name: '22 m', lo: 13570, hi: 13870, step: 5000, offset: 0 },
    { key: 'bc19', group: 'bc', name: '19 m', lo: 15100, hi: 15830, step: 5000, offset: 0 },
    { key: 'bc16', group: 'bc', name: '16 m', lo: 17400, hi: 17900, step: 5000, offset: 0 },
    { key: 'bc13', group: 'bc', name: '13 m', lo: 21450, hi: 21850, step: 5000, offset: 0 },
    { key: 'bc11', group: 'bc', name: '11 m', lo: 25670, hi: 26100, step: 5000, offset: 0 },
    { key: 'cb', group: 'util', name: 'CB 11 m', section: 'CB', lo: 26960, hi: 27410, step: 10000, offset: 5000, ssb: 'lsb' }
  ];
  // CB's channels in kHz, by number: not quite in order, and with gaps where the radio-control channels are.
  var CB_KHZ = [26965, 26975, 26985, 27005, 27015, 27025, 27035, 27055, 27065, 27075, 27085, 27105, 27115, 27125, 27135,
                27155, 27165, 27175, 27185, 27205, 27215, 27225, 27255, 27235, 27245, 27265, 27275, 27285, 27295, 27305,
                27315, 27325, 27335, 27345, 27355, 27365, 27375, 27385, 27395, 27405];

  // Single frequencies worth a visit, in kHz, by kind: a tap goes there and plays. All upper sideband by rule or
  // by being AM, but the beacons and W1AW's practice, which are CW, and what is on 80 and 40 m, the lower. The
  // slow-scan frequencies are North America's (HAM_SPOTS has the same five). From published lists (listen.md, Where to
  // listen), as heard from North America; what is on any of them at a given hour is the ionosphere's to say.
  var P = function (name, khz, mode) { return { name: name, khz: khz, mode: mode || 'usb' }; };
  var PLACES = [
    { key: 'time', name: 'Time signals', places: [P('WWV 2.5', 2500, 'am'), P('CHU 3.33', 3330, 'am'), P('WWV 5', 5000, 'am'),
        P('CHU 7.85', 7850, 'am'), P('WWV 10', 10000, 'am'), P('CHU 14.67', 14670, 'am'), P('WWV 15', 15000, 'am'),
        P('WWV 20', 20000, 'am'), P('WWV 25', 25000, 'am')] },
    { key: 'air', name: 'Aviation', places: [P('New York weather 3,485', 3485), P('Shannon weather 5,505', 5505),
        P('Atlantic 5,598', 5598), P('Atlantic 5,616', 5616), P('Caribbean 6,577', 6577), P('New York weather 6,604', 6604),
        P('Atlantic 8,864', 8864), P('Atlantic 8,906', 8906), P('Caribbean 8,918', 8918), P('Shannon weather 8,957', 8957),
        P('New York weather 10,051', 10051), P('Caribbean 11,396', 11396), P('New York weather 13,270', 13270),
        P('Atlantic 13,306', 13306)] },
    { key: 'mil', name: 'Military', places: [P('The Buzzer 4,625', 4625), P('US Air Force 4,724', 4724), P('US Air Force 6,739', 6739),
        P('US Air Force 8,992', 8992), P('US Air Force 11,175', 11175), P('US Air Force 13,200', 13200),
        P('US Air Force 15,016', 15016)] },
    { key: 'sea', name: 'Marine', places: [P('Calling 4,125', 4125), P('Coast Guard weather 4,426', 4426), P('Calling 6,215', 6215),
        P('Coast Guard weather 6,501', 6501), P('Calling 8,291', 8291), P('Coast Guard weather 8,764', 8764),
        P('Calling 12,290', 12290), P('Coast Guard weather 13,089', 13089)] },
    { key: 'nets', name: 'Beacons & nets', places: [P('W1AW code 3,581.5', 3581.5, 'cw'), P('SSTV 3,845', 3845, 'lsb'),
        P('W1AW code 7,047.5', 7047.5, 'cw'), P('SSTV 7,171', 7171, 'lsb'),
        P('Hurricane net 7,268', 7268, 'lsb'), P('W1AW code 14,047.5', 14047.5, 'cw'), P('Beacons 14,100', 14100, 'cw'),
        P('SSTV 14,230', 14230), P('Maritime net 14,300', 14300), P('Hurricane net 14,325', 14325), P('Beacons 18,110', 18110, 'cw'),
        P('Beacons 21,150', 21150, 'cw'), P('SSTV 21,340', 21340), P('Beacons 24,930', 24930, 'cw'), P('Beacons 28,200', 28200, 'cw'),
        P('SSTV 28,680', 28680), P('10 m AM 29,000', 29000)] }
  ];
  var PLACE_HALF_KHZ = 12;  // a place's view: 24 kHz, the slowest stream, the finest waterfall

  // The groups of the first row of chips, and a group's bands. The ham bands are bands.js's; the page lists them.
  function groups() {
    return [{ key: 'ham', name: 'Ham' }, { key: 'bc', name: 'Broadcast' }, { key: 'util', name: 'Utility' }, { key: 'ota', name: 'Parks' }];
  }

  // ---- On the air now: POTA and SOTA activators ----------------------------------------------------------------
  //
  // The spots those programmes publish, as places: an activator's call, where, and how. Voice and CW on HF
  // only: FM is not heard here, and the data modes are Operate's. A spot is what somebody typed, so its
  // frequency is where to start looking, and its sideband is the band's custom.
  var SPOT_MAX_AGE_MS = 30 * 60000, SPOT_MOST = 40;
  var spots = [];  // the places of the 'ota' band: what setSpots() was last given

  function spotMode(text, hz) {
    var m = String(text || '').toUpperCase();
    if (m === 'CW') return 'cw';
    if (m !== 'SSB' && m !== 'USB' && m !== 'LSB' && m !== 'PHONE') return null;
    if (m === 'USB' || m === 'LSB') return m.toLowerCase();
    var n = bandOfHz(hz);
    return n && n !== 60 && hz < 10000000 ? 'lsb' : 'usb';
  }

  // A spot's time, which both programmes give in UTC and POTA without saying so.
  function spotTime(text) {
    var t = Date.parse(/Z$|[+-]\d\d:?\d\d$/.test(String(text)) ? text : text + 'Z');
    return isNaN(t) ? 0 : t;
  }

  // Kilometres between two { lat, lon }, on a sphere.
  function kmBetween(a, b) {
    var rad = Math.PI / 180, dLat = (b.lat - a.lat) * rad, dLon = (b.lon - a.lon) * rad;
    var h = Math.pow(Math.sin(dLat / 2), 2) + Math.cos(a.lat * rad) * Math.cos(b.lat * rad) * Math.pow(Math.sin(dLon / 2), 2);
    return 6371 * 2 * Math.atan2(Math.sqrt(h), Math.sqrt(1 - h));
  }

  // The two programmes' replies (arrays, or null for one that did not answer) as places, one for each activator
  // and frequency. With `home` ({ lat, lon }, the station) they are nearest first and say how far, in `unit`
  // ('km' or 'mi'), one with no position last; with none, newest first. Nearest is not the same as heard, on
  // HF least of all, but it puts the other side of the world at the far end of the row.
  function parseSpots(pota, sota, nowMs, home, unit) {
    var out = [], seen = {};
    var add = function (call, khz, modeText, ref, where, when, lat, lon) {
      var hz = Math.round(khz * 1000), mode = spotMode(modeText, hz), at = spotTime(when);
      call = String(call || '').toUpperCase();
      if (!call || !mode || !(hz >= 1800000 && hz <= 29700000) || !bandOfHz(hz)) return;
      if (at && nowMs - at > SPOT_MAX_AGE_MS) return;
      var shown = fmtKhz(hz).replace(/\.0$/, '');
      var region = /^[A-Z0-9]{1,3}-[A-Z0-9]{1,3}$/.test(String(where || '')) ? ' \u00b7 ' + where : '';
      var km = home && isFinite(lat) && isFinite(lon) && (lat || lon) ? kmBetween(home, { lat: lat, lon: lon }) : null;
      var far = km === null ? '' : ' \u00b7 ' + String(Math.round(unit === 'mi' ? km * 0.621371 : km)).replace(/\B(?=(\d{3})+(?!\d))/g, ',') + ' ' + (unit === 'mi' ? 'mi' : 'km');
      out.push({ name: call + ' ' + shown + ' ' + (mode === 'cw' ? 'CW' : 'SSB') + region + far, label: call, km: km, khz: hz / 1000, mode: mode,
                 ref: String(ref || ''), where: String(where || ''), at: at });
    };
    (pota || []).forEach(function (s) { add(s.activator, parseFloat(s.frequency), s.mode, s.reference, s.locationDesc, s.spotTime, parseFloat(s.latitude), parseFloat(s.longitude)); });
    (sota || []).forEach(function (s) {
      if (!s.summitCode || s.summitCode === 'DEPRECATED') return;
      add(s.activatorCallsign, parseFloat(s.frequency) * 1000, s.mode, s.summitCode, '', s.timeStamp, parseFloat(s.latitude), parseFloat(s.longitude));
    });
    out.sort(function (a, b) { return b.at - a.at; });
    // One for a call and frequency, the newest; then by distance, the sort keeping the newest first among equals.
    out = out.filter(function (x) {
      var key = x.label + ' ' + Math.round(x.khz);
      if (seen[key]) return false;
      seen[key] = true;
      return true;
    });
    if (home) out.sort(function (a, b) { return (a.km === null ? 1e9 : a.km) - (b.km === null ? 1e9 : b.km); });
    return out.slice(0, SPOT_MOST);
  }

  function setSpots(list) {
    spots = list || [];
  }

  // What to write over the waterfall between viewLo and viewHi (Hz): { hz, text }, the activators first, then
  // the places, then, close in, CB's channel numbers, then the ham bands' marks. The page drops what would overlap.
  function labelsIn(viewLo, viewHi) {
    var out = [], i, j;
    var add = function (hz, text) { if (hz >= viewLo && hz <= viewHi) out.push({ hz: hz, text: text }); };
    for (i = 0; i < spots.length; i++) add(Math.round(spots[i].khz * 1000), spots[i].label);
    for (i = 0; i < PLACES.length; i++) {
      for (j = 0; j < PLACES[i].places.length; j++) {
        var x = PLACES[i].places[j];
        add(Math.round(x.khz * 1000), x.name.replace(/ [\d,.]+$/, ''));
      }
    }
    if (viewHi - viewLo <= 150000) for (i = 0; i < CB_KHZ.length; i++) add(CB_KHZ[i] * 1000, 'Ch ' + (i + 1));
    // The ham bands' own marks last: FT8 and FT4 on the station's dials, then where else activity gathers. Not
    // where something is named already: an activator or a place on a calling frequency is the better name for it.
    var mark = function (hz, text) { if (!out.some(function (o) { return o.hz === hz; })) add(hz, text); };
    for (i = 0; i < BANDS.length; i++) {
      if (!US_PLAN[BANDS[i].n]) continue;
      mark(BANDS[i].ft8 * 1000, 'FT8');
      mark(BANDS[i].ft4 * 1000, 'FT4');
    }
    for (i = 0; i < HAM_SPOTS.length; i++) mark(Math.round(HAM_SPOTS[i][0] * 1000), HAM_SPOTS[i][1]);
    return out;
  }

  // A frequency as typed: kilohertz ("14,285", "7047.5"), or megahertz when under 100 ("7.2"). Hz, or 0 for
  // what is not one, or not on HF.
  function parseFreq(text) {
    var v = parseFloat(String(text).replace(/[,\s]/g, ''));
    if (!(v > 0)) return 0;
    var hz = Math.round((v < 100 ? v * 1000 : v) * 1000);
    return hz >= 100000 && hz <= 30000000 ? hz : 0;
  }

  // How long a read waits before it is given up and asked again: 0.8 s, and twice as long after each one given
  // up in a row, to 3.2 s. The first is a lost packet, which asking again gets round; several in a row are the
  // station out of reach, and every read given up then is one the sidekick holds, 6.6 KB of its heap, until it
  // cuts the reply at 2 s (listen.md, Measured).
  var GIVE_UP_MS = 800, GIVE_UP_MOST_MS = 3200;
  function giveUpAfter(misses) {
    return Math.min(GIVE_UP_MOST_MS, GIVE_UP_MS * Math.pow(2, Math.max(0, misses)));
  }

  // Kept frequencies: what the listener starred, held by the browser. A list of { hz, mode }, newest last;
  // past KEPT_MOST the oldest goes. Within KEPT_NEAR_HZ is the same one: a voice is tuned by ear.
  var KEPT_MOST = 24, KEPT_NEAR_HZ = 100;

  function keptParse(text) {
    var list;
    try { list = JSON.parse(text); } catch (e) { return []; }
    if (!Array.isArray(list)) return [];
    return list.filter(function (k) {
      return k && k.hz >= 100000 && k.hz <= 30000000 && k.hz === Math.round(k.hz) && (k.mode === 'usb' || k.mode === 'lsb' || k.mode === 'cw' || k.mode === 'am');
    }).map(function (k) { return { hz: k.hz, mode: k.mode }; }).slice(-KEPT_MOST);
  }

  function keptFind(list, hz) {
    for (var i = 0; i < list.length; i++) if (Math.abs(list[i].hz - hz) <= KEPT_NEAR_HZ) return i;
    return -1;
  }

  // The star: keeps what is tuned, or lets go of it when it is already kept.
  function keptToggle(list, tune) {
    var at = keptFind(list, tune.hz), out = list.slice();
    if (at >= 0) out.splice(at, 1);
    else out.push({ hz: tune.hz, mode: tune.mode });
    return out.slice(-KEPT_MOST);
  }

  // As the chips show them: in order of frequency, "14,285.0 USB".
  function keptShown(list) {
    return list.slice().sort(function (a, b) { return a.hz - b.hz; }).map(function (k) {
      return { hz: k.hz, mode: k.mode, name: fmtKhz(k.hz) + ' ' + k.mode.toUpperCase() };
    });
  }

  // The band a frequency is in, as the chips name it: a ham band's number, a channelled band's key, or null.
  function bandFor(hz) {
    var c = channelAt(hz), n = bandOfHz(hz);
    return c ? c.key : n >= 10 && sections(n).length ? n : null;
  }

  function groupBands(group) {
    var out = [], i;
    if (group === 'ota') return [{ key: 'ota', name: 'POTA & SOTA' }];
    for (i = 0; i < CHANNELLED.length; i++) if (CHANNELLED[i].group === group) out.push({ key: CHANNELLED[i].key, name: CHANNELLED[i].name });
    if (group === 'util') for (i = 0; i < PLACES.length; i++) out.push({ key: PLACES[i].key, name: PLACES[i].name });
    return out;
  }

  function channelledOf(key) {
    for (var i = 0; i < CHANNELLED.length; i++) if (CHANNELLED[i].key === key) return CHANNELLED[i];
    return null;
  }

  function placesOf(key) {
    for (var i = 0; i < PLACES.length; i++) if (PLACES[i].key === key) return PLACES[i];
    return null;
  }

  function groupOf(band) {
    var c = channelledOf(band);
    return c ? c.group : placesOf(band) ? 'util' : band === 'ota' ? 'ota' : 'ham';
  }

  // The channelled band hz is in, or null.
  function channelAt(hz) {
    for (var i = 0; i < CHANNELLED.length; i++) if (hz >= CHANNELLED[i].lo * 1000 && hz <= CHANNELLED[i].hi * 1000) return CHANNELLED[i];
    return null;
  }

  function snapChannel(c, hz) {
    return Math.round((hz - c.offset) / c.step) * c.step + c.offset;
  }

  // "Ch 19" for a CB channel's frequency, '' for any other.
  function channelName(hz) {
    var at = CB_KHZ.indexOf(hz / 1000);
    return at < 0 ? '' : 'Ch ' + (at + 1);
  }

  // Where a group or a kind of place opens: the low bands carry after dark and the high ones by day, so the
  // one nearest 6 MHz at night and 12 MHz by day. Night is 18 to 06 by the browser's clock, which is rough
  // and enough.
  function openAt(khzList, hour) {
    var want = hour >= 18 || hour < 6 ? 6000 : 12000, best = 0;
    for (var i = 1; i < khzList.length; i++) if (Math.abs(khzList[i] - want) < Math.abs(khzList[best] - want)) best = i;
    return best;
  }

  // The band a group opens on at this hour (the ham group's is the page's to say).
  function groupOpens(group, hour) {
    if (group === 'util') return 'time';
    if (group === 'ota') return 'ota';
    var list = groupBands(group), mids = [];
    for (var i = 0; i < list.length; i++) { var c = channelledOf(list[i].key); mids.push((c.lo + c.hi) / 2); }
    return list.length ? list[openAt(mids, hour)].key : null;
  }

  // The stretch a band opens on at this hour: of a kind of place, the place for the hour; else null, and the
  // page chooses phone.
  function sectionOpens(band, hour) {
    var p = placesOf(band);
    if (band === 'ota') return spots.length ? 'p0' : null;  // the first: the nearest, or the newest
    return p ? 'p' + openAt(p.places.map(function (x) { return x.khz; }), hour) : null;
  }

  // A band's edges in kHz, [lo, hi]: a ham band by its number, a channelled band by its key. A kind of place
  // has none.
  function edgesOf(band) {
    var c = channelledOf(band);
    return c ? [c.lo, c.hi] : BAND_EDGES_KHZ[band] || null;
  }

  // A channelled band's stretches. One, the band, where the widest stream holds it. A wider band (the US AM
  // band is three times that) is as few equal stretches as each fit a stream, each starting and ending on a
  // channel and sharing one with the next, so every channel is in a stretch that can be opened and none is
  // only at a stream's edge.
  function channelStretches(bc) {
    var name = bc.section || 'Broadcast', most = RATES[RATES.length - 1] * USABLE / 1000;
    var width = bc.hi - bc.lo, step = bc.step / 1000, n = Math.ceil(width / most), apart, out = [];
    if (n <= 1) return [{ key: 'am', name: name, lo: bc.lo, hi: bc.hi }];
    for (;; n++) {
      apart = Math.floor(width / n / step) * step;
      if (apart + step <= most && width - (n - 1) * apart <= most) break;
    }
    for (var i = 0; i < n; i++) {
      out.push({ key: 'am' + i, name: name, lo: bc.lo + i * apart, hi: i === n - 1 ? bc.hi : bc.lo + (i + 1) * apart + step });
    }
    return out;
  }

  function sections(n) {
    var bc = channelledOf(n), pl = n === 'ota' ? { places: spots } : placesOf(n);
    if (bc) return channelStretches(bc);
    if (pl) {
      // Each place is a stretch of its own, and says what to tune.
      return pl.places.map(function (x, i) {
        return { key: 'p' + i, name: x.name, lo: x.khz - PLACE_HALF_KHZ, hi: x.khz + PLACE_HALF_KHZ, tune: { hz: Math.round(x.khz * 1000), mode: x.mode } };
      });
    }
    var e = BAND_EDGES_KHZ[n];
    if (!e) return [];
    var from = PHONE_FROM[n], out = [];
    if (from === undefined) return [{ key: 'cw', name: 'CW & data', lo: e[0], hi: e[1] }];
    if (from > e[0]) out.push({ key: 'cw', name: 'CW & data', lo: e[0], hi: from });
    out.push({ key: 'phone', name: 'Phone', lo: from, hi: e[1] });
    return out;
  }

  function bandOfHz(hz) {
    var b = khzToBand(hz / 1000);
    return b ? b.n : 0;
  }

  // The mode a signal at hz is most likely in: 'usb', 'lsb', 'cw', or on a channelled band 'am'.
  function modeAt(hz) {
    if (channelAt(hz)) return 'am';
    var n = bandOfHz(hz), from = PHONE_FROM[n];
    if (n && (from === undefined || hz / 1000 < from)) return 'cw';
    // Phone is the lower sideband below 10 MHz on the ham bands but 60 m; everything else on HF, aircraft,
    // ships and the military, is the upper.
    return n && n !== 60 && hz < 10000000 ? 'lsb' : 'usb';
  }

  // The stream for a stretch lo..hi (Hz), on a station that streams no faster than maxRate: the slowest
  // rate whose flat part holds it, which gives the finest waterfall, or the fastest there is. The view starts
  // as the stretch, or as much of its low end as the stream holds.
  function planSection(loHz, hiHz, maxRate) {
    var rate = RATES[RATES.length - 1];
    for (var i = RATES.length - 1; i >= 0; i--) {
      if (RATES[i] <= maxRate && RATES[i] * USABLE >= hiHz - loHz) rate = RATES[i];
    }
    if (rate > maxRate) rate = maxRate;
    var span = Math.min(hiHz - loHz, Math.floor(rate * USABLE));
    return placeView({ rate: rate, center: 0, viewLo: loHz, viewHi: loHz + span });
  }

  // A view's stream: the receiver stays where it is while its flat part holds the view, and otherwise
  // moves to the view's middle, on a whole kilohertz. A view wider than the stream is cut to it.
  function placeView(v) {
    var flat = Math.floor(v.rate * USABLE);
    var lo = Math.round(v.viewLo), hi = Math.round(v.viewHi);
    if (hi - lo > flat) {
      var mid = (lo + hi) / 2;
      lo = Math.round(mid - flat / 2);
      hi = lo + flat;
    }
    if (hi - lo < MIN_SPAN_HZ) {
      var m = (lo + hi) / 2;
      lo = Math.round(m - MIN_SPAN_HZ / 2);
      hi = lo + MIN_SPAN_HZ;
    }
    if (lo < 0) { hi -= lo; lo = 0; }
    var center = v.center;
    if (!center || lo < center - flat / 2 || hi > center + flat / 2) {
      center = Math.round((lo + hi) / 2000) * 1000;
    }
    if (center < v.rate / 2) center = v.rate / 2;
    return { rate: v.rate, center: center, viewLo: lo, viewHi: hi };
  }

  // The view moved by a share of its width (dragging right shows lower frequencies: share < 0).
  function panView(v, share) {
    var d = Math.round((v.viewHi - v.viewLo) * share);
    return placeView({ rate: v.rate, center: v.center, viewLo: v.viewLo + d, viewHi: v.viewHi + d });
  }

  // The view made `factor` times as wide (under 1: closer), the frequency at `at` (a share of the width,
  // 0 to 1) staying where it is on the screen.
  function zoomView(v, factor, at) {
    var span = v.viewHi - v.viewLo, flat = Math.floor(v.rate * USABLE);
    var next = Math.max(MIN_SPAN_HZ, Math.min(flat, Math.round(span * factor)));
    var pivot = v.viewLo + span * at;
    var lo = Math.round(pivot - next * at);
    return placeView({ rate: v.rate, center: v.center, viewLo: lo, viewHi: lo + next });
  }

  // ---- What a QMX tunes to (docs/architecture/radio.md, What a QMX tunes to). Its dial goes only inside the
  // ranges of its band table, and, unless the radio is set to leave them, only inside the amateur bands; the
  // main board refuses a stream anywhere else. A stream's centre is the radio's oscillator, 12 kHz below
  // the dial (kQmxIqLoBelowDialHz). An HL2 tunes anywhere, and has no reach: null.
  var QMX_LO_BELOW_DIAL = 12000;

  // The centres a station's radio can be asked for, from its config reply: { kept, spans }, spans a sorted
  // list of [lo, hi] in Hz, kept true when the radio stays in the amateur bands. null: no limit known.
  function reachOf(cfg) {
    if (!cfg || String(cfg.radio) === '6' || !cfg.radio_band_hz) return null;
    var ranges = [], dial = [], spans = [], i;
    String(cfg.radio_band_hz).split(' ').forEach(function (t) {
      var m = /^(\d+)-(\d+)$/.exec(t);
      if (m && Number(m[2]) > Number(m[1])) ranges.push([Number(m[1]), Number(m[2])]);
    });
    if (!ranges.length) return null;
    // Only a radio that says it is kept in is held to the bands: one that did not say is asked, and the
    // main board reads its dial back.
    var kept = String(cfg.radio_rx_outside) === '0';
    if (kept) {
      Object.keys(BAND_EDGES_KHZ).forEach(function (n) {
        var e = BAND_EDGES_KHZ[n];
        ranges.forEach(function (r) {
          var lo = Math.max(r[0], e[0] * 1000), hi = Math.min(r[1], e[1] * 1000);
          if (hi > lo) dial.push([lo, hi]);
        });
      });
    } else {
      dial = ranges;
    }
    dial.sort(function (a, b) { return a[0] - b[0]; });
    for (i = 0; i < dial.length; i++) {
      var last = spans[spans.length - 1], lo = dial[i][0] - QMX_LO_BELOW_DIAL, hi = dial[i][1] - QMX_LO_BELOW_DIAL;
      if (last && lo <= last[1]) last[1] = Math.max(last[1], hi);
      else spans.push([lo, hi]);
    }
    return { kept: kept, spans: spans };
  }

  // Whether any of lo..hi (Hz) can be the centre of a stream: what a band or a stretch is offered by.
  function reachOffers(reach, loHz, hiHz) {
    if (!reach) return true;
    return reach.spans.some(function (s) { return hiHz >= s[0] && loHz <= s[1]; });
  }

  // The view moved, whole, so that its stream's centre is one the radio can be asked for: the nearest.
  function reachView(reach, v) {
    if (!reach || !v || !reach.spans.length) return v;
    var best = null, c = v.center;
    reach.spans.forEach(function (s) {
      var to = Math.min(s[1], Math.max(s[0], c));
      // A centre is a whole kilohertz, kept inside the span.
      to = to === c ? c : to === s[0] ? Math.ceil(to / 1000) * 1000 : Math.floor(to / 1000) * 1000;
      if (best === null || Math.abs(to - c) < Math.abs(best - c)) best = to;
    });
    if (best === c) return v;
    return { rate: v.rate, center: best, viewLo: v.viewLo + best - c, viewHi: v.viewHi + best - c };
  }

  // Whether a stream the radio can be asked for holds hz: what a frequency typed, kept or spotted is gone to by.
  function reachHolds(reach, hz, rate) {
    if (!reach) return true;
    var half = Math.floor(rate * USABLE) / 2;
    return reach.spans.some(function (s) { return hz >= s[0] - half && hz <= s[1] + half; });
  }

  // What POST /api/listen takes (sidekick/main/host_link.c, post_listen()). CW is the upper sideband of a
  // carrier a pitch below the signal; AM is a side of its own.
  function requestBody(v, tune) {
    var carrier = 0, side = 'usb';
    if (tune) {
      carrier = carrierOf(tune);
      side = tune.mode === 'lsb' ? 'lsb' : tune.mode === 'am' ? 'am' : 'usb';
    }
    return 'on ' + v.rate + ' ' + v.center + ' ' + v.viewLo + ' ' + v.viewHi + ' ' + carrier + ' ' + side;
  }

  // A tune is { hz, mode }: hz the carrier of a sideband or an AM signal, or the signal itself for CW.
  function carrierOf(tune) {
    return Math.round(tune.mode === 'cw' ? tune.hz - CW_PITCH : tune.hz);
  }

  // The stretch of spectrum a tune is heard from, for the mark on the waterfall.
  function heardBand(tune) {
    switch (tune.mode) {
      case 'lsb':
        return { lo: tune.hz - AUDIO_HIGH, hi: tune.hz - AUDIO_LOW };
      case 'cw':
        return { lo: tune.hz - CW_WIDTH / 2, hi: tune.hz + CW_WIDTH / 2 };
      case 'am':
        return { lo: tune.hz - AM_HIGH, hi: tune.hz + AM_HIGH };
      default:
        return { lo: tune.hz + AUDIO_LOW, hi: tune.hz + AUDIO_HIGH };
    }
  }

  // The steps the page's tuning buttons move by: a nudge and a jump.
  function tuneSteps(mode, hz) {
    if (hz !== undefined && channelAt(hz)) return [100, channelAt(hz).step];
    return mode === 'cw' ? [20, 200] : [100, 1000];
  }

  function fmtKhz(hz) {
    var k = Math.round(hz / 100) / 10;
    var whole = Math.floor(k), text = String(whole).replace(/\B(?=(\d{3})+(?!\d))/g, ',');
    return text + '.' + Math.round((k - whole) * 10);
  }

  // To 10 Hz, for what is tuned: "14,200.25".
  function fmtKhzFine(hz) {
    var tens = Math.round(hz / 10), whole = Math.floor(tens / 100), frac = tens - whole * 100;
    return String(whole).replace(/\B(?=(\d{3})+(?!\d))/g, ',') + '.' + (frac < 10 ? '0' : '') + frac;
  }

  // The tuning dial: a scale under a fixed pointer, dragged as a slide rule's is, so the frequencies move
  // with the finger and a drag to the right tunes down. A phone's width is about 2 kHz of voice or 800 Hz
  // of CW; the tune lands on whole steps of `snap`.
  function dialScale(mode) {
    return mode === 'cw' ? { hzPerPx: 2, snap: 10, tick: 50, label: 200 } : { hzPerPx: 5, snap: 10, tick: 100, label: 500 };
  }

  // Where a drag of dx pixels from a tune at startHz lands.
  function dialDrag(mode, startHz, dx) {
    var d = dialScale(mode);
    return Math.round((startHz - dx * d.hzPerPx) / d.snap) * d.snap;
  }

  // ---- The stream -----------------------------------------------------------------------------------------------

  function u32(b, at) {
    return (b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (b[at + 3] << 24)) >>> 0;
  }
  function u16(b, at) { return b[at] | (b[at + 1] << 8); }
  function i8(v) { return v > 127 ? v - 256 : v; }

  function parseStatus(p) {
    var floor = u16(p, 22);
    return {
      gen: p[1], rate: RATES[p[2]] || 0, center: u32(p, 3), viewLo: u32(p, 7), viewHi: u32(p, 11),
      carrier: u32(p, 15), side: SIDES[p[19]] || 'usb', audioRate: p[19] === 2 ? AM_RATE : AUDIO_RATE, bins: u16(p, 20), floorDb: floor > 32767 ? floor - 65536 : floor,
      levelDb: i8(p[24]), lnaDb: i8(p[25]), overload: (p[26] & FLAG_OVERLOAD) !== 0, audio: (p[26] & FLAG_AUDIO) !== 0, locked: (p[26] & FLAG_LOCKED) !== 0,
      alone: p[26] & FLAG_UPPER ? 'upper' : p[26] & FLAG_LOWER ? 'lower' : '',   // AM: the sideband heard alone, away from the next station
      lost: u16(p, 27)
    };
  }

  // A reader of GET /api/listen/data: its place in each of the sidekick's two rings (the audio and status,
  // and the rows), the status the rows belong to and the row being put together.
  function newReader() {
    return { since: null, rowsSince: null, status: null, row: null, audioNext: null };
  }

  // The query for the reader's next read. Its first asks from a place no ring holds, so it starts at the
  // oldest each has.
  function readerQuery(r) {
    return 'since=' + (r.since === null ? 4294967280 : r.since) + '&rows=' + (r.rowsSince === null ? 4294967280 : r.rowsSince);
  }

  // Takes a reply and keeps none of it, moving the reader past it: what the ring holds before Listen starts
  // is the last run's. True while there is more to pass over.
  function readerSkip(r, bytes) {
    if (bytes.length < REPLY_HEADER) return false;
    r.since = u32(bytes, 0);
    r.rowsSince = u32(bytes, 4);
    r.row = null;
    r.audioNext = null;
    return bytes.length >= 3500;
  }

  // Takes one reply's bytes (a Uint8Array) and returns what it completed: { rows, audio, status, lost, full }.
  //   rows:  each { gen, viewLo, viewHi, bytes }, whole, in order, with the view its status gave it; a row
  //          whose status never arrived, or with a part missing, is dropped.
  //   audio: each { gap, ulaw, rate }: mu-law samples, how many samples went missing before them, and their
  //          rate, which is that of the side the status before them named.
  //   lost:  the reader had fallen out of the audio's ring (not on its first read, which always starts there).
  //   full:  the reply was as long as one gets, so more is waiting: read again at once.
  function readReply(r, bytes) {
    var out = { rows: [], audio: [], status: null, lost: false, full: bytes.length >= 3500 };
    if (bytes.length < REPLY_HEADER) return out;
    out.lost = r.since !== null && (bytes[8] & REPLY_LOST) !== 0;
    if (r.rowsSince === null || (bytes[8] & REPLY_ROWS_LOST) !== 0) r.row = null;
    r.since = u32(bytes, 0);
    r.rowsSince = u32(bytes, 4);
    for (var at = REPLY_HEADER; at < bytes.length;) {
      var n = bytes[at], p = bytes.subarray(at + 1, at + 1 + n);
      at += 1 + n;
      if (p.length !== n || n < 1) break;
      switch (p[0]) {
        case KIND_STATUS:
          if (n === STATUS_LEN) {
            r.status = out.status = parseStatus(p);
          }
          break;
        case KIND_ROW: {
          var st = r.status, gen = p[1], number = u16(p, 2), offset = u16(p, 4), len = n - ROW_HEADER;
          if (!st || st.gen !== gen || !st.bins) break;
          if (!r.row || r.row.gen !== gen || r.row.number !== number) {
            r.row = { gen: gen, number: number, filled: 0, bytes: new Uint8Array(st.bins) };
          }
          if (offset !== r.row.filled || offset + len > st.bins) {
            r.row = null;  // a part went missing: the row is dropped
            break;
          }
          r.row.bytes.set(p.subarray(ROW_HEADER), offset);
          r.row.filled += len;
          if (r.row.filled === st.bins) {
            out.rows.push({ gen: gen, viewLo: st.viewLo, viewHi: st.viewHi, bytes: r.row.bytes });
            r.row = null;
          }
          break;
        }
        case KIND_AUDIO: {
          var first = u32(p, 1), gap = 0;
          if (r.audioNext !== null && first !== r.audioNext) {
            gap = first > r.audioNext && first - r.audioNext < 10 * AM_RATE ? first - r.audioNext : -1;
          }
          r.audioNext = (first + n - AUDIO_HEADER) >>> 0;
          out.audio.push({ gap: gap, ulaw: p.subarray(AUDIO_HEADER), rate: r.status ? r.status.audioRate : AUDIO_RATE });
          break;
        }
        default:
          break;
      }
    }
    return out;
  }

  // ---- The waterfall's signals ----------------------------------------------------------------------------------

  // A waterfall's memory for finding signals: each bin's strongest reading over the last `depth` rows, which
  // holds a voice between its syllables and a CW signal between its dits.
  //
  // And a longer one, for telling a station from a carrier that is not one (findSignals(), kind 'am'): each
  // bin's least and most reading in each of the last STILL_SPANS spans of STILL_ROWS rows, twenty seconds at
  // five rows a second, the newest span still filling. A view's first STILL_SKIP rows are not in it: they are
  // the radio arriving, and read 20 dB under what follows (an HL2, 2026-12-24).
  var STILL_ROWS = 5, STILL_SPANS = 20, STILL_SKIP = 10;

  function newHold(bins, depth) {
    return { bins: bins, depth: depth, rows: [], peak: new Uint8Array(bins), spans: [], spanRows: 0, skip: STILL_SKIP };
  }

  function holdRow(h, bytes) {
    h.rows.push(bytes);
    if (h.rows.length > h.depth) h.rows.shift();
    if (h.skip > 0) {
      h.skip--;
    } else {
      if (h.spanRows === 0) {
        h.spans.push({ least: new Uint8Array(bytes), most: new Uint8Array(bytes) });
        if (h.spans.length > STILL_SPANS) h.spans.shift();
      } else {
        var span = h.spans[h.spans.length - 1];
        for (var k = 0; k < h.bins; k++) {
          if (bytes[k] < span.least[k]) span.least[k] = bytes[k];
          if (bytes[k] > span.most[k]) span.most[k] = bytes[k];
        }
      }
      h.spanRows = (h.spanRows + 1) % STILL_ROWS;
    }
    var peak = h.peak;
    peak.fill(0);
    for (var r = 0; r < h.rows.length; r++) {
      var row = h.rows[r];
      for (var j = 0; j < h.bins; j++) if (row[j] > peak[j]) peak[j] = row[j];
    }
  }

  // The noise floor of a row or a hold, as its byte: a low quantile, which a crowded band's signals do not
  // lift. Bins the stream does not hold (0) are left out.
  function floorOf(bytes) {
    var counts = new Uint32Array(256), total = 0, j;
    for (j = 0; j < bytes.length; j++) {
      if (bytes[j]) { counts[bytes[j]]++; total++; }
    }
    if (!total) return 0;
    var want = total * 0.3, seen = 0;
    for (j = 1; j < 256; j++) {
      seen += counts[j];
      if (seen >= want) return j;
    }
    return 255;
  }

  var SIGNAL_OVER_DB = 7;       // a signal is this far over the floor
  var SIGNAL_GAP_HZ = 350;      // a dip no wider than this is inside one signal: a voice has them
  var NARROW_HZ = 600;          // no wider: a carrier, or CW
  var VOICE_MIN_HZ = 1000, VOICE_MAX_HZ = 4500;
  var EDGE_DOWN_DB = 14;        // a voice's edge is where its average falls this far under its top
  var VOICE_BASS_HZ = 150;      // a voice's cliff is about this far from its carrier, where its bass starts
  var VOICE_SNAP_HZ = 400;      // a carrier read this near a whole kilohertz is on it

  // The carrier of a voice read at `near`: the whole kilohertz, where nearly every station sits, when the
  // reading is within VOICE_SNAP_HZ of one, and otherwise the reading itself to 100 Hz, a station between two.
  function voiceCarrier(near) {
    var k = Math.round(near / 1000) * 1000;
    return Math.abs(near - k) <= VOICE_SNAP_HZ ? k : Math.round(near / 100) * 100;
  }

  // The signals in a hold across viewLo..viewHi (Hz), strongest first, at most `most`: each
  // { lo, hi, db (over the floor), kind, tune }.
  //
  // Where they are comes from each bin's peak over the hold, which keeps a voice between its syllables: runs
  // over the floor, joined across a voice's dips. A run's edges, though, are the skirts of a strong signal as
  // much as the signal, so a voice's own edges are taken from its average over the hold, where it falls 14 dB
  // under its top, placed between bins by the slope there.
  //   kind 'voice': as wide as speech, in a band's phone stretch. Its tune is the sideband the band uses and
  //     voiceCarrier()'s carrier, read at the voice's cliff.
  //   kind 'cw': narrow, outside the phone stretch, and there in three of the hold's rows. Its tune is CW, on
  //     its strongest bin.
  //   kind 'data': wide, outside the phone stretch (FT8, RTTY): the upper sideband from a whole kilohertz below it.
  //   kind 'am': in a channelled band (CHANNELLED), a channel whose carrier is there throughout the hold
  //     and stands well over what is 1.5 and 2.5 kHz to each side of it, as a carrier does over its own
  //     sidebands and a neighbour's splatter does not. Its tune is the channel, upper sideband.
  //     On shortwave a carrier with nothing beside it is a station only once it has moved: one that has held
  //     still for all the hold keeps, twenty seconds at most, is something in the house. A station's carrier
  //     there comes by the sky and is never still, and these are otherwise the strongest things in the list
  //     (six of them 80 kHz apart across 31 m, each within 3.5 dB of itself over 22 s, where the fifteen
  //     stations of 49 m with no sidebands to see each moved 15 dB or more: an HL2, 2026-12-24). Medium wave
  //     is not asked: a station there comes along the ground and is as still. Nor is a still carrier with
  //     sidebands to see, which is a strong station nearby.
  // A narrow signal in a phone stretch is a carrier and is left out, as is anything too wide to be one voice.
  var AM_OVER_SIDES_DB = 8;
  var STILL_DB = 4;             // a carrier that stays within this is still,
  var STILL_SIDES_DB = 3;       // and has nothing beside it when that is no further over the floor

  function findSignals(h, viewLo, viewHi, most) {
    var peak = h.peak, bins = h.bins, binHz = (viewHi - viewLo) / bins;
    var floor = floorOf(peak);
    if (!floor || binHz <= 0) return [];
    var over = floor + SIGNAL_OVER_DB * STEPS_PER_DB;
    var gapBins = Math.max(1, Math.floor(SIGNAL_GAP_HZ / binHz));
    var found = [], start = -1, last = -1, top = 0, topAt = 0;
    // A bin's average power over the hold, in the row's steps.
    var meanOf = function (j) {
      if (j < 0 || j >= bins) return 0;
      var sum = 0;
      for (var r = 0; r < h.rows.length; r++) sum += Math.pow(10, h.rows[r][j] / (10 * STEPS_PER_DB));
      return 10 * STEPS_PER_DB * Math.log10(sum / h.rows.length);
    };
    // The strongest average within a bin or 300 Hz of hz, whichever is more.
    var meanNear = function (hz) {
      var at = Math.floor((hz - viewLo) / binHz), reach = Math.max(1, Math.round(300 / binHz)), best = 0;
      for (var k = at - reach; k <= at + reach; k++) best = Math.max(best, meanOf(k));
      return best;
    };
    // Whether the strongest bin within a bin or 300 Hz of hz has stayed within STILL_DB for all the hold keeps.
    var stillAt = function (hz) {
      var at = Math.floor((hz - viewLo) / binHz), reach = Math.max(1, Math.round(300 / binHz)), bin = at, best = 0;
      for (var k = at - reach; k <= at + reach; k++) {
        var m = meanOf(k);
        if (m > best) { best = m; bin = k; }
      }
      var least = 255, most = 0;
      for (var n = 0; n < h.spans.length; n++) {
        least = Math.min(least, h.spans[n].least[bin]);
        most = Math.max(most, h.spans[n].most[bin]);
      }
      return most - least <= STILL_DB * STEPS_PER_DB;
    };
    CHANNELLED.forEach(function (band) {
      var sky = band.group === 'bc' && band.key !== 'mw';
      var from = Math.max(viewLo, band.lo * 1000), to = Math.min(viewHi, band.hi * 1000);
      for (var c = Math.ceil((from - band.offset) / band.step) * band.step + band.offset; c <= to; c += band.step) {
        var carrier = meanNear(c);
        if (carrier < over) continue;
        var sides = Math.max(meanNear(c - 1500), meanNear(c + 1500), meanNear(c - 2500), meanNear(c + 2500));
        if (sky && sides < floor + STILL_SIDES_DB * STEPS_PER_DB && stillAt(c)) continue;
        if (carrier - sides < AM_OVER_SIDES_DB * STEPS_PER_DB) continue;
        found.push({ lo: c - 4000, hi: c + 4000, db: (carrier - floor) / STEPS_PER_DB, kind: 'am', tune: { hz: c, mode: 'am' } });
      }
    });
    var close = function () {
      if (start < 0) return;
      var lo = viewLo + start * binHz, hi = viewLo + (last + 1) * binHz, width = hi - lo;
      var mid = (lo + hi) / 2, chan = channelAt(mid), mode = chan && chan.ssb ? chan.ssb : modeAt(mid), kind = null, tune = null;
      if (chan && !chan.ssb) {
        start = -1;  // a broadcast band's signals are found by channel, above
        return;
      }
      // On CB a voice with no carrier is sideband; one with a carrier is as wide as two voices, is not
      // taken for one here, and was found by its channel.
      if (mode === 'cw') {
        if (width <= Math.max(NARROW_HZ, 2 * binHz)) {
          // Noise alone puts one bin in a thousand this far up once in a few seconds: a signal is there
          // in several of the hold's rows, as a keyed carrier is even between its dits.
          var rowsUp = 0;
          for (var r = 0; r < h.rows.length; r++) {
            if (Math.max(h.rows[r][topAt], h.rows[r][Math.max(0, topAt - 1)], h.rows[r][Math.min(bins - 1, topAt + 1)]) >= over) rowsUp++;
          }
          if (rowsUp >= Math.min(3, h.depth)) {
            kind = 'cw';
            tune = { hz: Math.round(viewLo + (topAt + 0.5) * binHz), mode: 'cw' };
          }
        } else if (width <= VOICE_MAX_HZ) {
          kind = 'data';
          tune = { hz: Math.floor((lo - AUDIO_LOW) / 1000 + 0.3) * 1000, mode: 'usb' };
        }
      } else if (width >= Math.max(VOICE_MIN_HZ, 3 * binHz)) {
        // The voice's own edges, from its average.
        var m = [], j, best = [];
        for (j = start - 1; j <= last + 1; j++) m.push(meanOf(j));
        best = m.slice(1, m.length - 1).sort(function (x, y) { return y - x; });
        var n = Math.max(1, best.length >> 2), sum = 0;
        for (j = 0; j < n; j++) sum += best[j];
        var cut = Math.max(sum / n - EDGE_DOWN_DB * STEPS_PER_DB, floor + 3 * STEPS_PER_DB);
        var a = 1, b = m.length - 2;
        while (a < b && m[a] < cut) a++;
        while (b > a && m[b] < cut) b--;
        // m[i] is bin start - 1 + i, whose middle is at start - 0.5 + i bins: the crossing is between two middles.
        var edge = function (inside, outside) {
          var f = m[inside] > m[outside] ? (cut - m[outside]) / (m[inside] - m[outside]) : 1;
          f = f < 0 ? 0 : f > 1 ? 1 : f;
          return viewLo + (start - 0.5 + outside + (inside - outside) * f) * binHz;
        };
        var vlo = edge(a, a - 1), vhi = edge(b, b + 1), vwidth = vhi - vlo;
        if (vwidth >= VOICE_MIN_HZ && vwidth <= VOICE_MAX_HZ + binHz) {
          kind = 'voice';
          // The carrier is at the voice's cliff: a sideband ends at once on its carrier's side, where its
          // bass is, and only tails off on the other. So it is read where the average falls most from one bin
          // to the next, on the carrier's side of the strongest bin, and not from the edge above: a strong
          // station's splatter past its carrier, 12 to 20 dB down while it is loud, moved that edge 900 Hz
          // (7,133 kHz read as 7,134, an HL2, 2026-12-24). A bin is the strongest of what it covers, so the
          // cliff's bin ends half a bin past the bass on average.
          var strongest = 1, cliff, fall = -1e9, i;
          for (i = 2; i < m.length - 1; i++) if (m[i] > m[strongest]) strongest = i;
          if (mode === 'lsb') {
            for (i = strongest; i < m.length - 1; i++) if (m[i] - m[i + 1] > fall) { fall = m[i] - m[i + 1]; cliff = i + 1; }
          } else {
            for (i = strongest; i > 0; i--) if (m[i] - m[i - 1] > fall) { fall = m[i] - m[i - 1]; cliff = i; }
          }
          // m[i] is bin start - 1 + i: the boundary under m[cliff] is at start - 1 + cliff bins.
          var boundary = viewLo + (start - 1 + cliff) * binHz, slack = VOICE_BASS_HZ - binHz / 2;
          tune = { hz: voiceCarrier(mode === 'lsb' ? boundary + slack : boundary - slack), mode: mode };
          lo = vlo;
          hi = vhi;
        }
      }
      if (kind) found.push({ lo: Math.round(lo), hi: Math.round(hi), db: (top - floor) / STEPS_PER_DB, kind: kind, tune: tune });
      start = -1;
    };
    for (var j = 0; j < bins; j++) {
      if (peak[j] >= over) {
        if (start >= 0 && j - last - 1 > gapBins) close();
        if (start < 0) { start = j; top = 0; }
        last = j;
        if (peak[j] > top) { top = peak[j]; topAt = j; }
      }
    }
    close();
    found.sort(function (a, b) { return b.db - a.db; });
    return most ? found.slice(0, most) : found;
  }

  // ---- The list: frequencies in use ------------------------------------------------------------------------------
  //
  // What findSignals() sees changes every second: a voice stops between overs, its edge moves with what is
  // said, and its carrier's estimate moves a kilohertz with it. A list of that would jump under the finger. So
  // the list is of frequencies in use: one found is kept, with when it was last heard, for a while after it
  // goes quiet (a QSO's other side is about to answer there), and its frequency changes only when three looks
  // running agree on another.
  var TRACK_KEEP_MS = { voice: 90000, cw: 20000, data: 30000, am: 60000 };
  var TRACK_ACTIVE_MS = 4000;
  var TRACK_MOST = 14;

  function newTracks() {
    return { list: [] };
  }

  // Takes one findSignals() result at nowMs; returns the list, by frequency: each
  // { lo, hi, db, kind, tune, seen, active }.
  function trackSignals(t, signals, nowMs) {
    var i, k;
    for (i = 0; i < signals.length; i++) {
      var s = signals[i], reach = s.kind === 'cw' ? 120 : 1600, best = null;
      for (k = 0; k < t.list.length; k++) {
        var c = t.list[k], d = Math.abs(c.tune.hz - s.tune.hz);
        if (c.kind === s.kind && c.tune.mode === s.tune.mode && d <= reach && (!best || d < Math.abs(best.tune.hz - s.tune.hz))) best = c;
      }
      if (!best) {
        t.list.push({ lo: s.lo, hi: s.hi, db: s.db, kind: s.kind, tune: { hz: s.tune.hz, mode: s.tune.mode }, seen: nowMs, alt: 0, altCount: 0 });
        continue;
      }
      best.seen = nowMs;
      best.db += (s.db - best.db) * 0.5;
      if (s.tune.hz === best.tune.hz) {
        best.altCount = 0;
        best.lo = s.lo;
        best.hi = s.hi;
      } else if (s.tune.hz === best.alt) {
        if (++best.altCount >= 3) {
          best.tune.hz = s.tune.hz;
          best.lo = s.lo;
          best.hi = s.hi;
          best.altCount = 0;
        }
      } else {
        best.alt = s.tune.hz;
        best.altCount = 1;
      }
    }
    // Gone quiet too long; two that came to the same frequency; and no more than the list holds.
    t.list = t.list.filter(function (c) { return nowMs - c.seen <= TRACK_KEEP_MS[c.kind]; });
    t.list.sort(function (x, y) { return y.seen - x.seen || y.db - x.db; });
    var kept = [];
    for (i = 0; i < t.list.length && kept.length < TRACK_MOST; i++) {
      var dupe = false;
      for (k = 0; k < kept.length; k++) dupe = dupe || (kept[k].tune.hz === t.list[i].tune.hz && kept[k].tune.mode === t.list[i].tune.mode);
      if (!dupe) kept.push(t.list[i]);
    }
    t.list = kept;
    t.list.sort(function (x, y) { return x.tune.hz - y.tune.hz; });
    for (i = 0; i < t.list.length; i++) t.list[i].active = nowMs - t.list[i].seen < TRACK_ACTIVE_MS;
    return t.list;
  }

  // What a tap at hz means: the signal tapped, if it is on one (or within a nudge of one), and otherwise the
  // mode the band uses there, with the tap taken as the middle of a voice or as a CW signal itself.
  function tapTune(hz, signals) {
    var chan = channelAt(hz);
    if (chan && !chan.ssb) return { hz: snapChannel(chan, hz), mode: 'am' };
    var best = null;
    for (var i = 0; i < (signals || []).length; i++) {
      var s = signals[i], slack = Math.max(300, (s.hi - s.lo) * 0.15);
      if (hz >= s.lo - slack && hz <= s.hi + slack && (!best || s.db > best.db)) best = s;
    }
    if (best) return { hz: best.tune.hz, mode: best.tune.mode };
    if (chan) return { hz: snapChannel(chan, hz), mode: 'am' };
    var mode = modeAt(hz), mid = (AUDIO_LOW + AUDIO_HIGH) / 2;
    if (mode === 'cw') return { hz: Math.round(hz), mode: 'cw' };
    return { hz: Math.round((mode === 'lsb' ? hz + mid : hz - mid) / 1000) * 1000, mode: mode };
  }

  // Scan: the signal to move to from `tune` (or from nothing), the next one on the air in the list's order,
  // round from its end to its start. Null when there is none but the one heard.
  function scanNext(signals, tune) {
    var on = (signals || []).filter(function (s) { return s.active; });
    if (!on.length) return null;
    var at = -1, i;
    for (i = 0; i < on.length; i++) if (tune && on[i].tune.hz === tune.hz && on[i].tune.mode === tune.mode) at = i;
    if (at < 0 && tune) {
      // What is heard is not in the list: go on from where it would be.
      for (i = 0; i < on.length && at < 0; i++) if (on[i].tune.hz > tune.hz) at = i - 1;
      if (at < 0) at = on.length - 1;
    }
    var next = on[(at + 1) % on.length];
    if (tune && next.tune.hz === tune.hz && next.tune.mode === tune.mode) return null;
    return { hz: next.tune.hz, mode: next.tune.mode };
  }

  // A signal's strength for the list, as bars 1 to 5.
  function bars(db) {
    return db >= 40 ? 5 : db >= 30 ? 4 : db >= 21 ? 3 : db >= 13 ? 2 : 1;
  }

  // ---- The signal meter ------------------------------------------------------------------------------------------

  // What the tuned signal's strength is at the antenna, from the waterfall's rows: the power in the stretch the
  // audio is heard from (heardBand()), in dBFS; the radio's gain taken off and its full scale put on, in dBm; and
  // that as an operator reads it, S units and decibels over S9.

  var FFT_SIZE = 8192;        // listen_dsp.h's LISTEN_FFT_SIZE: a row is made from this many points of the stream
  var ROW_TOP = 255;          // a row byte that can hold no more

  // A row's bytes summed are not yet the power in the stretch they cover. A byte is the strongest of the n
  // transform bins it covers (n is 8 with the whole stream in view), and the Hann window spreads everything
  // over 1.5 bins. With n at 1 the sum is 1.5 times the power, for a tone and for noise alike. With several
  // bins a byte, a tone's byte is the tone, while noise's is the largest of n draws, 1 + 1/2 + ... + 1/n times
  // their mean, against a true n / 1.5 of it: at 8, the sum is right for a tone and 2.9 dB under for noise. A
  // voice is between the two, so the correction is: 1.8 dB off at 1, 1.7 dB on at 8, a straight line in
  // log2(n) between, and so within 2 dB whatever the signal is (a simulated transform, noise and a tone, 2026-12-24). Zoomed in past the bins, n
  // under 1, each bin fills 1/n bytes.
  function rowSumGain(n) {
    return n < 1 ? n / 1.5 : Math.pow(10, (-1.76 + 1.14 * Math.log(n) / Math.LN2) / 10);
  }

  // The power, dBFS, in lo..hi Hz of a row of a view viewLo..viewHi of a stream at `rate`, whose byte 0 is
  // floorDb. Of a stretch partly out of view, it is what is in view: a broadcast's carrier, with the page
  // zoomed in past its sidebands. null where the row holds none of the stretch, or nothing in it. `top` is
  // set where a byte was full, so the truth is at least this.
  function bandPowerDb(bytes, viewLo, viewHi, lo, hi, rate, floorDb) {
    var perByte = (viewHi - viewLo) / bytes.length;
    lo = Math.max(lo, viewLo);
    hi = Math.min(hi, viewHi);
    var a = Math.floor((lo - viewLo) / perByte), b = Math.min(bytes.length, Math.ceil((hi - viewLo) / perByte)) - 1;
    if (!rate || hi <= lo || b < a) return null;
    var sum = 0, top = false;
    for (var i = a; i <= b; i++) {
      if (!bytes[i]) continue;   // under the row's floor, or past the stream's edge: nothing to add
      if (bytes[i] >= ROW_TOP) top = true;
      sum += Math.pow(10, bytes[i] / STEPS_PER_DB / 10);
    }
    if (!sum) return null;
    // The bytes cover a little more than lo..hi, to whole bytes. Noise in the extra is not the stretch's, and
    // a tone's byte is all the stretch's: the sum is scaled half way, by the square root of the share, which
    // matters only for CW's 300 Hz on a wide view, where a byte is as wide.
    sum *= Math.sqrt((hi - lo) / ((b - a + 1) * perByte));
    return { db: floorDb + 10 * Math.log10(sum * rowSumGain(perByte / (rate / FFT_SIZE))), top: top };
  }

  // A radio's full scale at its antenna socket with its gain at 0 dB, dBm: what a signal reading 0 dBFS in
  // the stream is. Only a radio whose figure is known has a meter. The HL2's is from two operators' signal
  // generators, not ours (docs/architecture/hl2.md, Facts): +16 with an
  // N2ADR board on 80 to 20 m, good to a few dB.
  var HL2_FULL_SCALE_DBM = 16;
  var FULL_SCALE_DBM = { 6: HL2_FULL_SCALE_DBM };

  // dBFS in the stream to dBm at the antenna, for radio type `radio` (the station's `radio` setting) with its
  // gain at lnaDb; null for a radio with no figure.
  function meterDbm(dbfs, lnaDb, radio) {
    var fs = FULL_SCALE_DBM[radio];
    return fs === undefined ? null : dbfs - lnaDb + fs;
  }

  // dBm as an S meter reads below 30 MHz (IARU Region 1 R.1): S9 is -73 dBm, 50 microvolts into 50 ohms, and
  // an S unit 6 dB. { s: 0 to 9, over: dB over S9, text: 'S7' or 'S9+20', at: the needle's place 0 to 1, on a
  // scale whose first six tenths are S0 to S9 and the rest S9 to S9+60 }.
  var S9_DBM = -73, S_UNIT_DB = 6, S_OVER_MOST = 60;
  function sMeter(dbm) {
    var over = dbm - S9_DBM;
    if (over >= 0.5) {
      over = Math.round(over);
      return { s: 9, over: over, text: 'S9+' + over, at: 0.6 + 0.4 * Math.min(over, S_OVER_MOST) / S_OVER_MOST };
    }
    var units = Math.max(0, 9 + (dbm - S9_DBM) / S_UNIT_DB), s = Math.min(9, Math.round(units));
    return { s: s, over: 0, text: 'S' + s, at: 0.6 * Math.min(units, 9) / 9 };
  }

  // The needle: up at once with the signal, and down METER_FALL_DB a second when it drops, as a receiver's
  // meter rides its AGC, so a voice reads its peaks and not the gaps between words. m is { dbm } or null.
  var METER_FALL_DB = 12;
  function meterStep(m, dbm, ms) {
    if (!m || dbm >= m.dbm) return { dbm: dbm };
    return { dbm: Math.max(dbm, m.dbm - METER_FALL_DB * ms / 1000) };
  }

  // ---- The waterfall's colours ----------------------------------------------------------------------------------

  // 256 colours, dark to bright, as bytes r, g, b, a: black, indigo, magenta, orange, pale yellow. One ramp
  // of rising lightness, so strength reads the same to every eye and on any theme.
  function palette() {
    var stops = [[0, 0, 0, 8], [0.18, 30, 16, 80], [0.42, 130, 30, 120], [0.66, 225, 85, 55], [0.86, 250, 180, 50], [1, 255, 250, 205]];
    var out = new Uint8ClampedArray(256 * 4);
    for (var i = 0; i < 256; i++) {
      var t = i / 255, k = 1;
      while (k < stops.length - 1 && t > stops[k][0]) k++;
      var a = stops[k - 1], b = stops[k], f = (t - a[0]) / (b[0] - a[0]);
      for (var c = 0; c < 3; c++) out[i * 4 + c] = Math.round(a[c + 1] + (b[c + 1] - a[c + 1]) * f);
      out[i * 4 + 3] = 255;
    }
    return out;
  }

  // The colour index of each of a row's bytes: the floor a little above black, 36 dB over it at the top, which
  // is where a strong voice's peaks are on the air (bench, 2026-12-22: most are 15 to 30 dB over).
  // `floor` is the row's own (floorOf()), smoothed by the page so the picture does not flicker.
  function colourRow(bytes, floor, out) {
    var lo = floor - 4 * STEPS_PER_DB, range = 40 * STEPS_PER_DB;
    for (var j = 0; j < bytes.length; j++) {
      var v = bytes[j] ? (bytes[j] - lo) * 255 / range : 0;
      out[j] = v < 0 ? 0 : v > 255 ? 255 : v;
    }
    return out;
  }

  // ---- The audio ------------------------------------------------------------------------------------------------

  var ULAW = (function () {
    var t = new Float32Array(256);
    for (var b = 0; b < 256; b++) {
      var u = ~b & 0xFF, x = ((((u & 0x0F) << 3) + 0x84) << ((u >> 4) & 7)) - 0x84;
      t[b] = (u & 0x80 ? -x : x) / 32768;
    }
    return t;
  })();

  // A band-pass for CW about the pitch: two second-order sections (the Audio EQ Cookbook's constant-peak
  // band-pass), which leaves a signal on the pitch as loud as it was and takes the rest of the 2.7 kHz down.
  function newCwFilter() {
    var w = 2 * Math.PI * CW_PITCH / AUDIO_RATE, q = CW_PITCH / CW_WIDTH * 1.55;
    var alpha = Math.sin(w) / (2 * q), a0 = 1 + alpha;
    return { b0: alpha / a0, a1: -2 * Math.cos(w) / a0, a2: (1 - alpha) / a0, z: [0, 0, 0, 0] };
  }

  function cwFilter(f, x) {
    for (var s = 0; s < 2; s++) {
      // Transposed direct form II; b1 is 0 and b2 is -b0.
      var y = f.b0 * x + f.z[2 * s];
      f.z[2 * s] = f.z[2 * s + 1] - f.a1 * y;
      f.z[2 * s + 1] = -f.b0 * x - f.a2 * y;
      x = y;
    }
    return x;
  }

  // The player: mu-law bytes in at the station's rate, 6 kHz for a sideband and 12 kHz for AM, samples out at
  // the browser's rate, whenever it asks.
  //
  // Between the two is a queue of samples at the station's rate. The stream arrives in bursts, a poll's worth at a time, over
  // WiFi, so playing waits until `target` seconds are queued, and after running dry waits for that again
  // rather than stutter; more than `most` seconds queued (a stall that then caught up) is cut back to the
  // target, since audio a second and more late is worse than a skip. The station's clock and the browser's
  // differ by a little, so the rate out is trimmed by up to one percent toward keeping the queue at its target.
  //
  // Out of the queue the samples go through one windowed-sinc interpolator, 48 taps at any of 256 phases,
  // straight to the output rate: no second resampling, and the browser plays the buffer as it is.
  var TAPS = 48, PHASES = 256;
  var KERNEL = (function () {
    var k = new Float32Array((PHASES + 1) * TAPS), half = TAPS / 2, beta = 8;
    var i0 = function (x) {
      var sum = 1, term = 1;
      for (var n = 1; n < 30; n++) { term *= (x / (2 * n)) * (x / (2 * n)); sum += term; }
      return sum;
    };
    for (var p = 0; p <= PHASES; p++) {
      var frac = p / PHASES, sum = 0, t;
      for (t = 0; t < TAPS; t++) {
        // Tap t weighs the input sample (t - half + 1) from the one just before the output's place.
        var x = t - half + 1 - frac;
        var r = x / half;
        var win = Math.abs(r) >= 1 ? 0 : i0(beta * Math.sqrt(1 - r * r)) / i0(beta);
        var sinc = x === 0 ? 1 : Math.sin(Math.PI * x) / (Math.PI * x);
        k[p * TAPS + t] = sinc * win;
        sum += sinc * win;
      }
      for (t = 0; t < TAPS; t++) k[p * TAPS + t] /= sum;
    }
    return k;
  })();

  // The audio's queue between the polls and the sound card. It starts playing once it holds `target`, 0.45 s,
  // which rides out an ordinary poll. Over weak WiFi a poll now and then takes a second or two; the queue then
  // runs dry, and the audio it missed arrives all at once, late and whole (the sidekick holds 2.6 s). So the
  // target grows to what that pause needed, up to TARGET_MOST: the next one like it is not heard, and the price
  // is that much more delay between the dial and the ear. It comes back down over a few minutes without one.
  var TARGET_MOST = 2.0, TARGET_ROOM = 1.15, TARGET_EASE_S = 180;

  // The tape: the last half minute of what the station sent, kept as it arrived (one byte a sample), so
  // "save that" works after the thing worth saving was heard. A retune empties it: a file is one frequency.
  var TAPE_SECONDS = 30;

  function newTape(seconds) {
    seconds = seconds || TAPE_SECONDS;
    return { q: new Uint8Array(Math.round(seconds * AM_RATE)), seconds: seconds, rate: AUDIO_RATE,
             cap: Math.round(seconds * AUDIO_RATE), head: 0, count: 0 };
  }

  function tapeClear(t) { t.head = 0; t.count = 0; }

  function tapePut(t, b) {
    t.q[(t.head + t.count) % t.cap] = b;
    if (t.count < t.cap) t.count++; else t.head = (t.head + 1) % t.cap;
  }

  // rate: these samples'; another than the last ones' starts the tape over, since a file has one.
  function tapePush(t, ulaw, gap, rate) {
    var i;
    if (rate && rate !== t.rate) {
      t.rate = rate;
      t.cap = Math.round(t.seconds * rate);
      tapeClear(t);
    }
    // As the player does: a short gap is silence (0xFF is zero), so the file keeps time; a long one starts over.
    if (gap) {
      if (gap > 0 && gap <= t.rate / 2) { for (i = 0; i < gap; i++) tapePut(t, 0xFF); } else tapeClear(t);
    }
    for (i = 0; i < ulaw.length; i++) tapePut(t, ulaw[i]);
  }

  function tapeSeconds(t) { return t.count / t.rate; }

  // A 16-bit mono WAV at the rate the station sends, which every player opens. opts.nr: as it is heard with
  // noise reduction on. An AM station's treble comes down in the file as it does in the ear: the file is what
  // was heard, though the tape is what was sent.
  function tapeWav(t, opts) {
    var n = t.count, out = new Uint8Array(44 + 2 * n), v = new DataView(out.buffer), i;
    var cleaner = ListenClean.newCleaner(t.rate, { am: t.rate === AM_RATE, nr: !!(opts && opts.nr) });
    function tag(at, text) { for (var k = 0; k < 4; k++) out[at + k] = text.charCodeAt(k); }
    tag(0, 'RIFF'); v.setUint32(4, 36 + 2 * n, true); tag(8, 'WAVE');
    tag(12, 'fmt '); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
    v.setUint32(24, t.rate, true); v.setUint32(28, 2 * t.rate, true); v.setUint16(32, 2, true); v.setUint16(34, 16, true);
    tag(36, 'data'); v.setUint32(40, 2 * n, true);
    for (i = 0; i < n; i++) {
      var x = Math.round(ListenClean.clean(cleaner, ULAW[t.q[(t.head + i) % t.cap]]) * 32768);
      v.setInt16(44 + 2 * i, x > 32767 ? 32767 : x < -32768 ? -32768 : x, true);
    }
    return out;
  }

  // listen-14285.0kHz-usb-20261223-031507Z.wav: where, how and when (UTC, the end of the recording).
  function tapeName(hz, mode, ms) {
    var d = new Date(ms).toISOString();
    return 'listen-' + (hz / 1000).toFixed(1) + 'kHz-' + mode + '-' + d.slice(0, 10).replace(/-/g, '') + '-' +
      d.slice(11, 19).replace(/:/g, '') + 'Z.wav';
  }


  function newPlayer(outRate, opts) {
    opts = opts || {};
    var cap = 8 * AM_RATE, seconds = opts.target || 0.45, base = Math.round(seconds * AUDIO_RATE);
    return {
      outRate: outRate, rate: AUDIO_RATE, step: AUDIO_RATE / outRate,
      seconds: seconds, base: base, target: base,
      dry: -1,                // output samples of silence since the queue ran dry; -1 when it has not
      q: new Float32Array(cap), cap: cap, head: 0, count: 0,   // the queue: head is the oldest sample
      fill: 0,                // the queue's length, averaged: what the rate is trimmed by
      pos: 0,                 // the output's place between q[head + half - 1] and the next, 0 to 1
      playing: false, cw: false, filter: newCwFilter(),
      envelope: 0, gain: 1,   // CW's own levelling, after its filter
      nr: !!opts.nr, clean: ListenClean.newCleaner(AUDIO_RATE, { nr: !!opts.nr }),   // listen_clean.js, before all else
      underruns: 0, skipped: 0
    };
  }

  function playerMode(p, cw) {
    if (p.cw !== cw) {
      p.cw = cw;
      p.filter = newCwFilter();
      p.envelope = 0;
      p.gain = 1;
    }
  }

  // Noise reduction on or off. It starts over: what it knew of the noise was learnt through the other setting.
  function playerNr(p, on) {
    p.nr = !!on;
    p.clean = ListenClean.newCleaner(p.rate, { am: p.rate === AM_RATE, nr: p.nr });
  }

  // Empties the queue: after a retune, what is queued is the last frequency's, and so is the noise learnt.
  function playerFlush(p) {
    restart(p);
    playerNr(p, p.nr);
    p.dry = -1;  // this silence is the retune's, not the network's
  }

  var GAP_FADE_S = 0.05, GAP_FADE_IN_S = 0.005;

  // The station's rate changed, as it does between a sideband and AM: the queue starts again at the new one,
  // its target as long in seconds as it was.
  function playerRate(p, rate) {
    p.target = Math.round(p.target * rate / p.rate);
    p.rate = rate;
    p.step = rate / p.outRate;
    p.base = Math.round(p.seconds * rate);
    playerFlush(p);
  }

  function restart(p) {
    p.fadeIn = 0;
    p.count = 0;
    p.pos = 0;
    p.playing = false;
  }

  // rate: these samples', where it is not the last ones'.
  function playerPush(p, ulaw, gap, rate) {
    var n = ulaw.length, i, fade = Math.round(GAP_FADE_S * (rate || p.rate)), fadeIn = Math.round(GAP_FADE_IN_S * (rate || p.rate));
    if (rate && rate !== p.rate) {
      playerRate(p, rate);
      gap = 0;
    }
    if (gap) {
      // Missing samples: a short gap is filled, so what follows is on time; after a long one the queue starts
      // again. The fill is the sound just before it played backwards and faded out over 50 ms, then silence,
      // and what follows fades in over 5 ms: sound cut off and started mid-wave is a click, and the usual gap
      // is one lost message of 42 ms, which this carries across.
      if (gap > 0 && gap <= p.rate / 2) {
        var have = p.count, last = p.head + p.count - 1;
        for (i = 0; i < gap && p.count < p.cap; i++) {
          p.q[(p.head + p.count) % p.cap] = i < fade && i < have ? p.q[(last - i) % p.cap] * (1 - i / fade) : 0;
          p.count++;
        }
        p.fadeIn = fadeIn;
      } else {
        restart(p);
      }
    }
    for (i = 0; i < n; i++) {
      var x = ListenClean.clean(p.clean, ULAW[ulaw[i]]);
      if (p.cw) {
        // The station levelled all 2.7 kHz to the byte; what is left after the filter is levelled again.
        x = cwFilter(p.filter, x);
        var mag = Math.abs(x);
        p.envelope = mag > p.envelope ? mag : p.envelope * 0.9997;
        var want = 0.5 / Math.max(p.envelope, 0.02);
        p.gain = want < p.gain ? want : p.gain + (want - p.gain) * 0.003;
        x *= p.gain;
      }
      if (p.fadeIn > 0) { x *= 1 - p.fadeIn / fadeIn; p.fadeIn--; }
      if (p.count === p.cap) { p.head = (p.head + 1) % p.cap; p.count--; }
      p.q[(p.head + p.count) % p.cap] = x;
      p.count++;
    }
    // More than it should ever hold: what is played is too far behind the air. Back to the target at once.
    // While the queue is dry after a pause, the target is about to grow to what arrives: measure against the most
    // it can grow to.
    var deep = p.dry >= 0 ? Math.max(p.target, TARGET_MOST * p.rate) : p.target;
    if (p.count > deep + TARGET_ROOM * p.rate) {
      var drop = Math.round(p.count - deep);
      p.head = (p.head + drop) % p.cap;
      p.count -= drop;
      p.skipped++;
    }
  }

  // Fills `out` (a Float32Array at the output rate). Silence while the queue fills.
  function playerPull(p, out) {
    var n = out.length, i = 0, q = p.q, cap = p.cap;
    if (!p.playing && p.dry >= 0) {
      // Dry since a pause in the polls: the queue was `target` deep when the pause began and has been empty
      // this long since, so that much would have covered it.
      p.dry += n;
      var need = p.target + p.dry * p.rate / p.outRate;
      if (p.count >= p.target) {
        // A fifth over, since the next is not the same length to the millisecond. Playing starts now, with what
        // is in hand, and the rate's trim brings the queue up to the new target: growing it adds no silence.
        p.target = Math.round(Math.max(p.target, Math.min(TARGET_MOST * p.rate, need * 1.2)));
        p.dry = -1;
        p.playing = true;
        p.fill = p.count;
      }
    }
    if (!p.playing && p.dry < 0 && p.count >= p.target) {
      p.playing = true;
      p.fill = p.count;
    }
    if (p.playing) {
      p.target -= (p.target - p.base) * Math.min(1, n / (p.outRate * TARGET_EASE_S));
      // Up to one percent fast or slow, in proportion to how far the queue is from its target: the queue as
      // averaged over a few seconds, since each poll's burst lifts it and a trim that followed those would
      // be heard as a warble.
      p.fill += (p.count - p.fill) * Math.min(1, n / (p.outRate * 4));
      var err = (p.fill - p.target) / p.target;
      var step = p.step * (1 + Math.max(-0.01, Math.min(0.01, err * 0.05)));
      for (; i < n; i++) {
        if (p.count < TAPS + 1) {
          p.playing = false;
          p.underruns++;
          p.dry = n - i;
          break;
        }
        var phase = Math.round(p.pos * PHASES) * TAPS, acc = 0, at = p.head;
        for (var t = 0; t < TAPS; t++) {
          acc += q[at] * KERNEL[phase + t];
          if (++at === cap) at = 0;
        }
        out[i] = acc;
        p.pos += step;
        while (p.pos >= 1) {
          p.pos -= 1;
          if (++p.head === cap) p.head = 0;
          p.count--;
        }
      }
    }
    for (; i < n; i++) out[i] = 0;
    return out;
  }

  function playerQueuedMs(p) {
    return Math.round(p.count * 1000 / p.rate);
  }

  return {
    AUDIO_RATE: AUDIO_RATE, AM_RATE: AM_RATE, AM_LOW: AM_LOW, AM_HIGH: AM_HIGH, RATES: RATES, USABLE: USABLE, MIN_SPAN_HZ: MIN_SPAN_HZ, CW_PITCH: CW_PITCH, CW_WIDTH: CW_WIDTH,
    AUDIO_LOW: AUDIO_LOW, AUDIO_HIGH: AUDIO_HIGH, STEPS_PER_DB: STEPS_PER_DB,
    KIND_STATUS: KIND_STATUS, KIND_ROW: KIND_ROW, KIND_AUDIO: KIND_AUDIO, STATUS_LEN: STATUS_LEN,
    ROW_HEADER: ROW_HEADER, AUDIO_HEADER: AUDIO_HEADER,
    groups: groups, groupBands: groupBands, groupOf: groupOf, groupOpens: groupOpens, sectionOpens: sectionOpens,
    channelName: channelName, edgesOf: edgesOf, parseSpots: parseSpots, setSpots: setSpots, labelsIn: labelsIn,
    parseFreq: parseFreq, bandFor: bandFor, scanNext: scanNext,
    giveUpAfter: giveUpAfter, KEPT_MOST: KEPT_MOST, keptParse: keptParse, keptFind: keptFind, keptToggle: keptToggle, keptShown: keptShown,
    sections: sections, US_PLAN: US_PLAN, planAt: planAt, planIn: planIn, modeAt: modeAt, planSection: planSection, placeView: placeView, panView: panView, zoomView: zoomView,
    reachOf: reachOf, reachOffers: reachOffers, reachView: reachView, reachHolds: reachHolds,
    requestBody: requestBody, carrierOf: carrierOf, heardBand: heardBand, tuneSteps: tuneSteps, fmtKhz: fmtKhz, fmtKhzFine: fmtKhzFine,
    dialScale: dialScale, dialDrag: dialDrag, voiceCarrier: voiceCarrier, newTracks: newTracks, trackSignals: trackSignals,
    newReader: newReader, readerQuery: readerQuery, readerSkip: readerSkip, readReply: readReply, parseStatus: parseStatus,
    newHold: newHold, holdRow: holdRow, floorOf: floorOf, findSignals: findSignals, tapTune: tapTune, bars: bars,
    bandPowerDb: bandPowerDb, rowSumGain: rowSumGain, meterDbm: meterDbm, sMeter: sMeter, meterStep: meterStep, FFT_SIZE: FFT_SIZE,
    palette: palette, colourRow: colourRow,
    ULAW: ULAW, newPlayer: newPlayer, playerMode: playerMode, playerNr: playerNr, playerFlush: playerFlush, playerPush: playerPush,
    playerPull: playerPull, playerQueuedMs: playerQueuedMs,
    TAPE_SECONDS: TAPE_SECONDS, newTape: newTape, tapeClear: tapeClear, tapePush: tapePush, tapeSeconds: tapeSeconds,
    tapeWav: tapeWav, tapeName: tapeName
  };
})();
