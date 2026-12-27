// Operate's clock (docs/architecture/webapp.md, Operate's pinned regions): the slot countdown and parity from
// this phone's clock, the band activity strip and its cues, and the slot bars.
//
// One of Operate's files (docs/architecture/webapp.md, Build: The script by area): plain globals, as helpers.js's
// are, since Operate's parts call each other throughout. Loading it only defines; opClockInit() is what ran as
// the script loaded, and app.html calls it where that was.

// ===================== Operate: countdown + parity (client clock, no wire dependency) =====================

var PASSBAND_HZ_MIN = 200, PASSBAND_HZ_MAX = 3000; // the decoder's passband

// The station's own slot: FT8's (FT4 beside it is decoded, and replied to, in FT4's own slots).
var SLOT_MS = 15000;

// Last time /api/config actually answered with real values (not a cache
// replay, not a "no reply from host" NAK -- see host_link.c's
// wait_action_reply(), which is what a dead main board looks like from here: the
// sidekick itself is fine and answers within ~5s, just saying no. Both a
// dead main board and a dead sidekick end up the same way -- lastConfigOkMs simply
// stops advancing -- so one timer covers both without needing to tell them
// apart. Read by radioLive(), applyOperateLive() (to gate the "bad" glyph
// on having ever heard a real answer) and updateLinkFreshness() below.
var lastConfigOkMs = 0;
var STALE_AFTER_MS = 12000; // >2x pollLiveStatus's 5s cadence before giving up on the last answer

// The countdown only means something once slots are actually being decoded
// -- real audio flowing (see applyOperateLive()'s audio_rx note); CAT is not
// needed to receive, and the HL2 has none -- and only while that reading is still fresh; a stale reading is
// exactly the case (radio/main board went away mid-session) that used to leave the
// countdown confidently running against nothing.
function radioLive() {
  if (lastConfigOkMs > 0 && (Date.now() - lastConfigOkMs) > STALE_AFTER_MS) {
    return false;
  }
  return yn(lastCfg.audio_rx) === 'yes';
}

// Band activity (webapp.md, The slot bar's activity trace): the main board's ACTIVITY events
// (d 8) for the slot being received: per block, about how many signals it held and which
// frequency cells held one. The cells are drawn on the bar's frequency axis, the TX cursor's, so
// the strip shows where the stations are and whether our offset sits among them. Not state: a
// reload starts from the next event.
// Above this the count flattens: signals that close merge into one (decode.md, Band activity).
var ACTIVITY_COUNT_CAP = 30;
// The span the label and the strip read, inside every signal's in both modes: from 0.8 s (they
// start at 0.5 s) to 70% of the slot (FT8 signals end at 13.1 s of 15, FT4's at 5.5 s of 7.5).
var ACTIVITY_LABEL_FROM_MS = 800, ACTIVITY_LABEL_TO = 0.7;
// The QMX's own noise reads 1 or 2 with the antenna off (2026-10-27): that and less is Quiet.
var ACTIVITY_QUIET_MAX = 2;
// The weakest signal the count sees, in the SNR the decode rows show (dB in 2500 Hz): a bin counts at
// FT8_ACTIVITY_THRESHOLD_CODES, 10 dB, over its block's median, and 10 dB in a 6.25 Hz bin is about
// -16 dB in 2500 Hz (ft8_block_activity.h; test_band_activity.js holds the two together). Said on the
// label, since most of a weak band's decodes are under it and the count then reads well below them.
var ACTIVITY_MIN_SNR_DB = -16;
// A strip cell held less of the slot than this is noise, not drawn: noise lights a cell and its
// neighbours a few percent of blocks, a decoded station 56% or more.
var ACTIVITY_STRIP_MIN = 0.2;
// The clock cue: this many signals or more in a received slot, and decodes of
// a quarter of them or fewer, in two received slots running. A real band decoded 0.6 to 1.2 of
// its signals on 20 m and 40 m (2026-10-27); a clock 1.6 s off decoded 0 to 2 of about 20.
var CLOCK_CUE_MIN_SIGNALS = 8, CLOCK_CUE_SLOTS = 2;
// act: the slot being received (noteActivity()); done: the one before it, whose decodes are still
// arriving (noteBandEvent()); tallies: the newest received slots, oldest
// first, {si, sig, dec, paused}; decodes: si -> decodes heard for it; paused: si -> true when the
// main board did not decode it (an UNDECODED event, d 9: transmitting, busy or paused).
// act is FT8's channel's activity, act4 FT4's (ACTIVITY's md); the clock cue tallies FT8's slots alone.
var band = { act: { si: 0, bm: 0, lv: [], mk: [] }, act4: { si: 0, bm: 0, lv: [], mk: [] }, tallies: [], decodes: {}, paused: {} };

// Folds one ACTIVITY event into `act`: a later slot starts over, an earlier one is dropped. Each
// block's mask (hex, wire byte order) is kept as its bytes; lo..hi is the span its cells cover.
// A new slot starts a new record. FT8's and FT4's channels each keep their own (noteBandEvent()), since an FT4
// period's index counts 7.5 s and is about twice an FT8 slot's.
function noteActivity(act, e) {
  var si = e.si | 0, v = e.v || [], m = e.m || [];
  if (si < act.si) return act;
  if (si > act.si) act = { si: si, bm: e.bm | 0, lv: [], mk: [], lo: e.lo | 0, hi: e.hi | 0 };
  for (var i = 0; i < v.length; i++) {
    act.lv[(e.b | 0) + i] = v[i] | 0;
    if (typeof m[i] !== 'string') continue;
    var bytes = [];
    for (var j = 0; j + 1 < m[i].length; j += 2) bytes.push(parseInt(m[i].substr(j, 2), 16) | 0);
    act.mk[(e.b | 0) + i] = bytes;
  }
  return act;
}

// The strip to draw `now`: one bar per frequency cell, across the bar where that frequency is on
// the TX cursor's axis (PASSBAND_HZ_MIN..MAX), x0 and x1, and as tall (h) as the share of the
// signals' span heard so far that the cell, or a cell next to it, held a signal, all 0..1. An FT8
// signal hops among 8 tones over 50 Hz, so a 28 Hz cell holds it about half the time and a steady
// station drew as two or three half-height ticks; counting the neighbours stands it full height,
// about 85 Hz wide (2026-10-27, 40 m: decodes under a tick of half height or more went from 18 of
// 29 to 27). Cells under ACTIVITY_STRIP_MIN are noise and left out. None unless `act` is the slot
// the bar shows, or before a block of that span is in.
function activityStrip(act, now, period) {
  var bars = [];
  if (!act.bm || !act.mk || act.si !== Math.floor(now / period) || !(act.hi > act.lo)) return bars;
  var first = Math.ceil(ACTIVITY_LABEL_FROM_MS / act.bm);
  var last = Math.floor(period * ACTIVITY_LABEL_TO / act.bm) - 1;
  var heard = 0, cells = 0, on = [];
  for (var k = first; k <= last && k < act.mk.length; k++) {
    var b = act.mk[k];
    if (!b) continue;
    heard++;
    cells = b.length * 8;
    var bit = function (c) { return c >= 0 && c < cells && (b[c >> 3] >> (c & 7)) & 1; };
    for (var c = 0; c < cells; c++) {
      if (bit(c - 1) || bit(c) || bit(c + 1)) on[c] = (on[c] || 0) + 1;
    }
  }
  if (!heard || !cells) return bars;
  var span = PASSBAND_HZ_MAX - PASSBAND_HZ_MIN, w = (act.hi - act.lo) / cells;
  for (var c2 = 0; c2 < on.length; c2++) {
    if (!on[c2] || on[c2] / heard < ACTIVITY_STRIP_MIN) continue;
    bars.push({ x0: (act.lo + c2 * w - PASSBAND_HZ_MIN) / span,
                x1: (act.lo + (c2 + 1) * w - PASSBAND_HZ_MIN) / span, h: on[c2] / heard });
  }
  return bars;
}

// About how many signals `act`'s slot held: the median of its blocks inside the signals' span, so
// a block between stations or one burst does not move it. Null until one of those blocks is in.
function activityCount(act, period) {
  if (!act.bm) return null;
  var v = [], first = Math.ceil(ACTIVITY_LABEL_FROM_MS / act.bm);
  var last = Math.floor(period * ACTIVITY_LABEL_TO / act.bm) - 1;
  for (var k = first; k <= last && k < act.lv.length; k++) {
    if (act.lv[k] !== undefined) v.push(act.lv[k]);
  }
  if (!v.length) return null;
  v.sort(function (a, b) { return a - b; });
  return v[Math.floor(v.length / 2)];
}

// The slot bar's text while we receive: "≈N at ≥ -16 dB", or Quiet. '' until there is a count, or
// when `act` is not the slot the bar shows.
function activityLabel(act, now, period) {
  if (act.si !== Math.floor(now / period)) return '';
  var n = activityCount(act, period);
  if (n === null) return '';
  if (n <= ACTIVITY_QUIET_MAX) return 'Quiet';
  var floor = ' at \u2265 ' + ACTIVITY_MIN_SNR_DB + ' dB';
  if (n >= ACTIVITY_COUNT_CAP) return '≈' + ACTIVITY_COUNT_CAP + '+' + floor;
  return '≈' + n + floor;
}

// The clock cue: '' or the bar's text when the newest CLOCK_CUE_SLOTS received slots each heard
// CLOCK_CUE_MIN_SIGNALS or more and decoded a quarter of them or fewer. Signals heard is what
// tells a clock from an empty band, an unplugged antenna or no audio, which also decode nothing
// (ROADMAP I15). A slot the main board did not decode (d 9) breaks the run.
// Why this slot is not decoding, for the slot bar (webapp.md, The slot bar's receive cues), from the main board's
// live status: no audio and why, the decoder not starting, an overloaded HL2. '' when none applies; the clock cue
// is the next thing to check. Radio-specific reasons come from the radio's own fields: the HL2's transport state
// (hl2=, hl2_overload=), the QMX's USB presence and CAT.
function rxCue(cfg, usb) {
  var audio = yn(cfg.audio_rx) === 'yes';
  if (String(cfg.radio) === '6') {
    var why = {
      off: 'HL2 starting', nolink: 'no Ethernet link', silent: 'HL2 not answering',
      busy: 'HL2 busy, another program has it', found: 'HL2 found, starting', lost: 'stream lost',
      listening: 'Listen has the radio'
    }[String(cfg.hl2 || 'off')];
    if (why && String(cfg.hl2) !== 'streaming') return 'No audio · ' + why;
    if (!audio) return 'No audio · HL2 starting';
  } else if (!audio) {
    if (usb && !usb.present) return 'No audio · QMX not connected';
    if (yn(cfg.cat_ready) === 'yes') return 'No audio · QMX audio down';
    // No CAT and no audio. "Connecting" only when the main board has said a device is there. It
    // reports the USB port when it changes, so after a sidekick restart nothing is known of it
    // (usb is null): the radio bar reads No radio then (radioChipState()), and this says the same,
    // not "connecting" with nothing attached (bench, 2026-11-15).
    return usb && usb.present ? 'No audio · QMX connecting' : 'No audio · QMX not connected';
  }
  if (yn(cfg.decode_failed) === 'yes') return 'Not decoding · decoder could not start';
  if (yn(cfg.hl2_overload) === 'yes') return 'Overload · ADC clipping';
  return '';
}

function clockCue(tallies) {
  if (tallies.length < CLOCK_CUE_SLOTS) return '';
  var run = tallies.slice(-CLOCK_CUE_SLOTS);
  for (var i = 0; i < run.length; i++) {
    var t = run[i];
    if (t.paused || t.sig < CLOCK_CUE_MIN_SIGNALS || t.dec * 4 > t.sig) return '';
  }
  var last = run[run.length - 1];
  return 'Clock? ' + last.dec + ' decoded of ≈' + last.sig + ' signals';
}

// Closes the received slot `act` held, with the decodes counted for it. A slot with no count (we sent
// in it) is not a received slot and is left out.
function tallySlot(tallies, act, period, decodes, paused) {
  var n = activityCount(act, period);
  if (n === null) return tallies;
  tallies = tallies.concat([{ si: act.si, sig: n, dec: decodes[act.si] || 0, paused: !!paused[act.si] }]);
  return tallies.slice(-4);
}

// Folds one event into `st` (the shape of `band`): an FT8 decode counts toward its slot, an UNDECODED
// event (d 9) marks one the main board did not decode, and an ACTIVITY event from a later slot closes the
// slot two before it (tallySlot()), not the one that just ended: that one's decodes and UNDECODED come after
// the next slot's first activity, up to 3 s into it on an HL2 listening to four channels, and closed at once
// every slot counted 0 decodes and a busy band cued "Clock?" (2026-12-20). With `own` (barChannels()), act, act4 and the tally are those channels' alone, so a
// second band's activity and decodes do not count as the first's; without it, every event's. Activity is FT8's slots: an FT4 decode or UNDECODED (sl 75) counts toward
// none. Not decoded is not a failed decode: a slot deaf by overlap, such as one an FT4 transmission fell
// in, still heard signals, and counted as failed an FT4 QSO cued "Clock?" every slot (2026-11-08); so does
// a slot whose decode found the decoder still busy (why 2), which the PAUSED and SKIP lines read before
// did not cover.
function noteBandEvent(st, e, period, own) {
  if (e.d === 8) {
    // Every channel's own record, by its place in the list: a band's column draws its channels' (colBarsModel()).
    // A place in the list that changes mode starts again: an FT4 period's number is twice an FT8 slot's, so a
    // record kept from FT4 would take every FT8 event after it for an older one and the bar would stay empty.
    st.byCh = st.byCh || {};
    var kept = st.byCh[e.ch | 0];
    if (!kept || kept.md !== (e.md | 0)) kept = { si: 0, bm: 0, lv: [], mk: [] };
    kept = noteActivity(kept, e);
    kept.md = e.md | 0;
    st.byCh[e.ch | 0] = kept;
    // act and act4, and the clock cue's tally, are the top bars' channels' alone.
    if (own && (e.ch | 0) !== (e.md === 1 ? own.ft4 : own.ft8)) return st;
  }
  if (e.d === 1 && e.si && e.sl !== 75) {
    // Another band's decodes are not this band's signals decoded.
    if (own && own.dial && e.fq && Math.abs(e.fq - own.dial) >= 1) return st;
    st.decodes[e.si] = (st.decodes[e.si] || 0) + 1;
  } else if (e.d === 9 && e.si && e.sl !== 75) {
    st.paused[e.si] = true;
  } else if (e.d === 8 && e.md === 1) {
    st.act4 = noteActivity(st.act4 || { si: 0, bm: 0, lv: [], mk: [] }, e);  // FT4's channel: its own record
  } else if (e.d === 8) {
    if ((e.si | 0) > st.act.si && st.act.si) {
      if (st.done) st.tallies = tallySlot(st.tallies, st.done, period, st.decodes, st.paused);
      st.done = st.act;
      // Older slots are done with; the ended slot's, still arriving, and this one's stay.
      [st.decodes, st.paused].forEach(function (m) {
        Object.keys(m).forEach(function (k) { if (+k < st.done.si) delete m[k]; });
      });
    }
    st.act = noteActivity(st.act, e);
  }
  return st;
}
// The channels the top bars draw and the clock cue tallies: the first FT8 channel listened to, or the one on its band's
// standard dial where that is listened to too, as the main board steps its clock by (station_lead_channel()), and the
// first FT4; each by its place in the list (ACTIVITY's ch), and the FT8 one's dial in Hz. Pure.
function barChannels(cfg) {
  var list = listenedChannels(cfg), out = { ft8: -1, ft4: -1, dial: 0 };
  list.forEach(function (c, i) {
    var lead = out.ft8 < 0 || (c.band && c.band === list[out.ft8].band && c.khz === c.band.ft8);
    if (c.mode === 'FT8' && lead) { out.ft8 = i; out.dial = c.dial_hz; }
    if (c.mode === 'FT4' && out.ft4 < 0) out.ft4 = i;
  });
  return out;
}

// canvas: an element, or the id of one.
function drawActivity(bars, canvas) {
  var c = canvas && canvas.getContext ? canvas : document.getElementById(canvas || 'opSlotBarAct');
  var dpr = window.devicePixelRatio || 1;
  var w = Math.round(c.clientWidth * dpr), h = Math.round(c.clientHeight * dpr);
  if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
  var g = c.getContext('2d');
  g.clearRect(0, 0, w, h);
  g.fillStyle = 'rgba(255,255,255,.8)';
  for (var i = 0; i < bars.length; i++) {
    // Edges rounded, not each width: translucent bars that overlap by a pixel draw a seam.
    var b = bars[i], bh = Math.round(b.h * h), xa = Math.round(b.x0 * w);
    if (bh > 0) g.fillRect(xa, h - bh, Math.max(1, Math.round(b.x1 * w) - xa), bh);
  }
}

// The slot bars (webapp.md, Operate's pinned regions): one per mode listened to, FT8's then FT4's, each over its
// own mode's slot, FT8's 15 s or FT4's 7.5 s, with its own parity; one before the first config, FT8's. A bar is armed
// while the TX that goes next is in its mode (SLOT_STATE's md, its hz 0 with nothing armed). While we are keyed,
// txMode says whose bar is on air: 'FT8' or 'FT4' (txModeOf()); null when the mode is not known yet, as for the
// moment a new CQ keys before its queue entry and SLOT_STATE arrive, and then no bar (bench, 2026-11-21: FT8's went
// red for 0.8 s under an FT4 CQ); undefined for Tune and a sweep, which have no mode and key the armed bar or the
// first. Every other bar is muted while one is on air, and to the end of each of its slots that transmission touched
// (muteUntil, by mode: slotMuteUntil()): the radio is half-duplex, and the decoder skips each slot our transmission
// overlaps (decode.md, Deaf by overlap), so an FT4 transmission costs the whole FT8 slot it falls in. Pure:
// webapp/tests/test_cq_row.js runs it.
function slotBarsModel(cfg, state, onAir, now, muteUntil, txMode) {
  // A bar per mode listened to, on any band: two bands' FT8 share FT8's slots.
  var heard = listenedChannels(cfg).map(function (c) { return c.mode; });
  var modes = ['FT8', 'FT4'].filter(function (m) { return heard.indexOf(m) >= 0; });
  if (!modes.length) modes = ['FT8'];
  var armed = state && state.hz > 0 ? (state.md === 1 ? 'FT4' : 'FT8') : null;
  return modes.map(function (mode, i) {
    var period = mode === 'FT4' ? 7500 : SLOT_MS;
    var mine = txMode ? txMode === mode : txMode === null ? false : armed ? armed === mode : i === 0;
    var keyed = !!onAir && txMode !== null;
    return { mode: mode, period: period, frac: (now % period) / period, parity: Math.floor(now / period) % 2,
             armed: armed === mode, onAir: !!onAir && mine,
             muted: !(onAir && mine) && (keyed || now < ((muteUntil && muteUntil[mode]) || 0)) };
  });
}

// Carries the mute forward: while a bar is on air, every other bar's mode is muted to the end of its slot then. Called
// on each render, a transmission that runs into a second slot of the other mode extends it. keyedAt, when the TX has a
// mode, caps "then" at where that transmission ends in its own slot (FT8 13.14 s, FT4 5.54 s: tx_timing.h), since the
// page hears that it unkeyed up to 2 s late (bench, 2026-11-21: an FT8 reply muted a third FT4 period). Pure.
function slotMuteUntil(bars, now, muteUntil, keyedAt) {
  var out = Object.assign({}, muteUntil);
  var air = bars.filter(function (b) { return b.onAir; })[0];
  if (!air) return out;
  var at = now;
  if (keyedAt > 0) {
    var s0 = Math.floor(keyedAt / air.period) * air.period;
    at = Math.min(now, s0 + (air.mode === 'FT4' ? 5540 : 13140));
  }
  bars.forEach(function (b) {
    if (b.onAir) return;
    var end = (Math.floor(at / b.period) + 1) * b.period;
    if (!(out[b.mode] >= end)) out[b.mode] = end;
  });
  return out;
}
var slotMuted = {}; // slotMuteUntil()'s last, by mode

// The mode of what we are sending: the TX status's channel's, as the station names it (hud.mode with a dial), else
// SLOT_STATE's armed mode; null when neither says. Pure.
function txModeOf(hud, state) {
  if (hud && hud.dial_hz) return hud.mode === 1 ? 'FT4' : 'FT8';
  return state && state.hz > 0 ? (state.md === 1 ? 'FT4' : 'FT8') : null;
}

// The element ids of the first bar and the second.
var SLOT_BAR_IDS = [
  { chan: 'opSlotChan', bar: 'opSlotBar', tag: 'opParity', fill: 'opSlotBarFill', act: 'opSlotBarAct', cur: 'opSlotBarCursor', text: 'opSlotText' },
  { chan: 'opSlotChan4', bar: 'opSlotBar4', tag: 'opParity4', fill: 'opSlotBarFill4', act: 'opSlotBarAct4', cur: 'opSlotBarCursor4', text: 'opSlotText4' }
];

// Drives the slot bars (slotBarsModel()), one per channel listened to: each fills left-to-right over its own
// channel's slot (fraction elapsed, not remaining), its E or O at its left, its band activity rising from its floor
// while we receive. The bar of the TX that goes next carries the cursor at its offset, and while it transmits turns
// red with the readout inside (txReadout()), amber when TX is halted or a keyed slot sends no RF. A receive cue
// (rxCue(), clockCue()) is the first bar's. While one bar transmits, and to the end of each slot of the other's it
// touched, the other reads "RX muted" over grey stripes.
function renderCountdown() {
  // No word from the main board: the radio bar says so, and the bar has nothing to say. With word but no audio,
  // the bar still counts the slot and says why (rxCue()).
  var live = radioLive();
  var now = Date.now();
  var stale = !live && (!lastConfigOkMs || now - lastConfigOkMs > STALE_AFTER_MS);
  var onAir = txHud && txHud.active && !txHud.nk;
  var readout = onAir && !txHud.aborted
    ? txReadout(txHud, yn(lastCfg.tune) === 'yes' || txHud.x === 'TUNE', now - txKeyedAt, lastCfg.radio_tune_pct) : null;
  // An SWR sweep keys the radio with no TX status: the top of every tab says so in the colours of
  // a transmission. A tap on its row goes to Operate (slotRowTap()), where the radio bar has Stop sweep
  // and opens the sweep page.
  var modeless = !onAir || yn(lastCfg.tune) === 'yes' || txHud.x === 'TUNE';
  if (!onAir && yn(lastCfg.swr_sweep) === 'yes') {
    onAir = true;
    readout = { text: 'SWR sweep running', dead: false };
  }
  var cue = readout || onAir ? '' : rxCue(lastCfg, usbState) || (live ? clockCue(band.tallies) : '');
  var bars = [{ mode: 'FT8', blank: true }];
  if (!stale) {
    var txMode = modeless ? undefined : txModeOf(txHud, slotState);
    bars = slotBarsModel(lastCfg, slotState, onAir, now, slotMuted, txMode);
    slotMuted = slotMuteUntil(bars, now, slotMuted, txMode ? txKeyedAt : 0);
  }
  // On Operate the bars, or the ring beside Rows, which is there once a decode is listed; on every other tab the
  // ring's own row (body.on-operate), whatever Rows' switch says.
  var ringHere = !document.getElementById('dvBar').hidden;
  var busy = onAir || bars.some(function (b) { return !!b.muted; });
  var barsShown = slotBarsShown(showSlotBars, cue, busy, ringHere);
  applySlotBarsShown(barsShown);
  var ring = slotRingModel(bars, readout, !!(txHud && txHud.aborted), cue);
  document.getElementById('dvRing').hidden = barsShown;
  if (!barsShown) paintSlotRing('dvRing', ring);
  paintSlotRing('opRing', ring);
  document.getElementById('opRingRow').className = ring.air;
  var hz = slotState && slotState.hz;
  var cursorAt = typeof hz === 'number' && hz >= PASSBAND_HZ_MIN && hz <= PASSBAND_HZ_MAX
    ? (((hz - PASSBAND_HZ_MIN) / (PASSBAND_HZ_MAX - PASSBAND_HZ_MIN)) * 100).toFixed(2) + '%' : null;
  SLOT_BAR_IDS.forEach(function (ids, i) {
    var bar = bars[i];
    document.getElementById(ids.chan).hidden = !bar;
    if (!bar) return;
    var fill = document.getElementById(ids.fill), cursor = document.getElementById(ids.cur);
    var tag = document.getElementById(ids.tag), text = document.getElementById(ids.text);
    document.getElementById(ids.bar).classList.toggle('muted', !!bar.muted);
    if (bar.blank) {
      fill.style.width = '0%';
      fill.className = 'slotfill';
      cursor.hidden = true;
      drawActivity([], ids.act);
      text.textContent = '';
      tag.textContent = '';
      tag.className = 'slotpar';
      return;
    }
    var act = bar.mode === 'FT4' ? band.act4 : band.act;
    var myCue = i === 0 ? cue : '';
    text.textContent = bar.onAir ? (readout ? readout.text : '') : bar.muted ? 'RX muted' :
      myCue || (live ? activityLabel(act, now, bar.period) : '');
    text.className = 'slottext' + (bar.muted ? ' muted' : myCue && !bar.onAir ? ' warn' : '');
    fill.style.width = (bar.frac * 100).toFixed(1) + '%';
    fill.className = 'slotfill' + (bar.onAir && txHud && txHud.aborted ? ' halt' : bar.onAir && readout && readout.dead ? ' dead' :
                                   bar.onAir ? ' tx' : '');
    drawActivity(bar.onAir || bar.muted || !live ? [] : activityStrip(act, now, bar.period), ids.act);
    tag.textContent = bar.parity ? 'O' : 'E';
    tag.className = 'slotpar' + (bar.onAir && !(txHud && txHud.aborted) ? ' tx' : '');
    tag.setAttribute('aria-label', (bars.length > 1 ? bar.mode + ' ' : '') + (bar.parity ? 'Odd' : 'Even') +
                     (bar.mode === 'FT4' ? ' period' : ' slot'));
    // The cursor is our TX offset: on the bar of the TX that goes next, or the first with nothing of a mode armed.
    var showCur = cursorAt && (bar.armed || (bars.every(function (b) { return !b.armed; }) && i === 0));
    cursor.hidden = !showCur;
    if (showCur) cursor.style.left = cursorAt;
  });
  renderColHeads(bars, now, live, onAir, readout, cue);
}

// Operate's panes (webapp.md, Operate's panes): side by side, columns of decodes, each holding the channels it is
// given, then at most one list of QSOs and at most one map, in the order they were added. `fit` is how many of the page's columns the screen fits; `custom` is the
// operator's own arrangement, [{ kind: 'decodes', keys } | { kind: 'qsos' } | { kind: 'map' }] with a channel's key from chanKey(), or
// null before they have made one. With none it is automatic: a column per band when two to PANES_MOST bands are
// listened to and all fit, else one column. With one, each column holds the channels listened to among its keys, a
// channel in no column is the first's (nothing heard is ever in no column), a column left with none is gone, and
// panes the screen does not fit are let go from the right, their channels the first's. Returns { panes, multi,
// map, qsos, qsoFirst (the QSOs are next to the columns), canAdd }: each decodes pane { kind, channels, keys, groups (its channels by band, as channelGroups()) };
// `multi` when the list is drawn in columns; `canAdd` when the screen fits one more. Pure.
var DECODE_COL_REM = 26;   // one of the page's columns; app.html's @media says twice it
var PANES_MOST = 4;
function chanKey(c) { return c.mode + '@' + c.dial_hz; }
function paneGroups(cfg, channels) {
  return BANDS.filter(function (b) { return channels.some(function (c) { return c.band === b; }); }).map(function (b) {
    return { band: b, rxOnly: bandRxOnly(cfg, b.i), channels: channels.filter(function (c) { return c.band === b; }).sort(channelOrder) };
  });
}
function paneLayout(cfg, fit, custom) {
  var list = listenedChannels(cfg), auto = channelGroups(cfg), most = Math.max(1, Math.min(fit, PANES_MOST));
  var panes = [], taken = {};
  if (!custom || !custom.length || custom[0].kind !== 'decodes') {
    if (auto.length >= 2 && auto.length <= most) auto.forEach(function (g) { panes.push({ kind: 'decodes', channels: g.channels.slice() }); });
    else panes.push({ kind: 'decodes', channels: list.slice() });
  } else {
    custom.forEach(function (p, i) {
      if (panes.length >= most) return;
      if (p.kind !== 'decodes') { if (!panes.some(function (q) { return q.kind === p.kind; })) panes.push({ kind: p.kind }); return; }
      var mine = list.filter(function (c) { return p.keys.indexOf(chanKey(c)) >= 0 && !taken[chanKey(c)]; });
      if (!i || mine.length) { mine.forEach(function (c) { taken[chanKey(c)] = 1; }); panes.push({ kind: 'decodes', channels: mine }); }
    });
    panes[0].channels = panes[0].channels.concat(list.filter(function (c) { return !taken[chanKey(c)]; }));
  }
  var decodes = panes.filter(function (p) { return p.kind === 'decodes'; });
  decodes.forEach(function (p) { p.keys = p.channels.map(chanKey); p.groups = paneGroups(cfg, p.channels); });
  return { panes: panes, decodes: decodes, multi: panes.length > 1,
           map: panes.some(function (p) { return p.kind === 'map'; }), qsos: panes.some(function (p) { return p.kind === 'qsos'; }),
           qsoFirst: (panes[decodes.length] || {}).kind === 'qsos',
           canAdd: panes.length < most && (list.length > 0) };
}
// The arrangement as the operator would have made it by hand: what a change to it starts from.
function paneCustomOf(layout) {
  return layout.panes.map(function (p) { return p.kind !== 'decodes' ? { kind: p.kind } : { kind: 'decodes', keys: p.keys.slice() }; });
}
// That arrangement with decodes pane `idx` (among the decodes panes; -1 a new one, the last of the columns)
// given `keys`, which every other column gives up. A column but the first given none is closed.
function paneSetKeys(custom, idx, keys) {
  var out = custom.map(function (p) {
    return p.kind !== 'decodes' ? p : { kind: 'decodes', keys: p.keys.filter(function (k) { return keys.indexOf(k) < 0; }) };
  });
  var cols = out.filter(function (p) { return p.kind === 'decodes'; });
  if (idx >= 0 && cols[idx]) cols[idx].keys = keys.slice();
  else if (keys.length) {
    var at = out.findIndex(function (p) { return p.kind !== 'decodes'; });
    out.splice(at < 0 ? out.length : at, 0, { kind: 'decodes', keys: keys.slice() });
  }
  return out.filter(function (p, i) { return p.kind !== 'decodes' || !i || p.keys.length; });
}
// That arrangement with a pane of `kind` ('qsos' or 'map') added, at the right: the two sit in the order they were
// added, so closing one and adding it again swaps them.
function paneWith(custom, kind) {
  return custom.filter(function (p) { return p.kind !== kind; }).concat([{ kind: kind }]);
}
// The column an entry of the list goes in, among the decodes panes: a slot in its channel's (its mode and dial),
// what we sent in the column holding the dial it went out on (`fq`); failing that the first column with its band,
// and failing that the first. Pure.
function paneOfEntry(entry, decodes) {
  var mode = '', hz = 0, band = '';
  if (entry.slot) { mode = entry.slot.lenMs === 7500 ? 'FT4' : entry.slot.lenMs === 15000 ? 'FT8' : ''; hz = Math.round(parseFloat(entry.slot.freqKhz) * 1000) || 0; band = slotBandName(entry.slot); }
  else if (entry.sent && entry.sent.fq) { mode = entry.sent.md || ''; hz = entry.sent.fq; var b = bandForKhz(hz / 1000); band = b ? b.name : ''; }
  var i, hit = function (test) { for (i = 0; i < decodes.length; i++) if (decodes[i].channels.some(test)) return i; return -1; };
  var at = hz ? hit(function (c) { return c.dial_hz === hz && (!mode || c.mode === mode); }) : -1;
  if (at < 0 && hz) at = hit(function (c) { return c.dial_hz === hz; });
  if (at < 0 && band) at = hit(function (c) { return c.band && c.band.name === band; });
  return at < 0 ? 0 : at;
}
// Whether the slot bars show: always with Rows' switch on (`pref`); with it off, for a receive cue, whose text the
// ring has no room for, and for a transmission, a sweep or a slot one muted (`busy`) only where the ring is not there
// to say it (`ring`: the Decodes bar shown), so a transmission moves nothing. Operate's alone: every other tab has
// the ring's row. Pure.
function slotBarsShown(pref, cue, busy, ring) {
  return !!pref || !!cue || (!!busy && !ring);
}
// The ring, beside Rows while the slot bars are off (webapp.md, Decode sort and filter) and the top row of every
// tab but Operate (Operate's pinned regions): a ring per mode listened to,
// FT8's outside and FT4's inside, each sweeping over its own slot, from slotBarsModel()'s bars; red while its mode is
// on the air (amber when that transmission is halted or sends no RF), grey while its slot is muted. The text is the
// readout, cut to what fits beside the pills: "4.9 W · 1.30" for "4.9 W · SWR 1.30", or while we receive the cue;
// `say` is the whole of it, for a screen reader. `air` is the state of the ring on the air, '' with none: the top
// row's colour. Pure: webapp/tests/test_band_columns.js runs it.
function slotRingModel(bars, readout, halted, cue) {
  var air = bars.some(function (b) { return b.onAir; });
  var airState = !air ? '' : halted ? 'halt' : readout && readout.dead ? 'dead' : 'tx';
  var full = air ? (readout ? readout.text : '') : cue || '';
  var text = /^SWR sweep/.test(full) ? 'Sweep' : full.replace(' \u00b7 SWR ', ' \u00b7 ');
  return {
    rings: bars.slice(0, 2).map(function (b) {
      return { mode: b.mode, frac: b.blank ? 0 : b.frac,
               state: b.blank ? 'rx' : b.onAir ? airState : b.muted ? 'muted' : 'rx' };
    }),
    text: text,
    air: airState,
    say: bars.map(function (b) {
      return b.mode + (b.blank ? '' : b.onAir ? ' transmitting' : b.muted ? ' RX muted' : b.parity ? ' odd' : ' even');
    }).join(', ') + (full ? '. ' + full : '')
  };
}
// Draws it into the ring `id`, whose parts are named for it: dvRing beside Rows, opRing on the other tabs' top row.
function paintSlotRing(id, m) {
  ['A', 'B'].forEach(function (part, i) {
    var c = document.getElementById(id + part), r = m.rings[i];
    c.parentNode.style.display = r ? '' : 'none';
    if (!r) return;
    c.setAttribute('class', 'rp ' + r.state);
    c.style.strokeDasharray = (r.frac * 100).toFixed(1) + ' 100';
  });
  var text = document.getElementById(id + 'Text');
  if (text.textContent !== m.text) text.textContent = m.text;
  document.getElementById(id).setAttribute('aria-label', m.say);
}
// Sets body.nobars from it, and the heights the page is laid out by when it changes.
function applySlotBarsShown(shown) {
  if (document.body.classList.contains('nobars') === !shown) return;
  document.body.classList.toggle('nobars', !shown);
  measureColHeads();
  layoutDock();
}
function measureColHeads() {
  var el = document.getElementById('opColHeads');
  document.documentElement.style.setProperty('--colhead-h', el.hidden ? '0px' : el.offsetHeight + 'px');
}

// The bands that each get a row of slot bars of their own (colBarsModel()): every band, once more than one is
// listened to, whatever the screen's width; else null, and the top row's bars are the only ones. Pure.
function bandHeads(cfg) {
  var groups = channelGroups(cfg);
  return groups.length > 1 ? groups : null;
}
// This browser's arrangement, kept only while the page is open (maintainer, 2026-12-25: bands change, and setting
// the big view up is part of sitting down): null until the operator makes one.
var paneCustom = null;
var paneLastClosed = [];   // the channels of the column closed last: a column added next starts with them ticked
function paneFitNow() {
  var fit = PANES_MOST;
  while (fit > 1 && !window.matchMedia('(min-width: ' + fit * DECODE_COL_REM + 'rem)').matches) fit--;
  return fit;
}
function paneNow() { return paneLayout(lastCfg, paneFitNow(), paneCustom); }
// The decodes panes when the list is drawn in columns, else null and it is one column.
function decodeColsNow() {
  var l = paneNow();
  return l.multi ? l.decodes : null;
}

// Each column's own slot bars, a bar per channel of its band: `bars` is slotBarsModel()'s, whose timing, parity and
// mute each channel takes from its mode's. A channel is on air when its mode's bar is and the TX status names its
// dial (txDial, 0 when it names none: Tune and a sweep key the first transmit channel's bar, as the top row keys the
// first bar); every other channel is muted meanwhile. Its text is its mode and its count, the readout while it
// transmits, or the receive cue on the first bar. Pure: webapp/tests/test_band_columns.js runs it.
function colBarsModel(groups, list, bars, txDial, byCh, now, live, readoutText, cue) {
  var anyAir = bars.some(function (b) { return b.onAir; });
  var seen = 0, aired = false;
  return groups.map(function (g) {
    return { band: g.band.name, rxOnly: !!g.rxOnly, bars: g.channels.map(function (c) {
      var bar = bars.filter(function (b) { return b.mode === c.mode; })[0] || { blank: true };
      var ch = -1;
      list.forEach(function (l, i) { if (l.mode === c.mode && l.dial_hz === c.dial_hz) ch = i; });
      var onAir = !!bar.onAir && !aired && (txDial ? txDial === c.dial_hz : !g.rxOnly);
      if (onAir) aired = true;
      var muted = !onAir && (anyAir || !!bar.muted);
      var act = (byCh && byCh[ch]) || { si: 0, bm: 0, lv: [], mk: [] };
      var n = !bar.blank && act.si === Math.floor(now / bar.period) ? activityCount(act, bar.period) : null;
      var myCue = seen++ === 0 && !anyAir ? cue : '';
      var text = bar.blank ? '' : onAir ? c.mode + (readoutText ? ' ' + readoutText : '') : muted ? c.mode + ' RX muted' :
        myCue ? myCue : c.mode + (!live || n === null ? '' : n <= ACTIVITY_QUIET_MAX ? ' quiet' :
                                  ' \u2248' + (n >= ACTIVITY_COUNT_CAP ? ACTIVITY_COUNT_CAP + '+' : n));
      return { ch: ch, mode: c.mode, dial_hz: c.dial_hz, blank: !!bar.blank, frac: bar.frac || 0, parity: bar.parity | 0,
               onAir: onAir, muted: muted, warn: !!myCue && !onAir && !muted, text: text,
               strip: bar.blank || onAir || muted || !live ? [] : activityStrip(act, now, bar.period) };
    }) };
  });
}

// Draws the slot bars into #opColHeads, built again only when the bands, their channels or the panes change: a row
// per channel. With the list in columns (body.dcols, --dcols of them) each column's channels are over it, under
// its two buttons; else every band's stacked, once more than one band is listened to (body.heads).
var colHeadsKey = '';
function colHeadHtml(g) {
  // A row a channel, each with its band's name: a bar the full width draws its strip at twice a shared row's.
  return '<div class=colhead data-band="' + esc(g.band.name) + '">' + g.channels.map(function () {
    return '<div class=colrow><b>' + esc(g.band.name) + '</b>' + (g.rxOnly ? '<span class=colrx>RX only</span>' : '') +
      '<span class=slotpar></span><div class="slotbar colbar"><div class=slotfill></div>' +
      '<canvas class=slotact aria-hidden=true></canvas><span class=slottext></span></div></div>';
  }).join('') + '</div>';
}
function renderColHeads(bars, now, live, onAir, readout, cue) {
  var el = document.getElementById('opColHeads');
  var layout = paneNow(), cols = layout.multi;
  var groups = cols ? [].concat.apply([], layout.decodes.map(function (p) { return p.groups; })) : bandHeads(lastCfg) || [];
  document.body.classList.toggle('heads', cols || groups.length > 0);
  document.body.classList.toggle('dcols', cols);
  document.body.classList.toggle('pmap', layout.map);
  document.body.classList.toggle('pqso', layout.qsos);
  document.body.classList.toggle('pqfirst', layout.qsoFirst);
  document.body.classList.toggle('pside', layout.map || layout.qsos);
  if (cols) document.body.style.setProperty('--dcols', layout.decodes.length);
  var key = (cols ? 'c' : 's') + (layout.map ? 'm' : '') + (layout.qsos ? (layout.qsoFirst ? 'Q' : 'q') : '') + (layout.canAdd ? '+|' : '|') +
    (cols ? layout.decodes : [{ groups: groups }]).map(function (p) {
      return p.groups.map(function (g) {
        return g.band.name + (g.rxOnly ? 'r' : '') + ':' + g.channels.map(function (c) { return c.mode + c.dial_hz; }).join(',');
      }).join('|');
    }).join('/');
  if (key !== colHeadsKey) {
    // Whether one more pane fits (the plus) changes the heads' chrome and nothing in the list: no redraw of it.
    // The first config reply turns the plus on, and a forced redraw there cut short a settle already waiting.
    var listSame = key.replace('+|', '|') === colHeadsKey.replace('+|', '|');
    colHeadsKey = key;
    el.hidden = !cols && !groups.length;
    el.innerHTML = !cols ? groups.map(colHeadHtml).join('') : layout.decodes.map(function (p, i) {
      // One column beside a map or the QSOs holds every channel: nothing to choose.
      return '<div class=colgroup>' + (layout.decodes.length < 2 ? '' :
        '<div class=colctl><button type=button data-pane-chan=' + i + '>Channels</button>' +
        (i ? '<button type=button data-pane-close=' + i + '>Close</button>' : '') + '</div>') +
        p.groups.map(colHeadHtml).join('') + '</div>';
    }).join('');
    measureColHeads();
    paneChrome(layout);
    if (!listSame) renderDecodes(true);  // the list is one column or several, and its slots' headers sit under the heads
  }
  if (!groups.length) return;
  var tune = yn(lastCfg.tune) === 'yes' || (txHud && txHud.x === 'TUNE');
  var txDial = onAir && txHud && !tune ? txHud.dial_hz | 0 : 0;
  var halted = !!(txHud && txHud.aborted), dead = !!(readout && readout.dead);
  var model = colBarsModel(groups, listenedChannels(lastCfg), bars, txDial, band.byCh, now, live, readout ? readout.text : '', cue);
  var heads = el.querySelectorAll('.colhead');
  model.forEach(function (col, i) {
    var tags = heads[i].querySelectorAll('.slotpar'), nodes = heads[i].querySelectorAll('.colbar');
    col.bars.forEach(function (b, k) {
      var node = nodes[k], fill = node.querySelector('.slotfill'), text = node.querySelector('.slottext');
      node.classList.toggle('muted', b.muted);
      fill.style.width = (b.frac * 100).toFixed(1) + '%';
      fill.className = 'slotfill' + (!b.onAir ? '' : halted ? ' halt' : dead ? ' dead' : ' tx');
      text.textContent = b.text;
      text.className = 'slottext' + (b.muted ? ' muted' : b.warn ? ' warn' : '');
      drawActivity(b.strip, node.querySelector('canvas'));
      tags[k].textContent = b.blank ? '' : b.parity ? 'O' : 'E';
      tags[k].className = 'slotpar' + (b.onAir && !halted ? ' tx' : '');
      tags[k].setAttribute('aria-label', col.band + ' ' + b.mode + ' ' + (b.parity ? 'Odd' : 'Even') + (b.mode === 'FT4' ? ' period' : ' slot'));
    });
  });
}

// ---- Operate's panes: the plus, its menu, a column's channels, and the QSOs and the map beside the decodes ----
// The plus shows where one more pane fits; the map's own markup (#view-map's) sits in #opMapPane while a map pane
// is open and Operate shows, and back in its tab otherwise: there is one map, wherever it is. The QSOs tab's list
// (#logBody) goes to #opQsoPane and back the same way.
function paneChrome(layout) {
  layout = layout || paneNow();
  var add = document.getElementById('paneAdd');
  add.hidden = !layout.canAdd || layout.map || layout.qsos;
  // One plus: in the strip of the pane next to the columns.
  document.getElementById('paneAddQso').hidden = !layout.canAdd || (layout.map && !layout.qsoFirst);
  document.getElementById('paneAddMap').hidden = !layout.canAdd || layout.qsoFirst;
  // Beside the columns, outside the page's width: placed by the window, since the views' track clips what is past it.
  if (!add.hidden) add.style.top = Math.round(document.getElementById('viewport').getBoundingClientRect().top + 8) + 'px';
  if (!layout.canAdd && !layout.decodes[1] && !layout.map && !layout.qsos) panePopHide();   // the screen narrowed under an open menu
  paneQsoPlace();
  if (!paneMapPlace() && layout.map) mapRedraw();   // its room changes with the columns beside it
}
function paneMapPlace(view) {
  var pane = document.getElementById('opMapPane'), box = document.getElementById('paneMapBox'), tab = document.getElementById('view-map');
  var want = (view || currentView) === 'operate' && paneNow().map, from = want ? tab : box, to = want ? box : tab;
  if (pane.hidden === !want && !from.firstElementChild) return;   // already where it belongs
  pane.hidden = !want;
  while (from.firstElementChild) to.appendChild(from.firstElementChild);
  if (want) mapShown(); else mapRedraw();
  return true;
}
function paneQsoPlace(view) {
  var pane = document.getElementById('opQsoPane'), box = document.getElementById('paneQsoBox'), tab = document.getElementById('view-log');
  var body = document.getElementById('logBody');
  var want = (view || currentView) === 'operate' && paneNow().qsos, to = want ? box : tab;
  if (pane.hidden === !want && body.parentNode === to) return;   // already where it belongs
  pane.hidden = !want;
  to.appendChild(body);
  if (want) LogUi.logShown();
}
function paneApply(custom) {
  paneCustom = custom;
  colHeadsKey = '';
  renderCountdown();
}
function panePopHide() { document.getElementById('panePop').hidden = true; }
// `anchor`: the button the menu opens under, its left edge on the button's, kept inside the page; null for its own
// place at the top right (the plus beside the last column is there, and as tall as the list); left out, it stays
// where it is, as one menu follows another.
function panePopShow(html, anchor) {
  var pop = document.getElementById('panePop');
  pop.innerHTML = html;
  pop.hidden = false;
  if (anchor === undefined) return;
  pop.style.left = pop.style.right = pop.style.top = '';
  if (!anchor) return;
  var v = document.getElementById('viewport').getBoundingClientRect(), a = anchor.getBoundingClientRect();
  pop.style.left = Math.max(8, Math.min(a.left - v.left, v.width - pop.offsetWidth - 8)) + 'px';
  pop.style.right = 'auto';
  pop.style.top = Math.round(a.bottom - v.top + 6) + 'px';
}
function paneAddTap(plus) {
  var layout = paneNow();
  panePopShow('<p class=panehd>Add beside the decodes</p>' +
    '<button type=button data-pane-new=decodes><b>Decodes</b><span>a column of the channels you choose</span></button>' +
    (layout.qsos ? '' : '<button type=button data-pane-new=qsos><b>QSOs</b><span>the log, newest first, as contacts are made</span></button>') +
    (layout.map ? '' : '<button type=button data-pane-new=map><b>Map</b><span>fills the room that is left</span></button>') +
    '<button type=button class=panecancel data-pane-cancel>Cancel</button>', plus.id === 'paneAdd' ? null : plus);
}
// The channels of decodes pane `idx`, or of a new one (-1): every channel listened to, ticked where it is this one's.
function panePick(idx, anchor) {
  var layout = paneNow(), mine = idx >= 0 ? layout.decodes[idx].keys : paneLastClosed;
  panePopShow('<p class=panehd>' + (idx >= 0 ? 'This column\u2019s channels' : 'The new column\u2019s channels') + '</p>' +
    '<p class=panesub>A channel is in one column. One in no other column is in the first.</p>' +
    listenedChannels(lastCfg).map(function (c) {
      return '<label class=panechan><input type=checkbox value="' + esc(chanKey(c)) + '"' + (mine.indexOf(chanKey(c)) >= 0 ? ' checked' : '') + '>' +
        '<span>' + esc((c.band ? c.band.name + ' ' : '') + c.mode + ' \u00b7 ' + (c.khz / 1000).toFixed(3)) + '</span></label>';
    }).join('') +
    '<div class=panebtns><button type=button class=panecancel data-pane-cancel>Cancel</button>' +
    '<button type=button class=primary data-pane-done=' + idx + '>Done</button></div>', anchor);
}
function paneClick(ev) {
  var t = ev.target.closest('button');
  if (!t) return;
  var d = t.dataset, layout = paneNow(), custom = paneCustomOf(layout);
  if (t.id === 'paneAdd' || t.id === 'paneAddMap' || t.id === 'paneAddQso') paneAddTap(t);
  else if ('paneCancel' in d) panePopHide();
  else if (d.paneNew === 'map' || d.paneNew === 'qsos') { panePopHide(); paneApply(paneWith(custom, d.paneNew)); }
  else if (d.paneNew === 'decodes') panePick(-1);
  else if ('paneChan' in d) panePick(+d.paneChan, null);
  else if ('paneDone' in d) {
    var keys = [].map.call(document.querySelectorAll('#panePop input:checked'), function (i) { return i.value; });
    panePopHide();
    paneApply(paneSetKeys(custom, +d.paneDone, keys));
  } else if ('paneClose' in d) {
    paneLastClosed = layout.decodes[+d.paneClose].keys.slice();
    paneApply(paneSetKeys(custom, +d.paneClose, []));
  } else if (t.id === 'paneMapClose') paneApply(custom.filter(function (p) { return p.kind !== 'map'; }));
  else if (t.id === 'paneQsoClose') paneApply(custom.filter(function (p) { return p.kind !== 'qsos'; }));
  else return;
  ev.stopPropagation();
}

// What ran as app.html's script loaded, run from there at the same place.
function opClockInit() {
  setInterval(renderCountdown, 250);
  document.addEventListener('click', paneClick, true);   // before the bars' own tap, which scrolls the list
}
