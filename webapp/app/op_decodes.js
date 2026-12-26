// Operate's decode list (docs/architecture/webapp.md, Decode rows and tap to reply; Decode sort and filter;
// What we sent): the slots of decodes and the lines of what we sent, the decode rate, the sort and filters and
// their panels, the rows and a tap to reply, and the reply's feedback.
//
// One of Operate's files (docs/architecture/webapp.md, Build: The script by area): plain globals, as helpers.js's
// are, since Operate's parts call each other throughout. Loading it only defines; opDecodesInit() is what ran as
// the script loaded, and app.html calls it where that was.

// ===================== Operate: what we sent, in the decodes =====================
// Each transmission is a line among the decode slots (webapp.md, What we sent). The page's own come from the TX
// HUD events, live; those it did not see, from the main board's heard ring, which keeps every transmission as it
// ends (mergeRingSent()). Newest last: {x, hz, md ('FT8'|'FT4'), ts (its slot's end, as a decode slot's), lenMs,
// st: 'on'|'sent'|'stopped'|'notkeyed', reason, endMs (how far into its slot a stopped one ended), ring (1: read
// from the ring, so no reason)}.
var sentTx = [];
// Two minutes of transmissions, the decodes' window: an FT4 call every other period is eight.
var SENT_TX_MAX = 16;
// How far into its slot a full transmission is still on the air: FT8's tones end past 12.6 s and FT4's
// about 5 s in (radio.md, TX timing on a QMX). One that ended sooner was stopped, an operator's Stop
// included, which ends the event with no reason. The station's time is in whole seconds.
var SENT_FULL_MS = { FT8: 11000, FT4: 3500 };

// Folds one TX HUD event into the list. ctx: {prevActive (the HUD before it), mode (the TX's, from
// txModeOf()), tune, nowMs}. A transmission is placed in its slot by its first event's time (t) plus
// half a second: t is whole seconds rounded down, so an FT4 period that starts on the half second read
// its first events in the period before, a second line for every transmission (bench, 2026-11-23), and a
// transmission never starts before its period does. Later events with its text, up to a second past its
// period's end, are the same one: the repeats while keyed, an abort or a skip shown to the period's end,
// and the event /api/state replays. With the clock unset (t 0), the rising edge starts one, at the
// page's time. Tune is not a transmission of a message.
function noteSentTx(list, e, ctx) {
  var out = list.slice();
  var n = out.length, last = n ? out[n - 1] : null;
  var tMs = e.t ? e.t * 1000 : 0;
  if (!e.active) {
    // With no time on it, the HUD went stale (expireStaleTxHud()): counted as sent, but lapsed, since a
    // poll held up for 3 s does that too (a log read as our 73 logs the QSO, bench 2026-11-23), and the
    // transmission's next event then reopens it.
    if (last && (last.st === 'on' || last.lapsed)) {
      var inMs = tMs - (last.ts - last.lenMs);
      out[n - 1] = Object.assign({}, last, !tMs ? { st: 'sent', lapsed: true }
        : inMs < SENT_FULL_MS[last.md] ? { st: 'stopped', endMs: Math.max(0, inMs), lapsed: false }
        : { st: 'sent', lapsed: false });
    }
    return out;
  }
  if (ctx.tune || !e.x || e.x === 'TUNE') return out;
  var md = ctx.mode === 'FT4' ? 'FT4' : 'FT8', lenMs = md === 'FT4' ? 7500 : 15000;
  var ts = (Math.floor((tMs ? tMs + 500 : ctx.nowMs) / lenMs) + 1) * lenMs;
  var st = e.nk ? 'notkeyed' : e.aborted ? 'stopped' : 'on';
  var same = last && (tMs ? last.ts === ts || (last.x === e.x && tMs + 500 < last.ts + 1000) : ctx.prevActive);
  if (same) {
    var cur = last.lapsed ? Object.assign({}, last, { st: 'on', lapsed: false }) : last;
    // The mode is the station's, the channel the TX HUD names, else the slot state's (txModeOf()): read from
    // the slot state, an FT4 CQ once read as FT8 and Stopped 5 s into its slot (bench, 2026-11-23). Each event
    // asks again, and the line moves to its period.
    if (md !== cur.md && cur.t0) {
      cur = Object.assign({}, cur, { md: md, lenMs: lenMs, ts: (Math.floor(cur.t0 / lenMs) + 1) * lenMs });
    }
    if (st !== 'on' && cur.st === 'on') cur = Object.assign({}, cur, { st: st, reason: e.reason || '' });
    out[n - 1] = cur;
    return out;
  }
  if (last && (last.st === 'on' || last.lapsed)) out[n - 1] = Object.assign({}, last, { st: 'sent', lapsed: false });
  out.push({ x: e.x, hz: e.hz | 0, fq: e.fq | 0, md: md, ts: ts, lenMs: lenMs, st: st, reason: st === 'on' ? '' : (e.reason || ''),
             t0: tMs ? tMs + 500 : ctx.nowMs });
  return out.slice(-SENT_TX_MAX);
}

// The lines shown: those whose slot ended within SENT_RECENT_MS, the decodes' window, and those as recent as the
// oldest decode slot kept, so the list stays one stretch of time. Past that, with no decodes around it, a line is
// no part of what the list shows now (a phone back from sleep, a station left idle).
var SENT_RECENT_MS = 2 * 60 * 1000;
function sentShown(sent, slots, nowMs) {
  var oldest = slots.length ? Math.min.apply(null, slots.map(function (s) { return s.ts; })) : Infinity;
  var from = Math.min(oldest, nowMs - SENT_RECENT_MS);
  return sent.filter(function (s) { return s.ts >= from; });
}

// A line that ages out goes with no event to redraw for, as on a station gone quiet: tick() asks.
var sentDrawn = 0;
function expireSentLines() {
  if (sentShown(sentTx, decodeSlots, Date.now()).length !== sentDrawn) renderDecodes();
}

// What a line says: the label, with the mode while two channels are listened to; a note under it for
// one that did not go out whole; and its slot's start, as WSJT-X's UTC column has it.
// The lines drawn: all of them, or with Rows' What you sent off only those not sent, which say why a slot was not
// counted (webapp.md, What we sent).
function sentKept(sents, on) {
  return on ? sents : sents.filter(function (s) { return s.st === 'notkeyed'; });
}
function sentLineModel(s, both) {
  var word = { on: 'Sending', sent: 'Sent', stopped: 'Stopped', notkeyed: 'Not sent' }[s.st] || 'Sent';
  var note = s.st === 'notkeyed' ? 'Not counted: ' + (s.reason || 'could not key')
    : s.st === 'stopped' ? (s.reason || (s.ring ? '' : 'Ended ' + Math.round((s.endMs || 0) / 1000) + ' s in')) : '';
  return { label: word + (both ? ' ' + s.md : ''), note: note, time: fmtUtcSecs(s.ts - s.lenMs) };
}

// The decode slots shown and the lines of what we sent, in one list, newest first by their slots' ends.
// A station never decodes in a slot it sends in (decode.md, Deaf by overlap), so the two share an end
// only where the period that decoded a call also answers it, as the simulator runs: the line, the
// answer, goes above. Slot entries come back as they are, a line as {sent}.
function decodeListOrder(slotEntries, sents) {
  var items = sents.map(function (s, k) { return { ts: s.ts, k: k, item: { sent: s } }; })
    .concat(slotEntries.map(function (e, k) { return { ts: e.slot.ts, k: sents.length + k, item: e }; }));
  items.sort(function (a, b) { return (b.ts - a.ts) || (a.k - b.k); });
  return items.map(function (it) { return it.item; });
}

// A Sending line fills with its slot (.sentline.s-on, app.html): how long the slot is and how far into it
// `nowMs` is, so a line drawn part way through starts part way filled, in step with the slot bar. The slot,
// not the keyed time: the line turns to Sent when the slot ends.
function sentFill(s, nowMs) {
  var len = s.lenMs || 0;
  return { lenMs: len, atMs: Math.max(0, Math.min(len, nowMs - (s.ts - len))) };
}

function sentLineHtml(s, both) {
  var m = sentLineModel(s, both);
  var fill = s.st === 'on' ? sentFill(s, Date.now()) : null;
  return '<div class="sentline s-' + s.st + '"' +
    (fill ? ' style="--sent-len:' + fill.lenMs + 'ms;--sent-at:-' + fill.atMs + 'ms"' : '') + '><span class=sentlbl>' + esc(m.label) + '</span>' +
    '<span class=senttxt>' + esc(s.x) + '</span><span class=senttime>' + m.time + ' · ' +
    // Its age counted from its slot's end, as a decode slot's header counts it; refreshVisibleAgo() ticks it.
    '<span class=ago data-ts="' + s.ts + '">' + fmtAgo(s.ts) + '</span></span></div>' +
    (m.note ? '<div class="sentnote s-' + s.st + '">' + esc(m.note) + '</div>' : '');
}

// ===================== Operate: decode stream =====================

// Array of slot batches, newest first, each already decode_sort.h-ordered
// within itself. One batch per poll tick that carried new decodes -- see
// decodeSortGroup()'s comment -- kept by slot rather than a flat row count, so the operator reads
// slot-by-slot instead of an undifferentiated scroll.
var decodeSlots = [];
// Operate keeps every slot that ended within DECODE_WINDOW_MS of its newest (maintainer, 2026-11-28): a whole
// QSO in view, FT8 and FT4 alike, where three slots were 45 s of FT8 or a slot of FT8 between two of FT4. From
// the newest slot, not the clock, so a band gone quiet still shows the last two minutes it heard.
var DECODE_WINDOW_MS = 2 * 60 * 1000;
// What /api/state is asked for: the sidekick's snapshot holds four slots (EVENT_STATE_SLOTS_CAP); the rest of
// the window comes from the main board's heard ring (fillDecodeHistory()).
var DECODE_STATE_SLOTS = 4;

// The slots of the window, newest first: those that ended within DECODE_WINDOW_MS of the newest.
function trimDecodeSlots(slots) {
  if (!slots.length) return slots;
  var sorted = slots.slice().sort(function (a, b) { return b.ts - a.ts; });
  var from = sorted[0].ts - DECODE_WINDOW_MS;
  return sorted.filter(function (slot) { return slot.ts > from; });
}

// ===================== Operate: decode rate (header) =====================
// A different question from CAT/Audio/Link: those ask "is the hardware/wire
// healthy", this asks "is the band actually alive right now" -- a healthy
// link on a dead band still shows zero here, which is exactly the point.
// Rolling window, not a session total: a total only grows, so a live-dead
// band would still read as a big reassuring number hours later. One entry
// per decode *batch* (matches decodeSlots -- one poll tick's worth), pruned
// to the window each second rather than storing a timestamp per decode.
var DECODE_RATE_WINDOW_MS = 5 * 60 * 1000;
var decodeRateLog = []; // [{ts, n}, ...] newest last

function recordDecodeBatch(n) {
  if (n > 0) decodeRateLog.push({ ts: Date.now(), n: n });
}

function updateDecodeRate() {
  var cutoff = Date.now() - DECODE_RATE_WINDOW_MS;
  while (decodeRateLog.length && decodeRateLog[0].ts < cutoff) decodeRateLog.shift();
  var total = decodeRateLog.reduce(function (sum, e) { return sum + e.n; }, 0);
  document.getElementById('decodeRateCount').textContent = total + '/5m';
}

function fmtDt(dt) {
  return (dt > 0 ? '+' : '') + dt.toFixed(1);
}

// Phone-clock receipt time for a slot batch, not a firmware timestamp -- the
// DECODE event carries no wall-clock field, and the phone's own clock is
// already this app's source of truth elsewhere (countdown, TX HUD, clock
// sync). UTC to match ADIF/the Log tab's own day labels.
// A slot header's time: its span when the host named the slot (Port A v2),
// "2026-09-28 19:03:30–45z", so a WSJT-X-style start and an "ago" counted
// from the end both read true (operator decision 2026-09-28). The end drops
// what it shares with the start: "19:03:45–04:00z" across a minute, FT4's
// "19:03:07.5–15z". Without a slot length, the one time it has.
function fmtSlotSpan(slot) {
  if (!slot.lenMs) return fmtSlotDateTime(slot.ts);
  var pad = function (n) { return String(n).padStart(2, '0'); };
  var secs = function (d) {
    var sec = d.getUTCSeconds() + d.getUTCMilliseconds() / 1000;
    return pad(Math.floor(sec)) + (sec % 1 ? String((sec % 1).toFixed(1)).slice(1) : '');
  };
  var start = new Date(slot.ts - slot.lenMs), end = new Date(slot.ts);
  var endLabel = end.getUTCHours() !== start.getUTCHours()
    ? pad(end.getUTCHours()) + ':' + pad(end.getUTCMinutes()) + ':' + secs(end)
    : end.getUTCMinutes() !== start.getUTCMinutes()
      ? pad(end.getUTCMinutes()) + ':' + secs(end)
      : secs(end);
  return start.getUTCFullYear() + '-' + pad(start.getUTCMonth() + 1) + '-' + pad(start.getUTCDate()) + ' ' +
    pad(start.getUTCHours()) + ':' + pad(start.getUTCMinutes()) + ':' + secs(start) + '–' + endLabel + 'z';
}

function fmtSlotDateTime(ts) {
  var d = new Date(ts);
  var pad = function (n) { return String(n).padStart(2, '0'); };
  return d.getUTCFullYear() + '-' + pad(d.getUTCMonth() + 1) + '-' + pad(d.getUTCDate()) + ' ' +
        pad(d.getUTCHours()) + ':' + pad(d.getUTCMinutes()) + ':' + pad(d.getUTCSeconds()) + 'z';
}

// The heard-you mark's words (webapp.md, Who hears me): the SNR they heard us at and whole minutes since the spot
// (maintainer, 2026-11-28 and 29), "Heard you (-11 dB) 3m ago"; the brackets keep it apart from the row's own dB, how
// we hear them. Under a minute "<1m"; a report with no SNR (snr null) leaves it out.
function heardMarkText(snr, ts, nowMs) {
  var m = Math.floor((nowMs - ts) / 60000);
  var at = typeof snr === 'number' ? '(' + (snr > 0 ? '+' : '') + snr + ' dB) ' : '';
  return 'Heard you ' + at + (m < 1 ? '<1m' : m + 'm') + ' ago';
}

// freq_khz is a whole-kHz integer on the wire (the CONFIG snapshot);
// MHz display wants the usual 3 decimals (7074 -> "7.074").
function fmtSlotFreqMHz(khzStr) {
  var khz = parseFloat(khzStr);
  if (!khz) return '';
  return khzToMhzLabel(khz);
}
// A slot's band: the one the config named when the slot was labelled from it,
// else the Region 2 band its frequency falls in.
function slotBandName(slot) {
  if (slot.band) return slot.band;
  var b = bandForKhz(parseFloat(slot.freqKhz));
  return b ? b.name : '';
}

// Diverges from main/decode_sort.h on purpose (found 2026-09-30): the
// firmware's own screen only ever shows one slot's fresh decodes at a time,
// so a replyable CQ is trivially "at the top" there -- nothing stale competes
// for the position. This app keeps a rolling history across many slots
// (decodeSlots), where the plain to_me/cq/other/recent_qso grouping let a
// non-replyable to-me line (a mid-exchange report or RRR, nothing to reply to)
// outrank a replyable one -- a CQ, or someone else's closing 73/RR73 (also
// replyable, isReplyableDecode() below, but previously fell into "other").
// to_me still sorts first: a message addressed to the operator, even one
// with nothing to reply to, is still the most relevant thing on the slot.
// Applied per poll batch (one FT8 slot's worth of new decodes) at flush
// time, not a global re-sort of the whole rolling history -- a slot is
// always within its own reply window at the moment it is sorted, so this
// needs no clock check of its own (slotReplyOpen() is for the button, not
// the order).
function decodeSortGroup(d) {
  if (d.me) return 0;
  if (isReplyableDecode(d)) return 1;
  if (d.rq) return 3;
  return 2;
}
function decodeSortCmp(a, b) {
  var ga = decodeSortGroup(a), gb = decodeSortGroup(b);
  if (ga !== gb) return ga - gb;
  if (ga === 1 && a.cq && b.cq && a.snr !== b.snr) return b.snr - a.snr;
  return 0;
}

// Decode-row color precedence: to_me, else recent_qso,
// else cq, else default.
function decodeColorClass(d) {
  if (d.me) return 'c-me';
  if (d.rq) return 'c-recent';
  if (d.cq) return 'c-cq';
  return '';
}

// Reply only makes sense at the two points an FT8 exchange can actually be
// entered from this decode: a fresh CQ (same `d.cq` flag decodeColorClass
// green-codes -- reuse it rather than re-deriving "is this a CQ" a second
// way), or a closing 73/RR73 (the other party signing -- worth logging a
// reply to even though the exchange itself is done). Everything in between
// (signal reports, RRR) has no useful reply target, so the row is not a tap target,
// but for a message to us that the queue holds no entry for (decodeRowReplyable()).
// Reply is offered by the clock, not by position in the list (operator
// decisions 2026-09-28): only on a slot that ended less than two slot lengths
// ago, which is the current and the previous slot (30 s on FT8, 15 s on FT4).
// A decode shown after the app sat idle -- restored from its cache, or caught
// up from the sidekick's ring -- carries its real slot time, so it is past
// this however high it sits. A station still calling reappears with its own
// button. The main board can answer any decode its heard ring still holds
// (find_decode_for_reply(), decode_pipeline.cpp), so the window is this rule's alone.
function slotReplyOpen(slot, nowMs) {
  var len = slot.lenMs || SLOT_MS;
  return (nowMs - slot.ts) < 2 * len;
}

function isReplyableDecode(d) {
  if (d.cq) return true;
  var tokens = (d.x || '').trim().toUpperCase().split(/\s+/);
  var last = tokens[tokens.length - 1].replace(/^<|>$/g, '');
  return last === '73' || last === 'RR73';
}

// ===================== Operate: decode sort and filter (docs/architecture/webapp.md) =====================
// Applied when a slot is drawn, within each slot; slots stay newest first. Sorts: Default, Strongest, Nearest, Farthest. A message to us is
// always on top and never filtered. `distKmOf(d)` answers the sender's distance in km, or null
// when the grid is not known (such a decode fails a distance filter and sorts last under Nearest).
var DV_KEY = 'microft8_decode_view_v1';
var decodeView = { sort: 'default', reply: false, park: false, need: 'all', mode: 'all' };
// The mode filter (webapp.md, Decode sort and filter): Both, FT8 only or FT4 only, offered and in force only while both
// channels are listened to; with one, it filters nothing.
var DV_MODES = ['all', 'FT8', 'FT4'];
// What a decode's sender is to the log (webapp.md, Worked and activation cues on decodes), from the main board's
// worked bits on its DECODE (`wk`, PORTA_WORKED_*: 1 dupe, 2 this band, 4 any band): one mark, the first that holds,
// as WSJT-X colours a line. '' when the event carries none (the main board knows no log yet).
function workedMark(wk) {
  if (wk == null) return '';
  if (wk & 1) return 'dupe';
  if (wk & 2) return 'worked';
  if (wk & 4) return 'newband';
  return 'new';
}
var WORKED_MARK_TEXT = { dupe: 'Dupe', worked: 'Worked', newband: 'New on band', new: 'New' };
// The filter on the marks, one choice, each hiding what the one before it hid (maintainer, 2026-11-27, as
// GridTracker's call roster): All; No dupes; Needed, new or new on band; New only.
var DV_NEEDS = ['all', 'nodupes', 'needed', 'new'];
var DV_NEED_HIDES = { all: [], nodupes: ['dupe'], needed: ['dupe', 'worked'], new: ['dupe', 'worked', 'newband'] };
function decodeModeFilterOn(cfg) {
  var modes = listenedChannels(cfg).map(function (c) { return c.mode; });
  return modes.indexOf('FT8') >= 0 && modes.indexOf('FT4') >= 0;
}
// The view decodes are drawn with: the saved one, its mode filter set aside while one channel is listened to, and
// its filter on the worked marks while they are not shown (workedOn false: Settings' Mark worked stations on decodes).
function decodeViewInForce(view, cfg, workedOn) {
  var v = decodeModeFilterOn(cfg) ? view : Object.assign({}, view, { mode: 'all' });
  return workedOn === false ? Object.assign({}, v, { need: 'all' }) : v;
}

// The bar shows once any decode is listed, counting rows a filter hides: shown only
// while rows are visible, a filter that hid them all would take away the control that turns it off.
function decodeBarShown(slots) {
  return slots.some(function (slot) { return slot.length > 0; });
}

function decodeIsPark(d) {
  return /^CQ (POTA|SOTA)\b/.test(String(d.x || '').trim().toUpperCase());
}

// involved: the decode concerns a station in our queue (queueInvolvement()), which no filter
// hides, the same as a message to us. mark: its sender's workedMark(), '' when not known, which no mark filter hides.
// mode: the decode's slot's, FT8 or FT4; a mode filter hides the other mode's batches but a message to us or about a
// station in our queue, as every filter does.
function decodePassesView(d, view, involved, mark, mode) {
  if (d.me || involved) return true;
  if (view.mode && view.mode !== 'all' && mode && mode !== view.mode) return false;
  if (view.reply && !isReplyableDecode(d)) return false;
  if (view.park && !decodeIsPark(d)) return false;
  if (mark && (DV_NEED_HIDES[view.need] || []).indexOf(mark) !== -1) return false;
  return true;
}

// involves(d): whether a decode concerns a station in our queue; optional. Those rows come right
// after messages to us, in their own order, whatever the sort. markOf(d): its sender's workedMark(); optional,
// for the filter on the marks.
function decodeViewOf(slot, view, distKmOf, involves, markOf, mode) {
  var inv = function (d) { return !!(involves && involves(d)); };
  var items = slot.map(function (d, i) { return { d: d, i: i }; })
    .filter(function (it) { return decodePassesView(it.d, view, inv(it.d), markOf ? markOf(it.d) : '', mode); });
  if (view.sort === 'snr' || view.sort === 'near' || view.sort === 'far') {
    var key = function (d) {
      if (view.sort === 'snr') return -d.snr;
      var km = distKmOf(d);
      if (km === null || km === undefined) return Infinity;  // no grid: last either way
      return view.sort === 'far' ? -km : km;
    };
    items.sort(function (a, b) {
      var ma = a.d.me ? 0 : 1, mb = b.d.me ? 0 : 1;
      if (ma !== mb) return ma - mb;
      if (!ma) return a.i - b.i;
      var ka = key(a.d), kb = key(b.d);
      return ka === kb ? a.i - b.i : (ka < kb ? -1 : 1);
    });
  }
  var rank = function (d) { return d.me ? 0 : inv(d) ? 1 : 2; };
  items = items.map(function (it, k) { return { d: it.d, k: k }; })
    .sort(function (a, b) { return (rank(a.d) - rank(b.d)) || (a.k - b.k); });
  return items.map(function (it) { return it.d; });
}

function loadDecodeView() {
  try {
    var v = JSON.parse(localStorage.getItem(DV_KEY) || 'null');
    if (v && (v.sort === 'snr' || v.sort === 'near' || v.sort === 'far')) decodeView.sort = v.sort;
    if (v) {
      decodeView.reply = !!v.reply;
      decodeView.park = !!v.park;
      if (DV_NEEDS.indexOf(v.need) >= 0) decodeView.need = v.need;
      if (DV_MODES.indexOf(v.mode) >= 0) decodeView.mode = v.mode;
    }
  } catch (e) { /* the default view stands */ }
}
function saveDecodeView() {
  try { localStorage.setItem(DV_KEY, JSON.stringify(decodeView)); } catch (e) { /* applies live */ }
}

// The filters share one pill, since a pill each did not fit the bar on a phone (webapp.md, Decode sort
// and filter). It opens a sheet whose ticks apply only on Apply; the pill's label names what is on.
var DV_FILTERS = ['reply', 'park'];
// The filters on in `view`, its mode filter counting as one when it is not Both (decodeViewInForce() has already set it
// aside while one channel is listened to).
function decodeFiltersOn(view) {
  var on = DV_FILTERS.filter(function (k) { return view[k]; });
  if (view.need && view.need !== 'all') on.push('need');
  if (view.mode && view.mode !== 'all') on.push('mode');
  return on;
}
var DV_NEED_LABELS = { all: 'All', nodupes: 'No dupes', needed: 'Needed', new: 'New only' };
function decodeFilterLabel(view) {
  var on = decodeFiltersOn(view);
  if (!on.length) return 'Filter';
  if (on.length > 1) return 'Filters · ' + on.length;
  if (on[0] === 'need') return DV_NEED_LABELS[view.need];
  return on[0] === 'mode' ? view.mode + ' only' : { reply: 'Replyable', park: 'POTA/SOTA' }[on[0]];
}
// The view with its filters as picked in the sheet (picked: {reply, park, need, mode}); sort kept, and the mode kept
// when the sheet did not offer it.
function decodeViewWithFilters(view, picked) {
  var v = Object.assign({}, view);
  DV_FILTERS.forEach(function (k) { v[k] = !!picked[k]; });
  if (DV_NEEDS.indexOf(picked.need) >= 0) v.need = picked.need;
  if (DV_MODES.indexOf(picked.mode) >= 0) v.mode = picked.mode;
  return v;
}
function renderDecodeFilter(btn, view) {
  btn.textContent = decodeFilterLabel(view);
  btn.setAttribute('aria-pressed', decodeFiltersOn(view).length ? 'true' : 'false');
}

var DV_SORT_LABELS = { default: 'Sort', snr: 'Strongest', near: 'Nearest', far: 'Farthest' };

// A panel holds its choices in the rows' aria-checked; fill() and apply() move them between the rows and
// decodeView. Sort is pick-one and a menu (menu: true): a tap on a row sets it and closes, a tap outside
// closes unchanged. Filter is pick-any and waits for Apply or Cancel; a tap outside does nothing. Rows is the
// station's settings (live: true): each switch acts when touched, as Operate's controls do, and a tap outside
// closes it.
var DV_PANELS = {
  dvRows: {
    sheet: 'dvRowsSheet',
    live: true,
    fill: function (rows) {
      var prefs = rowPrefs();
      rows.forEach(function (b) { b.setAttribute('aria-checked', prefs[b.dataset.pref] ? 'true' : 'false'); });
    },
    tap: function (rows, b) {
      var on = b.getAttribute('aria-checked') !== 'true';
      b.setAttribute('aria-checked', on ? 'true' : 'false');
      setRowPref(b.dataset.pref, on);
    },
    apply: function () {},
  },
  dvSort: {
    sheet: 'dvSortSheet',
    menu: true,
    fill: function (rows) { rows.forEach(function (b) { b.setAttribute('aria-checked', decodeView.sort === b.dataset.key ? 'true' : 'false'); }); },
    tap: function (rows, b) { rows.forEach(function (r) { r.setAttribute('aria-checked', r === b ? 'true' : 'false'); }); },
    apply: function (rows) {
      rows.forEach(function (b) { if (b.getAttribute('aria-checked') === 'true') decodeView.sort = b.dataset.key; });
    },
  },
  dvFilter: {
    sheet: 'dvFilterSheet',
    // The mode rows are a radio group inside the pick-any sheet, there only while both channels are listened to.
    fill: function (rows) {
      document.getElementById('dvFilterMode').hidden = !decodeModeFilterOn(lastCfg);
      document.getElementById('dvFilterWorked').hidden = !showWorkedMarks;
      rows.forEach(function (b) {
        var on = b.dataset.mode ? decodeView.mode === b.dataset.mode
          : b.dataset.need ? decodeView.need === b.dataset.need : !!decodeView[b.dataset.key];
        b.setAttribute('aria-checked', on ? 'true' : 'false');
      });
      dvNeedNote(decodeView.need);
    },
    tap: function (rows, b) {
      if (b.dataset.mode) {
        rows.forEach(function (r) { if (r.dataset.mode) r.setAttribute('aria-checked', r === b ? 'true' : 'false'); });
        return;
      }
      if (b.dataset.need) {
        rows.forEach(function (r) { if (r.dataset.need) r.setAttribute('aria-checked', r === b ? 'true' : 'false'); });
        dvNeedNote(b.dataset.need);
        return;
      }
      b.setAttribute('aria-checked', b.getAttribute('aria-checked') === 'true' ? 'false' : 'true');
    },
    apply: function (rows) {
      var picked = {};
      rows.forEach(function (b) {
        if (b.dataset.need) { if (b.getAttribute('aria-checked') === 'true') picked.need = b.dataset.need; }
        else if (!b.dataset.mode) picked[b.dataset.key] = b.getAttribute('aria-checked') === 'true';
        else if (decodeModeFilterOn(lastCfg) && b.getAttribute('aria-checked') === 'true') picked.mode = b.dataset.mode;
      });
      decodeView = decodeViewWithFilters(decodeView, picked);
    },
  },
};
// The line under the marks row: what the choice picked in it hides.
var DV_NEED_NOTES = {
  all: 'Every decode.',
  nodupes: 'Hides stations worked today on this band: another QSO would not count. At a park or summit, worked there today.',
  needed: 'Only stations you have never worked, or never on this band.',
  new: 'Only stations you have never worked, on any band.',
};
function dvNeedNote(need) {
  document.getElementById('dvNeedNote').textContent = DV_NEED_NOTES[need] || '';
}
var dvOpen = null;  // {pill, panel, sheet, back} while a panel is open
function dvRows(sheet) { return Array.prototype.slice.call(sheet.querySelectorAll('.dvfopt')); }
function openDvPanel(pillId) {
  if (dvOpen) return;
  var panel = DV_PANELS[pillId], sheet = document.getElementById(panel.sheet), pill = document.getElementById(pillId);
  panel.fill(dvRows(sheet));
  dvOpen = { pill: pill, panel: panel, sheet: sheet, back: document.activeElement };
  sheet.hidden = false;
  placeDvPanel();
  pill.classList.add('open');
  sheet.offsetWidth;  // lay it out closed first, so the drop animates
  sheet.classList.add('open');
  var first = sheet.querySelector('.dvfopt[aria-checked=true]') || sheet.querySelector('.dvfopt');
  if (first) first.focus({ preventScroll: true });
}
// Under the Decodes bar, as wide as it, the caret at the open pill's middle. The bar's place moves with
// the slot bar and the activation line, so this runs on open and on a resize or a rotation. A panel that
// names its own bar (the CQ row's, `bar`) hangs from that one, and one that rises (`up`) sits above its bar.
// A rising panel with a box to type in is lifted over the on-screen keyboard (dvPanelLift()), which covers the
// bottom of the screen and the bar with it; the browser says so by its visual viewport, which this follows.
// How far above the bottom of the page a rising panel's foot sits, and the room it has. innerH: the page's
// height. vvTop, vvH: the visual viewport's top and height, what the keyboard leaves in view (the page's own
// where the browser has no visual viewport). barTop: the top of the bar it rises from. Returns {bottom, lifted,
// room}: lifted when the keyboard reaches above the bar, and then the foot is the keyboard's top and the room
// what is left in view.
function dvPanelLift(innerH, vvTop, vvH, barTop) {
  var keyboard = Math.max(0, innerH - (vvTop + vvH));
  var overBar = innerH - barTop;
  var lifted = keyboard > overBar;
  return { bottom: Math.round(lifted ? keyboard : overBar), lifted: lifted, room: Math.round(lifted ? vvH : innerH - overBar) };
}
function placeDvPanel() {
  if (!dvOpen) return;
  var own = !!dvOpen.panel.bar;
  var bar = document.getElementById(dvOpen.panel.bar || 'dvBar').getBoundingClientRect();
  var pill = dvOpen.pill.getBoundingClientRect();
  var inset = own ? 0 : 8;  // the Decodes bar runs edge to edge; the CQ row is already inside the page's margin
  var st = dvOpen.sheet.style;
  if (dvOpen.panel.up) {
    var vv = window.visualViewport;
    var lift = dvPanelLift(window.innerHeight, vv ? vv.offsetTop : 0, vv ? vv.height : window.innerHeight, bar.top);
    st.setProperty('--dvf-bottom', lift.bottom + 'px');
    st.setProperty('--dvf-room', lift.room + 'px');
    dvOpen.sheet.classList.toggle('lifted', lift.lifted);
    // Lifted, the panel may be taller than what is in view: the box being typed in stays in it.
    var typing = dvOpen.sheet.contains(document.activeElement) && document.activeElement.tagName === 'INPUT';
    if (lift.lifted && typing) document.activeElement.scrollIntoView({ block: 'nearest' });
  } else st.setProperty('--dvf-top', Math.round(bar.bottom) + 'px');
  st.setProperty('--dvf-left', Math.round(bar.left + inset) + 'px');
  st.setProperty('--dvf-width', Math.round(bar.width - 2 * inset) + 'px');
  // A drop-down as wide as its rows (Call CQ's, Tune's) hangs at the bar's right edge, under its button.
  st.setProperty('--dvf-right', Math.round(document.documentElement.clientWidth - bar.right + inset) + 'px');
  st.setProperty('--dvf-caret', Math.round(pill.left + pill.width / 2 - bar.left - inset) + 'px');
}
// Whether a tap landed on the pill, which sits under the open panel's clear layer.
function dvTapOnPill(ev, pill) {
  var r = pill.getBoundingClientRect();
  return ev.clientX >= r.left && ev.clientX <= r.right && ev.clientY >= r.top && ev.clientY <= r.bottom;
}
function closeDvPanel(apply) {
  if (!dvOpen) return;
  var o = dvOpen;
  dvOpen = null;
  var redraw = false;
  if (apply) {
    o.panel.apply(dvRows(o.sheet));
    // A panel with a bar of its own is not the decode list's: it has nothing of decodeView to keep or redraw.
    if (!o.panel.bar) { saveDecodeView(); renderDecodeControls(); redraw = true; }
  }
  o.sheet.hidden = true;
  o.sheet.classList.remove('open');
  o.sheet.classList.remove('lifted');
  o.pill.classList.remove('open');
  if (o.back && o.back.focus && document.contains(o.back)) o.back.focus({ preventScroll: true });
  // The panel goes first and the list is drawn after that is on the screen: drawn in the tap, a long list held the
  // panel up for as long as the draw took (0.3 s for 300 rows at a phone's CPU, 2026-12-18), and Apply looked
  // frozen. Meanwhile the list is dimmed, so the tap is seen to have done something. A redraw held while the
  // panel was open (decodeRedrawHeld()) is drawn then too.
  if (redraw || decodesDeferred) {
    var list = document.getElementById('opDecodes');
    if (redraw) list.classList.add('applying');
    afterPaint(function () {
      if (redraw) renderDecodes(true); else flushDeferredDecodes();
      list.classList.remove('applying');
    });
  }
}
// Runs `fn` once the frame now pending is drawn; in a tab not being drawn, where no frame comes, after a moment.
function afterPaint(fn) {
  var done = false;
  var run = function () { if (!done) { done = true; fn(); } };
  requestAnimationFrame(function () { setTimeout(run, 0); });
  setTimeout(run, 250);
}

function renderDecodeControls() {
  var sort = document.getElementById('dvSort');
  sort.textContent = DV_SORT_LABELS[decodeView.sort] || 'Sort';
  sort.setAttribute('aria-pressed', decodeView.sort !== 'default' ? 'true' : 'false');
  renderDecodeFilter(document.getElementById('dvFilter'), decodeViewInForce(decodeView, lastCfg, showWorkedMarks));
  document.getElementById('dvRows').setAttribute('aria-pressed', decodeRowsChanged(rowPrefs()) ? 'true' : 'false');
}

// ===================== Operate: decode rows and tap to reply (webapp.md) =====================
// Whether a tap on a decode row replies: a replyable message (isReplyableDecode()) on a slot still
// open for a reply (slotReplyOpen()), and not already sending or queued from that row. A refused
// reply can be tried again.
//
// A message to us from a station not in the queue replies too (`unanswered`), whatever it says: the station
// answers a call by itself, and when it has not (the entry gone, the queue full, a decode the main board
// did not take) the operator can still pick the QSO up, from the message it was sent.
function decodeRowReplyable(d, slot, nowMs, st, unanswered) {
  // A decode read from the heard ring is given no ID here (heardRowEvent(), op_poll.js), so it is not offered.
  if (!d.id || !slotReplyOpen(slot, nowMs) || !(isReplyableDecode(d) || (d.me && unanswered))) return false;
  return !st || st.phase === 'refused';
}

// Whether a message to us is from a station the queue holds no entry for.
function toMeUnanswered(d, queued) {
  if (!d.me) return false;
  var from = extractSenderCall(d.x);
  return !!from && queued.indexOf(from) < 0;
}

// What a tap on a decode row does: on a callsign or grid link it is the link's ('link': the card,
// or the map), elsewhere on a replyable row it replies ('reply'), otherwise nothing ('none').
function decodeTapAction(onLink, replyable) {
  if (onLink) return 'link';
  return replyable ? 'reply' : 'none';
}

// A redraw never moves rows under a finger (operator request 2026-10-25): new decodes arrive
// at the top, and a tap that lands as the list shifts would reply to a different station. While
// a finger is on the list, for DECODE_HOLD_MS after it lifts (the tap's click comes after the
// lift), and while the list still coasts from a flick, a redraw waits; it runs once the hold
// ends. force: a redraw the operator's own tap asked for (Sending…), which runs at once.
// It waits too while a panel is open over the list (Sort, Filter, Call CQ's, Tune's; not Rows, whose switches show
// in the list as they are touched): a busy list's redraw takes a phone a third of a second, and a tap on Apply or
// Cancel that landed in one waited it out (2026-12-18). closeDvPanel() draws what waited.
var DECODE_HOLD_MS = 600;
var decodeTouch = { down: false, upAt: 0, scrollAt: 0 };
var decodesDeferred = false;
function decodeRedrawHeld(nowMs, touch, panelOpen) {
  return !!panelOpen || touch.down || nowMs - touch.upAt < DECODE_HOLD_MS || nowMs - touch.scrollAt < DECODE_HOLD_MS;
}
// The events that change what the decode list shows (renderDecodesNow()): a decode, a queue entry (its marks), a
// TX HUD (the sent lines).
function decodeListEvent(e) {
  return e.d === 1 || e.d === 2 || e.d === 4;
}
// How many kept slots are still open for a reply: when it drops, a row's › must go, with no event to redraw for.
function replyOpenSlots(slots, nowMs) {
  var n = 0;
  slots.forEach(function (slot) { if (slotReplyOpen(slot, nowMs)) n++; });
  return n;
}
var replyOpenDrawn = 0;
function expireReplyRows() {
  if (replyOpenSlots(decodeSlots, Date.now()) !== replyOpenDrawn) renderDecodes();
}
// One redraw of the decode list for everything that asks in a frame, after that frame is drawn: about 20 places
// ask, a poll can ask several times, and each redraw takes a phone a noticeable moment (146 ms for 285 rows at a 4x
// CPU slowdown, 2026-11-28), during which a tap waits. settleMs: a control tapped in bursts (Rows) waits that long
// after its last tap. force: now, for what must show at once (a reply's Sending…) and for tests that read the list.
var decodeRedraw = null;  // { at, timer } while a redraw waits
function renderDecodes(force, settleMs) {
  if (force) {
    if (decodeRedraw) { clearTimeout(decodeRedraw.timer); decodeRedraw = null; }
    decodesDeferred = false;
    renderDecodesNow();
    return;
  }
  var at = Date.now() + (settleMs || 0);
  if (decodeRedraw) {
    if (!settleMs) return;  // one is already due, as soon or sooner than a frame
    if (at <= decodeRedraw.at) return;
    clearTimeout(decodeRedraw.timer);
  }
  // A job replaced or forced in the meantime finds it is no longer the one waiting, and does nothing.
  var job = { at: at, timer: null };
  decodeRedraw = job;
  var run = function () {
    if (decodeRedraw !== job) return;
    decodeRedraw = null;
    if (decodeRedrawHeld(Date.now(), decodeTouch, dvOpen && !dvOpen.panel.live)) { decodesDeferred = true; return; }
    decodesDeferred = false;
    renderDecodesNow();
  };
  job.timer = settleMs ? setTimeout(run, settleMs) : setTimeout(function () {
    requestAnimationFrame(function () { if (decodeRedraw === job) job.timer = setTimeout(run, 0); });
  }, 0);
}
function flushDeferredDecodes() {
  if (decodesDeferred && !decodeRedrawHeld(Date.now(), decodeTouch, dvOpen && !dvOpen.panel.live)) renderDecodes();
}

// What a draw of the decode list reads, the same for the live two minutes and the history under it.
function decodeDrawCtx(nowMs) {
  return { nowMs: nowMs, actRefs: SettingsUi.parseActRefs(lastCfg), qcalls: showQueueMarks ? queuedCalls() : [], queued: queuedCalls(), myCall: lastCfg.call,
           viewNow: decodeViewInForce(decodeView, lastCfg, showWorkedMarks), bothModes: decodeModeFilterOn(lastCfg) };
}
// The slots as the view shows them, each with the rows its filters keep; `hidden` counts the rest.
function decodeShownSlots(slots, ctx) {
  var hidden = 0;
  var shown = slots.map(function (slot) {
    var involves = function (d) { var v = queueInvolvementAt(d.x, ctx.qcalls, ctx.myCall, slot.ts); return !!v && v.kind !== 'you'; };
    var mode = slotMode(slot);
    var rows = decodeViewOf(slot, ctx.viewNow, decodeDistKm, involves, function (d) { return workedMark(d.wk); }, mode);
    hidden += slot.length - rows.length;
    return { slot: slot, shown: rows };
  }).filter(function (e) { return e.shown.length > 0; });
  return { slots: shown, hidden: hidden };
}
// The HTML of a run of the list (decodeListOrder()'s entries), each entry after a divider but the first unless
// `leadingDivider` (a run of the history, under the live list).
// The list's entries a column each (webapp.md, Operate's panes): each in its channel's column (paneOfEntry(),
// op_clock.js), each column in the list's order; `band` names the column's bands, for its element. Pure.
function decodeColumns(entries, cols) {
  var out = cols.map(function (p) {
    return { band: p.groups.map(function (g) { return g.band.name; }).join(' '), entries: [] };
  });
  entries.forEach(function (e) { out[paneOfEntry(e, cols)].entries.push(e); });
  return out;
}
function decodeEntriesHtml(entries, ctx, leadingDivider) {
  var nowMs = ctx.nowMs, actRefs = ctx.actRefs, qcalls = ctx.qcalls, myCall = ctx.myCall, bothModes = ctx.bothModes;
  return entries.map(function (entry, i) {
    var divider = i > 0 || leadingDivider ? '<div class=dslotdiv></div>' : '';
    if (entry.sent) return '<div class="dslot dsent">' + divider + sentLineHtml(entry.sent, bothModes) + '</div>';
    var slot = entry.slot;
    var slotBand = slotBandName(slot), slotModeName = slotMode(slot);
    // One line: band and frequency left, the slot's time and age right.
    var freqMHz = fmtSlotFreqMHz(slot.freqKhz);
    // Band, mode and frequency: FT8 and FT4 batches sit side by side when FT4 is decoded too.
    var header = '<div class=day><span>' +
      esc(slotBand) + ' ' + slotModeName + (freqMHz ? ' · ' + freqMHz + ' MHz' : '') +
      '</span><span>' + fmtSlotTime(slot) + ' · ' +
      '<span class=ago data-ts="' + slot.ts + '">' + fmtAgo(slot.ts) + '</span></span></div>';
    // Each slot in its own box, so its sticky header lets go when the slot ends.
    return '<div class=dslot>' + divider + header + entry.shown.map(function (d) {
      // Looked up from the opportunistic callsign->grid cache, not this
      // row's own message -- most decodes (signal reports, RRR/73) never
      // carry a grid themselves. '' whenever the sender is unclear or was
      // never seen sending a grid.
      var senderCall = extractSenderCall(d.x);
      var allCalls = extractAllCallsigns(d.x);
      var theirGrid = senderCall && CallInfo.cachedGrid(senderCall);
      // Distance only unless Settings asks for the bearing (operator request 2026-10-25).
      var dist = !theirGrid ? '' : showBearing ? fmtDistBearing(lastCfg.grid, theirGrid)
        : (decodeDistKm(d) == null ? '' : fmtKm(decodeDistKm(d)));
      // '' whenever the shared geo lookup hasn't finished loading yet or the
      // grid doesn't resolve -- shortLocation() never blocks this render on
      // its own fetch, so the badge just appears on a later redraw.
      var shortLoc = theirGrid ? CallInfo.shortLocation(theirGrid) : '';
      var flags = '';
      var mark = senderCall && showWorkedMarks ? workedMark(d.wk) : '';
      if (mark) flags += '<span class="wflag wflag-' + mark + '">' + WORKED_MARK_TEXT[mark] + '</span>';
      // When PSKReporter last had the sender hearing us on this band (webapp.md, Who hears me); the age counts on.
      var heard = senderCall && showHeardMarks ? PskrCore.heardOn(PskrLive.state(), senderCall, slotBand, nowMs) : null;
      if (heard) {
        flags += '<span class="wflag wflag-heard hago" data-ts="' + heard.t + '" data-snr="' + (heard.snr === null ? '' : heard.snr) +
          '" title="PSKReporter: this station heard you">' + heardMarkText(heard.snr, heard.t, nowMs) + '</span>';
      }
      if (actRefs.length && senderCall) {
        var badge = spotBadgeLabel(CallInfo.activeSpotFor(senderCall), actRefs);
        if (badge) flags += '<span class="wflag wflag-act">' + esc(badge) + '</span>';
      }
      // A station in our queue: an accent bar, its call in bold, and what this says about it on the
      // second line, before the place. A message to us already stands out and gets none of it.
      var inv = queueInvolvementAt(d.x, qcalls, myCall, slot.ts);
      if (inv && inv.kind === 'you') inv = null;
      var st = replyState[d.id];
      var tap = decodeRowReplyable(d, slot, nowMs, st, toMeUnanswered(d, ctx.queued));
      var phase = st && st.phase !== 'refused' ? (st.undo ? 'Cancelling…' : st.phase === 'sending' ? 'Sending…' : 'Queued') : '';
      var cls = 'drow' + (tap ? ' tap' : '') + (phase ? ' queued' : '') + (inv ? ' involved' : '') +
        (!tap && !phase && !d.me && !(st && st.phase === 'refused') ? ' quiet' : '');
      var a11y = tap ? ' role=button tabindex=0 aria-label="Reply to ' + esc(senderCall || 'this station') + ': ' + esc(d.x) + '"' : '';
      return '<div class="' + cls + '" data-id="' + d.id + '"' + a11y + '>' +
        '<div class=dmsg><span class="txt ' + decodeColorClass(d) + '">' + highlightCallInText(d.x, allCalls, inv ? [inv.call] : null) +
          (d.me ? '<span class=me>&rarr; ME</span>' : '') +
          (flags ? '<span class=dflags>' + flags + '</span>' : '') + '</span>' +
          (phase ? '<span class=rbadge>' + phase + '</span>' : '') + '</div>' +
        '<span class=dsnr>' + (d.snr > 0 ? '+' : '') + d.snr + ' dB</span>' +
        '<div class=dmeta><span>DT ' + fmtDt(d.dt) + '</span>' +
          // The place, not the grid (operator request 2026-10-26): the grid is on the station's card,
          // and the place still opens the map at that grid.
          // Beside a queue phrase the place comes second, so it is the place that a narrow row cuts short.
          '<span>' + (inv ? '<span class=qtag>' + esc(involvementLabel(inv)) + '</span>' : '') +
            (theirGrid && shortLoc ? '<a class=gridlink href="#map?grid=' + encodeURIComponent(theirGrid) + '">' +
            esc(shortLoc) + '</a>' : '') + '</span><span>' + esc(dist) + '</span></div>' +
        '<span class=dchev aria-hidden=true>' + (tap ? '›' : '') + '</span>' +
        '</div>' + replyFailHtml(d.id);
    }).join('') + '</div>';
  }).join('');
}

function renderDecodesNow() {
  var rows = document.getElementById('opDecodeRows');
  var nowMs = Date.now();
  replyOpenDrawn = replyOpenSlots(decodeSlots, nowMs);
  renderDecodeControls();
  var ctx = decodeDrawCtx(nowMs);
  var shown = decodeShownSlots(decodeSlots, ctx);
  var total = shown.hidden;
  shown.slots.forEach(function (e) { total += e.shown.length; });
  document.getElementById('dvHidden').textContent = total ? (total - shown.hidden) + '/' + total : '';
  document.getElementById('dvBar').hidden = !decodeBarShown(decodeSlots);
  // What we sent, among them by time (webapp.md, What we sent): no filter hides it, and it takes no tap.
  var allSents = sentShown(sentTx, decodeSlots, nowMs);
  sentDrawn = allSents.length;  // all of them, as the tick counts them, so hiding them does not redraw every tick
  var sents = sentKept(allSents, showSent);
  var ordered = decodeListOrder(shown.slots, sents);
  var cols = decodeColsNow();
  rows.innerHTML = !cols ? decodeEntriesHtml(ordered, ctx, false)
    : decodeColumns(ordered, cols).map(function (col) {
      return '<div class=dcol data-band="' + esc(col.band) + '">' + decodeEntriesHtml(col.entries, ctx, false) + '</div>';
    }).join('');
  // The history is drawn once, but again when the view it was drawn under changes (a filter, the sort, a setting).
  if (olderViewKey !== decodeViewKey(ctx)) renderOlderDecodes(ctx);
  renderOlderMore();
  // The history line still in view after a reset (a lost poll, a reload of the state): the observer sees no change.
  if (olderMoreInView && !olderDone) loadOlderDecodes();
}

// The slot header's time: the span without the date ("14:02:30–45z"), so a
// WSJT-X-style start and an age counted from the end both read true, on one line.
function fmtSlotTime(slot) {
  return fmtSlotSpan(slot).replace(/^\d{4}-\d{2}-\d{2} /, '');
}

// A decode in an FT4 batch beside FT8: this station transmits FT8, and FT4 replies are row grqg's. Asked before
// the frequency check, whose advice (tune to FT4's dial) would be wrong here. The main board refuses too.
function tryReply(id) {
  var why = replyTooOld(id) || replyFrequencyMismatch(id);
  if (why) {
    alert(why);
    return;
  }
  if (!swrStopAsk(swrTrack, confirm)) return;
  sendReply(id);
}

// ===================== Operate: reply feedback (webapp.md, Decode rows and tap to reply) =====================
// replyState[decodeId] = {phase: 'sending' | 'queued' | 'refused', call, reason, ts, seen, undo}.
// The sidekick holds the POST until the main board accepts or refuses, so the answer takes
// about a second; the row says "Sending…" at once, and a dashed placeholder stands in the queue
// until the main board's QUEUE_ENTRY for the same call arrives (matched on the call, no
// protocol change). No entry within REPLY_ENTRY_WAIT_MS is a refusal, shown with Retry.
var replyState = {};
var REPLY_ENTRY_WAIT_MS = 10000;

function replyFailHtml(id) {
  var st = replyState[id];
  return st && st.phase === 'refused'
    ? '<div class=rfail><span>' + esc(st.reason) + '</span><button type=button class=rretry data-id="' + id + '"' +
      (writesEnabled ? '' : ' disabled') + '>Retry</button></div>'
    : '';
}

// "Queued K4XYZ · Undo" for a few seconds after a reply is taken. Undo cancels that entry
// (POST /api/queue/cancel); one not in the queue yet is cancelled the moment it arrives
// (reconcileReplies()).
var UNDO_TOAST_MS = 5000;
function showUndoToast(id, call) {
  showToast('Queued ' + call, 'Undo', function () { undoReply(id); }, UNDO_TOAST_MS, false);
}
function queueEntryIdFor(call) {
  var ids = Object.keys(queue).filter(function (id) { return queue[id].dxcall === call; });
  return ids.length ? ids[0] : '';
}
function cancelReplyEntry(eid, call) {
  radioPost('/api/queue/cancel', eid, 'Cancelling ' + call + '…')
    .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
}
function undoReply(id) {
  var st = replyState[id];
  if (!st || st.phase !== 'queued') return;
  var eid = queueEntryIdFor(st.call);
  if (eid) {
    delete replyState[id];
    cancelReplyEntry(eid, st.call);
  } else {
    st.undo = true;
  }
  renderDecodes();
  renderQueue();
}

function decodeById(id) {
  for (var i = 0; i < decodeSlots.length; i++) {
    for (var k = 0; k < decodeSlots[i].length; k++) {
      if (String(decodeSlots[i][k].id) === String(id)) return decodeSlots[i][k];
    }
  }
  return null;
}

function queueHasCall(call) {
  return Object.keys(queue).some(function (id) { return queue[id].dxcall === call; });
}

// Resolves to why the reply was not taken, or '' when it was. `ofCall` names the station when the decode is not
// among those on screen (the card's Call).
async function sendReply(id, ofCall) {
  if (mainBoardAway()) {
    failMsg(noMainText());
    return noMainText();
  }
  if (!MicroFT8Pairing.getToken()) {
    failMsg('Press the button on the sidekick first.');
    MicroFT8Pairing.needsReauth();
    return 'Press the button on the sidekick first.';
  }
  var d = decodeById(id);
  var call = ofCall || (d && extractSenderCall(d.x)) || '';
  replyState[id] = { phase: 'sending', call: call, reason: '', ts: Date.now(), seen: false };
  renderDecodes(true);
  var reason = '';
  try {
    var r = await MicroFT8Pairing.authFetch('/api/queue/reply', { method: 'POST', body: String(id) });
    if (r.status == 401) {
      MicroFT8Pairing.needsReauth();
      reason = 'Press the button on the sidekick.';
    } else {
      var j = await r.json().catch(function () { return {}; });
      if (!r.ok || j.ok === false) reason = j.why || ('refused (' + r.status + ')');
    }
  } catch (e) {
    reason = String(e && e.message ? e.message : e);
  }
  if (reason) {
    replyState[id] = { phase: 'refused', call: call, reason: reason, ts: Date.now(), seen: false };
    renderDecodes(true);
    return reason;
  }
  // Accepted. A call already in the queue is highlighted instead of getting a placeholder, and
  // gets no Undo: cancelling would end the QSO that was already there.
  replyState[id] = { phase: 'queued', call: call, reason: '', ts: Date.now(), seen: queueHasCall(call) };
  if (replyState[id].seen) flashQueueCall(call);
  else showUndoToast(id, call || 'reply');
  renderDecodes(true);
  renderQueue();
  return '';
}

// ---- The callsign card's Call (webapp.md, the callsign card: Call; callinfo.js, fillCallRow()) ----
// Why a station cannot be called from a heard row now, or ''. A call goes out on the channel the row was heard
// on, so one the station no longer listens to is refused here, as replyFrequencyMismatch() refuses a decode row.
function cardCallRefusal(r) {
  if (!writesEnabled) return 'Press the button on the sidekick to call';
  var mode = r.sl === 75 ? 'FT4' : 'FT8', khz = (r.fq || 0) / 1000;
  var chans = listenedChannels(lastCfg);
  if (!khz || !chans.length) return '';
  if (chans.some(function (c) { return c.mode === mode && Math.abs(c.khz - khz) < 0.05; })) return '';
  var hb = khzToBand(khz);
  return 'Not listening on ' + (hb ? hb.name + ' ' : '') + mode + ' now';
}
// Sends it, as a tap on a decode row does: the question after a high-SWR stop, then the reply. Resolves to why
// not, or ''.
function cardCall(r, call) {
  if (!swrStopAsk(swrTrack, confirm)) return Promise.resolve('Not sent');
  return sendReply(r.s, call);
}

// Placeholders: one per call that has an accepted reply and no queue entry yet.
function pendingReplyCalls() {
  var calls = [];
  Object.keys(replyState).forEach(function (id) {
    var st = replyState[id];
    if (st.phase === 'queued' && !st.seen && !st.undo && st.call && calls.indexOf(st.call) < 0) calls.push(st.call);
  });
  return calls;
}

var flashCalls = {};
function flashQueueCall(call) {
  flashCalls[call] = true;
  setTimeout(function () { delete flashCalls[call]; renderQueue(); }, 1500);
}

// Runs on every queue render and once a second: the entry arriving retires the placeholder (or,
// after Undo, is cancelled); the entry going away makes the row tappable again; no entry in time
// is a refusal, or after Undo simply nothing to cancel.
function reconcileReplies() {
  var changed = false, now = Date.now();
  Object.keys(replyState).forEach(function (id) {
    var st = replyState[id];
    if (st.phase !== 'queued') return;
    var has = queueHasCall(st.call);
    if (st.undo && (has || now - st.ts > REPLY_ENTRY_WAIT_MS)) {
      if (has) cancelReplyEntry(queueEntryIdFor(st.call), st.call);
      delete replyState[id];
      changed = true;
    }
    else if (has && !st.seen) { st.seen = true; changed = true; }
    else if (!has && st.seen) { delete replyState[id]; changed = true; }
    else if (!has && !st.seen && now - st.ts > REPLY_ENTRY_WAIT_MS) {
      replyState[id] = { phase: 'refused', call: st.call, reason: 'The main board did not queue it.',
                         ts: now, seen: false };
      changed = true;
    }
  });
  return changed;
}

function replyTooOld(decodeId) {
  for (var i = 0; i < decodeSlots.length; i++) {
    for (var k = 0; k < decodeSlots[i].length; k++) {
      if (String(decodeSlots[i][k].id) === String(decodeId)) {
        return slotReplyOpen(decodeSlots[i], Date.now()) ? null
          : 'That decode is from an older slot. Reply to a newer decode from the same station.';
      }
    }
  }
  return null;
}

// A reply goes out on a channel the station listens to, so a decode heard on a
// frequency no channel is on now (before a band or frequency change) is refused
// with a dialog instead (operator request 2026-09-28). The decode's side is the
// main board's (fq, else its slot's label); the channels are the latest config's.
// Null when a channel matches, or when either is unknown and there is nothing
// to compare.
function replyFrequencyMismatch(decodeId) {
  var slot = null, decode = null;
  for (var i = 0; i < decodeSlots.length && !decode; i++) {
    for (var k = 0; k < decodeSlots[i].length; k++) {
      if (String(decodeSlots[i][k].id) === String(decodeId)) {
        slot = decodeSlots[i];
        decode = decodeSlots[i][k];
        break;
      }
    }
  }
  var who = (decode && extractSenderCall(decode.x)) || 'This station';
  // The decode's own frequency from a v2 host, else its slot's label.
  var heard = (decode && decode.fq) || (slot ? parseFloat(slot.freqKhz) : NaN);
  // A reply goes out on the channel the decode was heard on (autoseq.md, The queue): one listened to at its
  // frequency in its mode, on any band (webapp.md, Band and frequency).
  var mode = slot ? slotMode(slot) : 'FT8';
  var chans = listenedChannels(lastCfg);
  if (!chans.length || !heard) return null;
  if (chans.some(function (c) { return c.mode === mode && Math.abs(c.khz - heard) < 0.05; })) return null;
  if (!chans.some(function (c) { return c.mode === mode; })) {
    return who + ' was heard on ' + mode + ', and the station is not listening to ' + mode +
      ' now. Add an ' + mode + ' channel in the radio drawer to reply.';
  }
  var hb = khzToBand(heard);
  var same = chans.filter(function (c) { return c.mode === mode && hb && c.band === hb; })[0];
  if (!same) {
    return who + ' was heard on ' + fmtSlotFreqMHz(heard) + ' MHz, and the station is not listening to ' +
      (hb ? hb.name + ' ' : '') + mode + ' now. Add the channel in the radio drawer to reply.';
  }
  return who + ' was heard on ' + fmtSlotFreqMHz(heard) + ' MHz, and the station listens to ' + hb.name + ' ' + mode +
    ' on ' + fmtSlotFreqMHz(same.khz) + ' MHz now. Tune back to ' + fmtSlotFreqMHz(heard) + ' MHz to reply.';
}

// What ran as app.html's script loaded, run from there at the same place.
function opDecodesInit() {
  window.addEventListener('resize', placeDvPanel);
  // The on-screen keyboard coming and going resizes the visual viewport, not the window.
  if (window.visualViewport) {
    window.visualViewport.addEventListener('resize', placeDvPanel);
    window.visualViewport.addEventListener('scroll', placeDvPanel);
  }

  Object.keys(DV_PANELS).forEach(function (pillId) {
    var panel = DV_PANELS[pillId], sheet = document.getElementById(panel.sheet), rows = dvRows(sheet);
    rows.forEach(function (b) {
      // A menu closes on its choice, unless the row says it has more to ask (tap() returns false).
      b.onclick = function () { if (panel.tap(rows, b) !== false && panel.menu) closeDvPanel(true); };
    });
    // The sheet itself is the clear layer over the bar and the dimmed area below it. A tap on the open panel's own
    // pill, under that layer, closes it unchanged, as a second tap on a menu's button does (maintainer, 2026-11-28);
    // Filter's ticks then go as Cancel's do. Elsewhere outside, Sort and Rows close and Filter waits.
    sheet.addEventListener('click', function (ev) {
      if (ev.target !== sheet && !ev.target.classList.contains('dvpback')) return;
      if (dvOpen && dvOpen.sheet === sheet && dvTapOnPill(ev, dvOpen.pill)) { closeDvPanel(false); return; }
      if (panel.menu || panel.live) closeDvPanel(false);
    });
    if (!(panel.menu || panel.live)) {
      sheet.querySelector('[data-act=apply]').onclick = function () { closeDvPanel(true); };
      sheet.querySelector('[data-act=cancel]').onclick = function () { closeDvPanel(false); };
    }
    // A panel whose button does something else too opens it itself (own: Tune, op_radio.js).
    if (!panel.own) document.getElementById(pillId).onclick = function () { openDvPanel(pillId); };
  });

  document.addEventListener('keydown', function (ev) {
    if (ev.key === 'Escape' && dvOpen) { ev.preventDefault(); closeDvPanel(false); }
  });

  (function () {
    var list = document.getElementById('opDecodeRows'), timer = null;
    var later = function () { clearTimeout(timer); timer = setTimeout(flushDeferredDecodes, DECODE_HOLD_MS + 20); };
    var down = function () { decodeTouch.down = true; };
    var up = function () { decodeTouch.down = false; decodeTouch.upAt = Date.now(); later(); };
    list.addEventListener('touchstart', down, { passive: true });
    list.addEventListener('touchend', up, { passive: true });
    list.addEventListener('touchcancel', up, { passive: true });
    list.addEventListener('mousedown', down);
    window.addEventListener('mouseup', function () { if (decodeTouch.down) up(); });
    document.getElementById('view-operate').addEventListener('scroll', function () {
      decodeTouch.scrollAt = Date.now();
      later();
    }, { passive: true });
  })();

  // One listener for every row, so a row rebuilt by a poll never loses its tap.
  ['opDecodeRows', 'opDecodeOlder'].forEach(function (id) {
    var list = document.getElementById(id);
    list.addEventListener('click', function (ev) {
      var retry = ev.target.closest('.rretry');
      if (retry) { tryReply(retry.getAttribute('data-id')); return; }
      var link = ev.target.closest('.callink, .gridlink');
      var row = ev.target.closest('.drow');
      var act = decodeTapAction(!!link, !!(row && row.classList.contains('tap')));
      if (act === 'link') {
        // A grid link is an anchor to the map and navigates on its own.
        if (link.classList.contains('callink')) showCallInfo(link.getAttribute('data-call'));
      } else if (act === 'reply') {
        tryReply(row.getAttribute('data-id'));
      }
    });
    list.addEventListener('keydown', function (ev) {
      if (ev.key !== 'Enter' && ev.key !== ' ') return;
      var row = ev.target.closest && ev.target.closest('.drow.tap');
      if (!row || ev.target !== row) return;
      ev.preventDefault();
      tryReply(row.getAttribute('data-id'));
    });
  });

  setInterval(function () {
    if (reconcileReplies()) { renderDecodes(); renderQueue(); }
  }, 1000);

  // A button drawn a moment before its slot aged out can still be tapped; the
  // same rule refuses it (slotReplyOpen()). Coming back to a tab that stayed
  // open redraws at once, so buttons from before the break never show.
  document.addEventListener('visibilitychange', function () {
    if (document.visibilityState === 'visible') renderDecodes(true);
  });
}
