// Operate's polls (docs/architecture/webapp.md, Operate: event poll; docs/architecture/decode.md, The heard
// ring): the event poll and the decodes' batching, the live config poll, and the decodes from the heard ring,
// the rest of the two-minute window and the history older than it.
//
// One of Operate's files (docs/architecture/webapp.md, Build: The script by area): plain globals, as helpers.js's
// are, since Operate's parts call each other throughout. Loading it only defines; opPollInit() is what ran as
// the script loaded (the history line's observer), and app.html calls it where that was. Its boot starts the polls.

// ===================== Operate: event poll =====================
// Same polled /api/events?since= shape as /log's viewer (docs/architecture/sidekick.md (Port A)):
// a poll cannot wedge the server the way a long-lived stream could.

var evSeq = 0;
// The open batch of each mode, by its slot length (e.sl: 150 FT8, 75 FT4; 0 from a host that does not
// say): this poll's new decodes of that mode, sorted then merged in. One a mode, because FT8's and FT4's
// decodes arrive interleaved while FT4 is decoded beside FT8, and a decode of the other mode is no sign
// that a slot ended: one open batch for both split an FT8 slot in two around an FT4 decode
// (bench, 2026-11-16). Each keeps its slot index from a v2 host (e.si, 0 if none) and the slot
// parity (SLOT_STATE's `sp`, flips once per real 15 s FT8 slot), so a poll response spanning more than
// one real slot (a lagging or backgrounded tab catching up) still renders as separate batches rather
// than one merged list, which read as the same decode appearing twice with different SNRs (2026-09-26).
var pendingBatches = {};

function newPendingBatch(sl) {
  return { decodes: [], sp: null, si: 0, sl: sl };
}

// Closes every mode's open batch, the oldest slot first, so the newest is on top.
function flushDecodeBatches() {
  Object.keys(pendingBatches)
    .map(function (k) { return pendingBatches[k]; })
    .sort(function (a, b) { return a.si * (a.sl || 150) - b.si * (b.sl || 150); })
    .forEach(flushDecodeBatch);
  pendingBatches = {};
}

// One slot's decodes as the list's slots: one per dial frequency they were heard on, each sorted, with its end
// time, length, frequency and band. Shared by a live batch and a slot read from the heard ring.
function batchSlots(decodes, si, sl) {
  var slots = [];
  if (!decodes.length) return slots;
  // The slot's end time, on the :00/:15/:30/:45 grid, when the host names the
  // slot (Port A v2), so a batch that just arrived reads "0 s ago" (operator
  // decision 2026-09-28); the arrival time otherwise.
  var endMs = si
    ? (si + 1) * (sl || 150) * 100
    : Date.now();
  // One entry per dial frequency the host reports: a slot retuned partway
  // through reads as two batches with the same time, each decode under the
  // frequency it was heard on. Nothing is dropped. Without a frequency from
  // the host, the latest config labels the batch, as before.
  var byFreq = {};
  var order = [];
  // A decode the host has no frequency for (fq 0: the slot began before the
  // first tune it has on record, as after a reboot or a CAT reconnect) is not
  // a different frequency from its slot-mates; it joins the first one the host
  // did name, so one slot does not read as two batches under the same label.
  var named = '0';
  decodes.some(function (d) { if (d.fq) { named = String(d.fq); return true; } });
  decodes.forEach(function (d) {
    var k = String(d.fq || 0);
    if (k === '0') k = named;
    if (!byFreq[k]) { byFreq[k] = []; order.push(k); }
    byFreq[k].push(d);
  });
  order.forEach(function (k) {
    var slot = byFreq[k];
    slot.sort(decodeSortCmp);
    slot.ts = endMs;
    slot.lenMs = si ? (sl || 150) * 100 : 0;
    slot.freqKhz = k !== '0' ? k : (lastCfg.freq_khz || '');
    slot.band = k !== '0' ? '' : (lastCfg.band_name || ''); // '' = named from freqKhz when drawn
    slots.push(slot);
  });
  return slots;
}

function flushDecodeBatch(batch) {
  var decodes = batch.decodes;
  if (!decodes.length) return;
  // A slot whose decodes ran across two polls closes in two batches: the second joins the first, not a second slot
  // with the same time (bench, 2026-11-28: one slot listed twice, and in the history after it aged).
  batchSlots(decodes, batch.si, batch.sl).forEach(function (slot) {
    var key = slotKeyOf(slot);
    var same = key && decodeSlots.filter(function (s) { return slotKeyOf(s) === key && s.freqKhz === slot.freqKhz; })[0];
    if (same) {
      // Only messages it lacks: the fill may have read the slot from the ring before its events arrived, and a
      // message is never listed twice in one slot (the main board's list dedupes them too).
      var have = {};
      same.forEach(function (d) { have[d.x] = true; });
      slot.forEach(function (d) {
        if (have[d.x]) {
          // The newer copy wins: a live event carries the decode ID a reply needs, which a row from the ring lacks,
          // and what the log knows of its sender now.
          same.forEach(function (o) { if (o.x === d.x) Object.assign(o, d); });
        } else {
          same.push(d);
        }
      });
      same.sort(decodeSortCmp);
    } else {
      decodeSlots.unshift(slot);
    }
  });
  var kept = trimDecodeSlots(decodeSlots);
  var dropped = decodeSlots.filter(function (slot) { return kept.indexOf(slot) < 0; });
  decodeSlots = kept;
  ageIntoOlder(dropped);
  recordDecodeBatch(decodes.length);
  batch.decodes = [];
  batch.sp = null;
  batch.si = 0;
}

// USB_STATUS's `kind` is UsbCKind's own wire value (usb_c_presence.h):
// 0=QmxQdx, 1=EspressifRom (the sidekick, mid its own flash workflow),
// anything else is a device this app has no name for -- shown as vid/pid
// (hex, matching how a USB descriptor is normally written) rather than
// pretending "Other" means something to the operator.
var USB_KIND_NAMES = { 0: 'QMX', 1: 'Sidekick (flash mode)' };
function hex4(n) {
  return ('0000' + ((n | 0) & 0xFFFF).toString(16)).slice(-4).toUpperCase();
}
function fmtUsbDevice(kind, vid, pid) {
  return USB_KIND_NAMES[kind] || ('VID ' + hex4(vid) + ' PID ' + hex4(pid));
}

function applyEvent(e) {
  if (e.d === 1) {
    // A v2 host names the slot each decode was recorded in (e.si), so a new
    // slot starts a new batch exactly. Without it, a flip of SLOT_STATE's
    // parity is the only sign of a new slot.
    var si = e.si || 0;
    var sp = slotState ? slotState.sp : null;
    var sl = e.sl || 0;
    var open = pendingBatches[sl] || (pendingBatches[sl] = newPendingBatch(sl));
    var laterSlot = si ? si !== open.si : (sp !== null && sp !== open.sp);
    if (open.decodes.length && laterSlot) {
      flushDecodeBatch(open); // this decode is from a later real slot than its mode's open batch
    }
    open.sp = sp;
    open.si = si;
    noteBandEvent(band, e, SLOT_MS, barChannels(lastCfg)); // counts toward the clock cue
    // fq: the dial, in kHz to 0.1, at the middle of this decode's signal; 0
    // when the host does not know it.
    open.decodes.push({ id: e.id, dt: e.dt, hz: e.hz, snr: e.snr, x: e.x,
                          me: !!e.me, cq: !!e.cq, rq: !!e.rq, wk: e.wk,
                          fq: e.fq ? Math.round(e.fq / 100) / 10 : 0 });
    noteHeardRows([e]);     // when and where its sender was heard, for the map
    learnCallsignGrid(e.x); // opportunistic, regardless of who this was addressed to
    // A CQ POTA/SOTA is an activation whether or not it is spotted (callinfo.js, learnCq()).
    if (typeof CallInfo !== 'undefined') CallInfo.learnCq(e.x, e.fq ? e.fq / 1000 : 0, (e.sl || 0) === 75 ? 'FT4' : 'FT8',
                                          e.t ? e.t * 1000 : Date.now());
    // Held only while reporting is on (pskrTick(); webapp.md, Spotting).
    if (typeof SettingsUi.pskrReporter() !== 'undefined') SettingsUi.pskrReporter().note(PskrReport.spotOf(e, extractSenderCall));
  } else if (e.d === 2) {
    if (e.st === QUEUE_STATE_IDLE) {
      delete queue[e.eid]; // IDLE is the removal signal (docs/architecture/webapp.md (Screens))
    } else {
      queue[e.eid] = { dxcall: e.x, state: e.st, tries_sent: e.ts, try_limit: e.tl,
                       parity: e.p | 0, custom: !!e.cu, lastSeenMs: Date.now(),
                       // The mode it transmits in (0 FT8, 1 FT4), its dial, which names its band
                       // (rxBandOffEnds()), and its held TX offset, which nothing reads yet.
                       mode: e.md | 0, dial_hz: e.fq || 0, offset_hz: e.off | 0,
                       since: queue[e.eid] && queue[e.eid].dxcall === e.x ? queue[e.eid].since : Date.now() };
    }
  } else if (e.d === 3) {
    slotState = { sp: e.sp, hz: e.hz, md: e.md | 0 };
    if (!e.t) clockUnsetSeen();
  } else if (e.d === 4) {
    // The channel on the air is the station's to name (md, fq: its mode, 0 FT8 or 1 FT4, and its dial), as a queue
    // entry's is; fq 0 for none.
    var hud = { active: !!e.active, aborted: !!e.aborted, wrblk: !!e.wrblk, nk: !!e.nk,
                pw: e.pw, swr: e.swr, batt: e.batt, hz: e.hz, reason: e.reason || '', x: e.x,
                mode: e.md | 0, dial_hz: e.fq || 0 };
    sentTx = noteSentTx(sentTx, e, { prevActive: !!(txHud && txHud.active), mode: txModeOf(hud, slotState),
                                     tune: yn(lastCfg.tune) === 'yes', nowMs: Date.now() });
    if (e.active && !(txHud && txHud.active)) {
      txKeyedAt = Date.now();
      if (LogUi.txLogsQso(e.x)) LogUi.kickLogRefresh(e.t ? e.t * 1000 : 0);  // the station's time, when it logged it
    }
    txHud = hud;
    lastTxHudEventMs = Date.now();
    noteTxHud(swrTrack, txHud);
    if (txHud.active) PskrLive.noteTx();
  } else if (e.d === 8 || e.d === 9) {
    noteBandEvent(band, e, SLOT_MS, barChannels(lastCfg));
  } else if (e.d === 7) {
    // The radio told the main board its state changed (AI2;): a knob turn, a mode or split change,
    // TX starting or ending. Put it where the poll would, so the bar follows at once; the next
    // poll carries the same values.
    applyRadioPush(lastCfg, e);
    renderRadioBar();
  } else if (e.d === 5) {
    // Pushed the instant the main board's own USB host sees it -- not inferred from
    // cat_ready/audio_rx going stale on the next poll, and not a string match
    // on the on-screen toast's text (see PORTA_EVT_USB_STATUS's own comment
    // in porta_proto.h for why that would have been the wrong call). Shown
    // for any device, not just the radio: an unrecognized device attaching
    // is exactly the case worth a name-or-vid/pid banner for, same as the
    // radio disconnecting is.
    usbState = { present: !!e.present, kind: e.kind, vid: e.vid, pid: e.pid };
    renderRadioBar();
  }
}

// The sidekick's one button, held toward the AP reset: the events reply carries the seconds held
// (`hold`, 0 when not, of `hold_of`). From the second second a card says to keep holding, so a short
// pairing press never shows it; at the last second it becomes the same wait-and-reload card a Save uses.
// Letting go early closes it. It only opens over an idle page, never over another card.
var holdCardOpen = false;  // the total comes from the sidekick (`hold_of`), not from here
// The default network, quoted, for a card that says which network to join.
function apDefaultQuoted() {
  return SettingsUi.apDefaultName() ? '\u201C' + SettingsUi.apDefaultName() + '\u201D'
                       : 'the network whose name starts \u201Cmicro-ft8.local\u201D';
}
function startHoldReset() {
  holdCardOpen = false;
  document.getElementById('resetWaitCancel').hidden = true;
  SettingsUi.waitForSetupPage({
    title: 'Resetting the sidekick\u2019s WiFi',
    hint: 'The sidekick is restarting with its default WiFi name and no password. On your phone, open ' +
      'Settings \u203A WiFi and join ' + apDefaultQuoted() + '. This page reopens by itself once you are connected.',
    reload: true,
    giveUp: 'Join ' + apDefaultQuoted() + ' in your phone\u2019s WiFi settings, then reload this page.'
  });
}
function updateResetHold(hold, of) {
  var box = document.getElementById('resetWait');
  if (!(of > 0)) return;
  if (hold >= of) {
    if (holdCardOpen) startHoldReset();
    return;
  }
  if (hold >= 2) {
    if (!holdCardOpen) {
      if (!box.hidden) return;
      holdCardOpen = true;
      document.getElementById('resetWaitOk').hidden = true;
      document.getElementById('resetWaitCancel').hidden = true;
      box.classList.remove('done');
      document.getElementById('resetWaitTitle').textContent = 'Reset the sidekick\u2019s WiFi?';
      box.hidden = false;
    }
    document.getElementById('resetWaitText').textContent =
      'Keep holding the button on the sidekick to reset its WiFi name and password to the defaults (' + hold +
      ' of ' + of + ' seconds). Let go to cancel.';
    return;
  }
  if (holdCardOpen) {
    holdCardOpen = false;
    box.hidden = true;
  }
}

// ---- The history: older than the two minutes, from the heard ring, drawn once (row ngft) ----
// Slots and sent lines as the live list keeps them, newest first and newest last. Read a page at a time as the list
// scrolls to #opDecodeMore; a slot that leaves the two minutes moves to its top once it has begun. Cleared with the
// live state. Kept in memory as long as the page is open: the field check decides whether that needs a cap.
var olderSlots = [];
var olderSent = [];
var olderBefore = 0;      // the ring's seq to read older than, 0 before the first page
var olderCarry = [];      // the last page's oldest slot's rows, held back: the next page may hold the rest of it
var olderDone = false;    // the ring's oldest is in
var olderLoading = false;
var olderSince = 0;       // where the ring's history starts (UTC seconds), from its last page
var olderViewKey = '';
// A load reads on until it has this many rows to show, or the end: about three screens, so a reader scrolling on
// stays ahead of it (maintainer, 2026-11-28: a pause at each screen's end while one screen loaded at a time).
var OLDER_ROWS_WANTED = 72;
var OLDER_PAGES_MAX = 40;                   // two minutes of full slots are 32 pages: past them in one load

function decodeViewKey(ctx) {
  var cols = decodeColsNow();
  return JSON.stringify([ctx.viewNow, showBearing, showQueueMarks, showWorkedMarks, showHeardMarks, showSent,
                         cols ? cols.map(function (p) { return p.keys; }) : null]);
}
// Puts a run of the history into #opDecodeOlder: all of it (`where` null), or added at its top ('afterbegin') or its
// end ('beforeend'). With a column per band (decodeColsNow()), each entry goes to its band's column, as the live
// list's do; the view's key holds the columns, so a change of them draws the history again whole.
function olderPut(entries, ctx, where) {
  var el = document.getElementById('opDecodeOlder');
  if (!el) return;
  var cols = decodeColsNow();
  if (!cols) {
    var html = decodeEntriesHtml(entries, ctx, true);
    if (where) el.insertAdjacentHTML(where, html); else el.innerHTML = html;
    return;
  }
  var parts = decodeColumns(entries, cols);
  if (!where) {
    el.innerHTML = !entries.length ? '' : parts.map(function (col) {
      return '<div class=dcol data-band="' + esc(col.band) + '">' + decodeEntriesHtml(col.entries, ctx, true) + '</div>';
    }).join('');
    return;
  }
  if (!el.children.length) { olderPut(entries, ctx, null); return; }
  parts.forEach(function (col, i) {
    if (col.entries.length) el.children[i].insertAdjacentHTML(where, decodeEntriesHtml(col.entries, ctx, true));
  });
}
function olderStarted() {
  return olderSlots.length > 0 || olderSent.length > 0;
}
function resetOlderDecodes() {
  olderSlots = [];
  olderSent = [];
  olderBefore = 0;
  olderCarry = [];
  olderDone = false;
  olderSince = 0;
  olderViewKey = '';
  var el = document.getElementById('opDecodeOlder');
  if (el) el.innerHTML = '';
  renderOlderMore();
}
function renderOlderDecodes(ctx) {
  ctx = ctx || decodeDrawCtx(Date.now());
  olderViewKey = decodeViewKey(ctx);
  olderPut(olderSlots.length || olderSent.length
    ? decodeListOrder(decodeShownSlots(olderSlots, ctx).slots, sentKept(olderSent, showSent)) : [], ctx, null);
}
function renderOlderMore() {
  var more = document.getElementById('opDecodeMore');
  if (!more) return;
  more.hidden = !decodeSlots.length;
  more.textContent = !olderDone ? 'Loading older decodes\u2026'
    : olderSince ? 'The station\u2019s history starts at ' + fmtUtcSecs(olderSince * 1000).replace(/\.\d/, '') : 'No older decodes';
}
// Appends a run of slots and sent lines, older than those shown, under the history.
function appendOlder(slots, sents) {
  if (!slots.length && !sents.length) return;
  olderSlots = olderSlots.concat(slots).sort(function (a, b) { return b.ts - a.ts; });
  olderSent = olderSent.concat(sents).sort(function (a, b) { return a.ts - b.ts; });
  var ctx = decodeDrawCtx(Date.now());
  if (olderViewKey !== decodeViewKey(ctx)) { renderOlderDecodes(ctx); return; }
  olderPut(decodeListOrder(decodeShownSlots(slots, ctx).slots, sents), ctx, 'beforeend');
}
// A slot leaving the two minutes, with the sent lines no longer shown beside it, goes to the history's top, once
// the history has begun: an operator who never scrolled back holds no more than the two minutes.
function ageIntoOlder(dropped) {
  if (!dropped.length || !olderStarted()) return;
  var top = Math.max(olderSlots.length ? olderSlots[0].ts : 0, olderSent.length ? olderSent[olderSent.length - 1].ts : 0);
  var upTo = Math.max.apply(null, dropped.map(function (sl) { return sl.ts; }));
  var sents = sentTx.filter(function (l) {
    return l.ts > top && l.ts <= upTo && !olderSent.some(function (o) { return o.ts === l.ts && o.md === l.md; });
  });
  // A slot the history already holds takes the live copy's place there, never a second place.
  var keys = {};
  dropped.forEach(function (sl) { var k = slotKeyOf(sl); if (k) keys[k] = true; });
  var held = olderSlots.length;
  olderSlots = olderSlots.filter(function (sl) { return !keys[slotKeyOf(sl)]; });
  if (olderSlots.length !== held) olderViewKey = '';
  olderSlots = dropped.concat(olderSlots).sort(function (a, b) { return b.ts - a.ts; });
  olderSent = olderSent.concat(sents).sort(function (a, b) { return a.ts - b.ts; });
  var ctx = decodeDrawCtx(Date.now());
  if (olderViewKey !== decodeViewKey(ctx)) { renderOlderDecodes(ctx); return; }
  olderPut(decodeListOrder(decodeShownSlots(dropped, ctx).slots, sents), ctx, 'afterbegin');
}
// The ring's rows older than the live list's oldest slot and not already shown, as the history's slots and sent
// lines. Pure, for the tests.
function olderFromRows(rows, liveOldestTs, have, sentHave, myCall) {
  var older = rows.filter(function (r) { return r.si && (r.si + 1) * (r.sl || 150) * 100 < liveOldestTs; });
  return { slots: historySlots(older, have, -Infinity, myCall), sents: mergeRingSentAll(sentHave, older) };
}
// Takes the rows of the oldest slot, by 'si:sl', out of `rows` (newest first) and returns them.
function splitOldestSlot(rows) {
  if (!rows.length) return [];
  var r = rows[rows.length - 1], key = r.si + ':' + (r.sl || 150);
  var held = rows.filter(function (x) { return x.si + ':' + (x.sl || 150) === key; });
  for (var i = rows.length - 1; i >= 0; i--) if (rows[i].si + ':' + (rows[i].sl || 150) === key) rows.splice(i, 1);
  return held;
}
// mergeRingSent() without its cap: the history keeps every line.
function mergeRingSentAll(sentHave, rows) {
  var out = [];
  rows.forEach(function (r) {
    if (!r.tx || !r.si) return;
    var lenMs = (r.sl || 150) * 100, md = r.sl === 75 ? 'FT4' : 'FT8', ts = (r.si + 1) * lenMs;
    if (sentHave.some(function (l) { return l.ts === ts && l.md === md; }) || out.some(function (l) { return l.ts === ts && l.md === md; })) return;
    out.push({ x: r.x, hz: r.hz | 0, md: md, ts: ts, lenMs: lenMs, st: RING_SENT_STATE[r.tx] || 'sent', reason: '',
               t0: ts - lenMs + 500, ring: 1 });
  });
  return out.sort(function (a, b) { return a.ts - b.ts; });
}
async function loadOlderDecodes() {
  // Not before the window's fill for this live state is done: it hands the history the pages it read
  // (fillDecodeHistory()), so the history goes on from there and reads none of them again.
  if (olderLoading || olderDone || historyGen !== liveGen || !decodeSlots.length) return;
  olderLoading = true;
  var gen = liveGen;
  try {
    var got = 0;
    for (var page = 0; page < OLDER_PAGES_MAX && got < OLDER_ROWS_WANTED; page++) {
      var ac = new AbortController();
      var timer = setTimeout(function () { ac.abort(); }, LIVE_POLL_TIMEOUT_MS);
      var j;
      try {
        var r = await fetch('/api/heard?take=' + HISTORY_PAGE_ROWS + (olderBefore ? '&before=' + olderBefore : ''),
                            { cache: 'no-store', signal: ac.signal });
        j = await r.json();
      } finally {
        clearTimeout(timer);
      }
      if (!j || !j.ok || gen !== liveGen) return;
      var pageRows = j.decodes || [];
      learnHistoryGrids(pageRows);
      if (j.since) olderSince = j.since;
      if (pageRows.length) olderBefore = pageRows[pageRows.length - 1].s;
      var last = !pageRows.length || !(j.more || j.cut) || j.lost;
      // A slot's rows can run across two pages: the oldest slot of this page waits for the next (bench, 2026-11-28:
      // the rest of each split slot was dropped as a slot already shown, a QSO's replies with it).
      var rows = olderCarry.concat(pageRows);
      olderCarry = last ? [] : splitOldestSlot(rows);
      var liveOldest = Math.min.apply(null, decodeSlots.map(function (sl) { return sl.ts; }));
      var have = {};
      decodeSlots.concat(olderSlots).forEach(function (sl) { var k = slotKeyOf(sl); if (k) have[k] = true; });
      // Lines the live list shows, or the history has: a line of sentTx past the two minutes goes in the history.
      var shownSent = sentShown(sentTx, decodeSlots, Date.now()).concat(olderSent);
      var add = olderFromRows(rows, liveOldest, have, shownSent, lastCfg.call);
      got += add.slots.reduce(function (n, sl) { return n + sl.length; }, 0) + add.sents.length;
      appendOlder(add.slots, add.sents);
      if (last) { olderDone = true; break; }
    }
  } catch (e) {
    // No answer: the line stays, and the next time it comes into view it asks again.
  } finally {
    olderLoading = false;
    renderOlderMore();
  }
  if (!olderDone && olderMoreInView) loadOlderDecodes();
}
var olderMoreInView = false;

// ---- The rest of the window from the heard ring (docs/architecture/decode.md, The heard ring) ----
// A ring row as a decode event, in /api/events' shape. It is given no decode ID, so it is never offered for a
// reply (decodeRowReplyable()), though its `s` is the ID the main board would answer to; `me` comes from its text, the call it is addressed to being its first.
function heardRowEvent(r, myCall) {
  var first = String(r.x || '').split(/\s+/)[0].replace(/^<|>$/g, '').toUpperCase();
  return { d: 1, x: r.x, snr: r.snr, hz: r.hz, dt: r.dt, cq: r.cq ? 1 : 0, wk: r.wk | 0, si: r.si, sl: r.sl,
           // The dial in kHz to 0.1, as applyEvent() keeps a live decode's: the ring's is in Hz (bench, 2026-11-28: a
           // slot from the ring was headed "FT8 · 14074.000 MHz", with no band, and never matched its live twin).
           fq: r.fq ? Math.round(r.fq / 100) / 10 : 0,
           id: 0, me: myCall && first === String(myCall).toUpperCase() ? 1 : 0, rq: 0, t: 0 };
}
// The list's slots for ring rows: those of slots not already kept (`have`, 'si:sl' keys) that ended after
// `fromTs`. A row with no slot (the main board's clock unset) has no place in the list.
function historySlots(rows, have, fromTs, myCall) {
  var groups = {}, keys = [];
  rows.forEach(function (r) {
    if (!r.si || r.tx) return;  // a transmission is a sent line, not a decode (mergeRingSent())
    var sl = r.sl || 150, key = r.si + ':' + sl;
    if (have[key] || (r.si + 1) * sl * 100 <= fromTs) return;
    if (!groups[key]) { groups[key] = { si: r.si, sl: sl, decodes: [] }; keys.push(key); }
    groups[key].decodes.push(heardRowEvent(r, myCall));
  });
  var slots = [];
  keys.forEach(function (k) { slots = slots.concat(batchSlots(groups[k].decodes, groups[k].si, groups[k].sl)); });
  return slots;
}
// The ring's transmissions (rows with `tx`: 1 sent whole, 2 stopped, 3 not keyed) as sent lines, added to `sent`
// where it has none for that slot and mode: a line the page saw live keeps its reason and its live state. Newest
// last, at most SENT_TX_MAX.
var RING_SENT_STATE = { 1: 'sent', 2: 'stopped', 3: 'notkeyed' };
function mergeRingSent(sent, rows) {
  var out = sent.slice();
  rows.forEach(function (r) {
    if (!r.tx || !r.si) return;
    var lenMs = (r.sl || 150) * 100, md = r.sl === 75 ? 'FT4' : 'FT8', ts = (r.si + 1) * lenMs;
    if (out.some(function (l) { return l.ts === ts && l.md === md; })) return;
    out.push({ x: r.x, hz: r.hz | 0, md: md, ts: ts, lenMs: lenMs, st: RING_SENT_STATE[r.tx] || 'sent', reason: '',
               t0: ts - lenMs + 500, ring: 1 });
  });
  out.sort(function (a, b) { return a.ts - b.ts; });
  return out.slice(-SENT_TX_MAX);
}
// A slot's 'si:sl' key, from its end time and length: a live decode in the list keeps neither its si nor its
// sl (applyEvent()), so a slot is named by what both a live slot and one from the ring carry. '' for a slot the
// host did not name (lenMs 0), which no ring row can repeat.
function slotKeyOf(slot) {
  if (!slot.lenMs) return '';
  return (Math.round(slot.ts / slot.lenMs) - 1) + ':' + slot.lenMs / 100;
}
// Reads ring pages, newest first, until a row's slot ended before the window, and adds the slots the page
// does not hold. Dropped if the live state was read again meanwhile (liveGen), and then run again for that one.
// The history waits for it, and starts where it stopped: run side by side, both read every page of the window,
// each twice (bench, 2026-12-05: 34 ring reads for 18 pages each time an iPhone opened the app).
var liveGen = 0;
var historyFilling = false;
var historyGen = 0;  // the live state whose fill is done: the history reads only once it is liveGen
var HISTORY_PAGE_ROWS = 24;  // the main board's most a page (kHeardPageRows)
// Enough for two minutes of full slots with FT8 and FT4 both, 8 + 16 slots of RX_MAX_DECODES (32): 768 rows. A
// stop against a runaway read, not a budget: 12 cut a busy band's window short after a wake (bench, 2026-11-28).
var HISTORY_PAGES_MAX = 32;
async function fillDecodeHistory() {
  if (historyFilling) return;
  historyFilling = true;
  var gen = liveGen;
  try {
    var newest = decodeSlots.length ? trimDecodeSlots(decodeSlots)[0].ts : Date.now();
    var fromTs = newest - DECODE_WINDOW_MS;
    var rows = [], before = 0;
    for (var page = 0; page < HISTORY_PAGES_MAX; page++) {
      var ac = new AbortController();
      var timer = setTimeout(function () { ac.abort(); }, LIVE_POLL_TIMEOUT_MS);
      var j;
      try {
        var r = await fetch('/api/heard?take=' + HISTORY_PAGE_ROWS + (before ? '&before=' + before : ''),
                            { cache: 'no-store', signal: ac.signal });
        j = await r.json();
      } finally {
        clearTimeout(timer);
      }
      if (!j || !j.ok || gen !== liveGen) return;
      var got = j.decodes || [];
      rows = rows.concat(got);
      if (!got.length || !(j.more || j.cut)) break;
      var last = got[got.length - 1];
      before = last.s;
      if (last.si && (last.si + 1) * (last.sl || 150) * 100 <= fromTs) break;
    }
    learnHistoryGrids(rows);
    // The history goes on from the last row read, with every row read so far yet to sort: olderFromRows() keeps
    // only what is older than the live list, as it would had it read these pages itself.
    if (rows.length && !olderStarted() && !olderBefore) {
      olderCarry = rows.slice();
      olderBefore = rows[rows.length - 1].s;
    }
    var have = {};
    decodeSlots.forEach(function (slot) { var k = slotKeyOf(slot); if (k) have[k] = true; });
    var added = historySlots(rows, have, fromTs, lastCfg.call);
    var sent = mergeRingSent(sentTx, rows.filter(function (r) { return r.tx && (r.si + 1) * (r.sl || 150) * 100 > fromTs; }));
    var sentAdded = sent.length !== sentTx.length || sent.some(function (l, k) { return l !== sentTx[k]; });
    if ((!added.length && !sentAdded) || gen !== liveGen) return;
    sentTx = sent;
    decodeSlots = trimDecodeSlots(decodeSlots.concat(added));
    renderDecodes();
    saveStateCache();
  } catch (e) {
    // No ring (a main board before v28, or no answer): the page keeps what the snapshot gave.
  } finally {
    historyFilling = false;
    if (gen !== liveGen) {
      // Read afresh meanwhile: that state's fill was refused while this one ran, so run it now.
      fillDecodeHistory();
    } else {
      historyGen = gen;
      if (olderMoreInView && !olderDone) loadOlderDecodes();
    }
  }
}

// The first poll after the page loads reads the station as it is now from the sidekick
// (/api/state, docs/architecture/sidekick.md (Port A)): the newest slots it holds (DECODE_STATE_SLOTS), the
// live queue, and the last slot state and TX HUD, in /api/events' shape. That replaces whatever
// loadStateCache() seeded, however old, and later polls follow from its `seq`.
// `restarted`: the main board restarted (pollEvents()), so what the page keeps of its own account goes
// too, as on a page that has just loaded: the stop the radio bar holds until it is seen, the count of SWR
// trips in a row, and the USB device last reported (with whether CAT was ever up), were the start before's,
// and a restarted board that is idle, or whose radio was unplugged meanwhile, sends nothing to replace
// them. A page that only fell behind keeps them: the stop has still not been seen, and /api/state says the rest.
function resetLiveState(restarted) {
  liveGen++;
  if (restarted) {
    heldStop = null;
    radioBarLive = '';
    swrTrack.count = 0;
    swrTrack.cur = null;
    swrTrack.latched = false;
    swrTrack.acked = false;
    lastTxHudEventMs = 0;
    usbState = null;
    everCatUp = false;
  }
  decodeSlots = [];
  resetOlderDecodes();
  pendingBatches = {};
  queue = {};
  queueOrder = [];
  slotState = null;
  txHud = null;
  // sentTx stays: the station keeps no record of what we sent, so the page's is the only one.
}

// One poll at a time, given up after LIVE_POLL_TIMEOUT_MS. tick() calls this every second whether
// or not the last poll has answered, so without the flag a stalled network piled up a request a
// second, each holding a connection and its reply's memory on the sidekick: the overnight run of
// 2026-11-18 had four reads with one `since` out at once and the sidekick's heap at 660 bytes
// (docs/architecture/sidekick.md, Tasks and cores). With the flag the timer only recovers a poll that never settles, so it is long
// enough not to cut a slow answer and retry its backlog in the middle of a stall: overnight, 0.7% of
// reads took over 5 s and 0.1% over 10 s, none over 20 s, the sidekick's own send deadline. It covers
// the body as well as the headers, as logFetchJson()'s does.
var LIVE_POLL_TIMEOUT_MS = 10000;
var evPolling = false;
async function pollEvents() {
  if (evPolling) return;
  evPolling = true;
  var ac = new AbortController();
  var timer = setTimeout(function () { ac.abort(); }, LIVE_POLL_TIMEOUT_MS);
  try {
    var fresh = !evSeq;
    var r = await fetch(fresh ? '/api/state?slots=' + DECODE_STATE_SLOTS : '/api/events?since=' + evSeq,
                        { cache: 'no-store', signal: ac.signal });
    var j = await r.json();
    // `lost`: this page fell behind the sidekick's ring (a stall, a backgrounded tab), so the reply
    // is missing events. Read the station as it is now instead, as a page that has just loaded does,
    // under the same timeout (docs/architecture/sidekick.md, Port A). `restarted`, with it: the main
    // board restarted since this page last read, and the reply says so in place of events.
    var restarted = !fresh && !!j.restarted;
    if (!fresh && j.lost) {
      fresh = true;
      r = await fetch('/api/state?slots=' + DECODE_STATE_SLOTS, { cache: 'no-store', signal: ac.signal });
      j = await r.json();
    }
    if (fresh) resetLiveState(restarted);
    var gotEvents = j.events && j.events.length;
    if (gotEvents) {
      j.events.forEach(applyEvent);
      rebuildQueueOrderFromEvents(j.events);
      // Whatever's accumulated so far this tick, same as before -- a decode
      // still shows up within a poll of being decoded. applyEvent() already
      // flushed early if this poll's events crossed a real slot boundary.
      flushDecodeBatches();
    }
    // Only what the list shows redraws it: band activity and the slot state arrive every second and change
    // nothing on it, and a redraw of two minutes of slots held the slot bar's ticks (bench, 2026-11-28).
    if (fresh || (gotEvents && j.events.some(decodeListEvent))) renderDecodes();
    // Runs every tick, not just when this poll carried events -- a quiet
    // poll (nothing new) is exactly when a previously-missed IDLE needs to
    // still be caught by the staleness sweep.
    var queueChanged = sweepStaleQueue();
    if (queueChanged || gotEvents || fresh) {
      renderQueue();
      // The CQ row reads `queue` (webapp.md, The CQ row), so it runs after
      // sweepStaleQueue() too, not only when an event arrived.
      renderCqRow();
      renderRadioBar();
    }
    evSeq = j.seq;
    if (gotEvents || queueChanged || fresh) saveStateCache();
    // The rest of the window, older than the snapshot holds, from the main board's heard ring.
    if (fresh) fillDecodeHistory();
    updateResetHold(j.hold | 0, j.hold_of | 0);
  } catch (e) {
    // The sidekick restarting out from under a hold card is the reset itself.
    if (holdCardOpen) startHoldReset();
  } finally {
    clearTimeout(timer);
    evPolling = false;
  }
}

// Periodic, Operate-only refresh: live header fields alone, never the form.
// One at a time, like pollEvents(), and given up later: a config read waits up to 5 s on the main
// board before the sidekick answers it (docs/architecture/sidekick.md, Tasks and cores).
var STATUS_POLL_TIMEOUT_MS = 10000;
var cfgPolling = false;
async function pollLiveStatus() {
  if (cfgPolling) return;
  cfgPolling = true;
  var ac = new AbortController();
  var timer = setTimeout(function () { ac.abort(); }, STATUS_POLL_TIMEOUT_MS);
  try {
    var r = await fetch('/api/config', { cache: 'no-store', signal: ac.signal });
    if (!r.ok) return;
    var cfg = await r.json();
    noteSidekickAnswer(cfg);
    if (cfg.ok === false) {
      applySidekickFacts(cfg);
      setMainBoardLive(false);
      return;
    }
    cfg = ConfigUi.takeConfig(cfg);
    lastConfigOkMs = Date.now();
    lastCfgAt = lastConfigOkMs;
    saveStateCache();
    PskrLive.sync();
    applyStationPrefs(cfg);
    QrzUi.qrzConfigChanged();
    applyOperateLive(cfg);
    setMainBoardLive(true);
  } catch (e) { /* next tick */ } finally {
    clearTimeout(timer);
    cfgPolling = false;
  }
  // Gated internally (paired + backoff timer), so this is a no-op almost
  // every tick -- an actual sync attempt only every CLOCK_AUTO_SYNC_MS, or
  // every few seconds right after one that failed.
  autoSyncClock();
}

// What ran as app.html's script loaded, run from there at the same place.
function opPollInit() {
  // The decodes' history line: in view, or within a screen of it, the next page of the ring loads (row ngft).
  if (typeof IntersectionObserver === 'function') {
    new IntersectionObserver(function (entries) {
      olderMoreInView = entries.some(function (e) { return e.isIntersecting; });
      if (olderMoreInView) loadOlderDecodes();
    // Four screens ahead: a load starts while the reader is still well above the end, and repeats while it stays there.
    }, { root: document.getElementById('view-operate'), rootMargin: '0px 0px 400% 0px' }).observe(document.getElementById('opDecodeMore'));
  }
}
