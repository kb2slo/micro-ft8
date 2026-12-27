// Operate's CQ row and queue (docs/architecture/webapp.md, The CQ row; Tries on a queue row): the CQ row, the
// tries stepper, the TX HUD's state, and the queue of QSOs and its rows.
//
// One of Operate's files (docs/architecture/webapp.md, Build: The script by area): plain globals, as helpers.js's
// are, since Operate's parts call each other throughout. Loading it only defines; opQueueInit() is what ran as
// the script loaded, and app.html calls it where that was.

// ===================== Operate: the CQ row (webapp.md, The CQ row) =====================

var slotState = null; // last SLOT_STATE event: {sp, hz}

// Mirrors autoseq's generate_cq_text_into() (components/autoseq/autoseq.cpp)
// so the Sends preview matches what a CQ transmission actually carries: CQ,
// the modifier if there is one, the call, and the grid's first four characters.
function cqSendsText() {
  var parts = ['CQ'];
  if (lastCfg.cq_mod) parts.push(lastCfg.cq_mod);
  parts.push(lastCfg.call || '');
  var grid4 = (lastCfg.grid || '').toUpperCase().slice(0, 4);
  if (grid4) parts.push(grid4);
  return parts.join(' ');
}

// The queued CQ's entry_id (its dxcall is "CQ"), or '' when none is queued.
function cqEntryId() {
  var ids = Object.keys(queue).filter(function (id) { return queue[id].dxcall === 'CQ'; });
  return ids.length ? ids[0] : '';
}

// "2/6", and "· custom" when the entry's count is its own (autoseq.md, Tries).
function triesLabel(q) {
  return (q.tries_sent | 0) + '/' + (q.try_limit | 0) + ' tries' + (q.custom ? ' · custom' : '');
}

// Every live QSO outranks a CQ (autoseq.md), so a real QSO entry's presence
// is exactly "Waits for the queue" and its absence is exactly "Calling". An FT4
// CQ's 7.5 s periods are "periods", an FT8 one's 15 s slots "slots". The line names
// the CQ's channel, its mode and frequency, as the drop-down's row did: with several
// bands that is what says where it calls.
function cqStatusText(cq, queueNow) {
  if (!cq) return 'Not calling';
  var hasQso = Object.keys(queueNow).some(function (id) { return queueNow[id].dxcall !== 'CQ'; });
  // The channel first: the row's end is what a narrow phone cuts off, and the parity is on its own button too.
  var chan = (cq.mode === 1 ? 'FT4' : 'FT8') + (cq.dial_hz ? ' ' + khzToMhzLabel(cq.dial_hz / 1000) : '');
  return chan + ' · ' + (hasQso ? 'Waits for the queue' : 'Calling') + ' · ' + (cq.parity ? 'odd' : 'even');
}

// The row's call buttons (webapp.md, The CQ row). While every channel the station may call on (transmitChannels())
// is on one band and no mode has two of them, a button per mode, CQ FT8 and CQ FT4, as a QMX always has; once they
// span more than one band, or a mode button would not say which of two channels it calls on, one button, Call CQ ▴,
// and its drop-down, whose rows give each frequency. The rule is the list's, not the radio's. With no channel that transmits
// (every band receive only), the buttons of the radio's band's modes, which the main board refuses with its reason;
// before the first config, FT8's alone, which says so when tapped. A channel is its mode and its dial in Hz, as the
// main board names it. Pure: { menu, FT8, FT4 }, each mode's channel ({ mode, dial_hz }) or null.
var CQ_CALL_BUTTONS = { FT8: 'cqCallFt8', FT4: 'cqCallFt4' };
function cqCallModel(cfg) {
  var tx = transmitChannels(cfg);
  var bands = [];
  tx.forEach(function (c) { if (bands.indexOf(c.band) < 0) bands.push(c.band); });
  var twice = ['FT8', 'FT4'].some(function (m) { return tx.filter(function (c) { return c.mode === m; }).length > 1; });
  if (bands.length > 1 || twice) return { menu: true, FT8: null, FT4: null };
  var list = listenedChannels(cfg);
  var on = tx.length || !list.length ? tx : list.filter(function (c) { return c.band === list[0].band; });
  var chanOf = function (mode) {
    var c = on.filter(function (x) { return x.mode === mode; })[0];
    return c ? { mode: c.mode, dial_hz: c.dial_hz } : null;
  };
  return { menu: false, FT8: chanOf('FT8'), FT4: chanOf('FT4') };
}
// Which of the row's call controls show: { menu, FT8, FT4 }. None once a CQ is queued: a queued CQ keeps its
// channel, and changing it is × and a call again.
function cqCallShown(cfg, queued) {
  var m = cqCallModel(cfg);
  var none = !m.FT8 && !m.FT4;
  return { menu: !queued && m.menu, FT8: !queued && !m.menu && (none || !!m.FT8), FT4: !queued && !m.menu && !!m.FT4 };
}

// Call CQ's drop-down, while the channels that transmit span more than one band: a row for each, its band, mode and
// frequency (transmitChannels()); a tap on a row calls there. A receive-only band's channels are left out, and a line
// names those bands. Tune's pick list is the same rows (op_radio.js). Pure: { rows: [{ band, mode, mhz, body, chan }],
// note }, chan the channel ({ mode, dial_hz }).
function cqMenuModel(cfg) {
  var rows = transmitChannels(cfg).map(function (c) {
    return { band: c.band ? c.band.name : '', mode: c.mode, mhz: khzToMhzLabel(c.khz), body: cqCallBody(c),
             chan: { mode: c.mode, dial_hz: c.dial_hz } };
  });
  return { rows: rows, note: rxOnlyBandsLine(cfg) };
}
// Fills a channel drop-down, Call CQ's or Tune's, from cqMenuModel(): a row for each channel, its band, mode and
// frequency, and the line naming the bands left out. A tap on a row closes the drop-down and acts on its row (act).
function fillChannelMenu(rowsId, noteId, act) {
  var model = cqMenuModel(lastCfg);
  var box = document.getElementById(rowsId);
  box.textContent = '';
  model.rows.forEach(function (r) {
    var b = document.createElement('button');
    b.type = 'button';
    b.className = 'dvfopt cqchan';
    b.setAttribute('role', 'menuitem');
    b.disabled = !writesEnabled;
    [r.band, r.mode, r.mhz].forEach(function (t) {
      var s = document.createElement('span');
      s.textContent = t;
      b.appendChild(s);
    });
    b.onclick = function () {
      closeDvPanel(false);
      act(r);
    };
    box.appendChild(b);
  });
  var note = document.getElementById(noteId);
  note.textContent = model.note;
  note.hidden = !model.note;
}

// The chooser's rows for what the CQ sends (webapp.md, The CQ row): a plain CQ, the modifiers Settings ›
// Station's Type offers by name, and a last row for any other, which is typed in the chooser. `mod` is the
// row's cq_mod value, '*' for the last; `on` marks the one the station holds.
function cqSendsChoices(cfg) {
  var mod = String(cfg.cq_mod || '').toUpperCase();
  var named = [''].concat(SettingsUi.CQ_MOD_PRESETS);
  var rows = named.map(function (m) { return { mod: m, label: m ? 'CQ ' + m : 'CQ', on: m === mod }; });
  var other = named.indexOf(mod) < 0;
  rows.push({ mod: '*', label: other ? 'CQ ' + mod : 'Other\u2026', on: other });
  return rows;
}

// The link beside CQ POTA and CQ SOTA in the chooser: to where the park or summit is set, Settings › Station's
// references. It reads the reference of that program when one is set, "+1" for each more, and asks for one when
// none is. A CQ POTA goes out the same with or without one; the reference is what each contact is logged with.
var CQ_REF_ASK = { POTA: 'Add a park reference', SOTA: 'Add a summit reference' };
function cqRefLinkText(cfg, program) {
  var refs = SettingsUi.parseActRefs(cfg).filter(function (r) { return r.program === program; });
  if (!refs.length) return CQ_REF_ASK[program] + ' \u203a';
  return refs[0].ref + (refs.length > 1 ? ' +' + (refs.length - 1) : '') + ' \u203a';
}

// POST /api/cq's body: "<mode> <dial_hz>" (porta_proto_parse_cq_body(), porta_proto.h).
function cqCallBody(chan) {
  return chan.mode + ' ' + chan.dial_hz;
}

function renderCqRow() {
  var id = cqEntryId();
  var cq = id ? queue[id] : null;
  document.getElementById('cqSendsText').textContent = cqSendsText();
  document.getElementById('sheetSendsText').textContent = cqSendsText();
  var shown = cqCallShown(lastCfg, !!cq);
  Object.keys(CQ_CALL_BUTTONS).forEach(function (mode) {
    document.getElementById(CQ_CALL_BUTTONS[mode]).hidden = !shown[mode];
  });
  document.getElementById('cqCallBtn').hidden = !shown.menu;
  ['cqParityBtn', 'cqTriesBtn', 'cqCancelBtn'].forEach(function (b) {
    document.getElementById(b).hidden = !cq;
  });
  if (cq) {
    document.getElementById('cqParityBtn').textContent = (cq.parity ? 'Odd' : 'Even') + ' \u21c4';
    var triesBtn = document.getElementById('cqTriesBtn');
    triesBtn.textContent = triesLabel(cq);
    triesBtn.classList.toggle('custom', !!cq.custom);
  }
  document.getElementById('cqStatusLine').textContent = cqStatusText(cq, queue);
}

// ===================== Operate: the tries stepper (webapp.md, Tries on a queue row) =====================
// Changes one entry's count in place. A step applies on its own once the taps
// settle (no Save button: docs/architecture/webapp.md, Why not, on Operate), except one that would end the entry
// (at or below the tries already sent), which waits for End it.

var TRIES_MAX_QSO = 20, TRIES_MAX_CQ = 99; // autoseq.h AUTOSEQ_TRIES_MAX_*
var triesEdit = null; // {id, draft, useDefault, timer}

function openTriesEdit(id) {
  if (!id || !queue[id]) return;
  triesEdit = { id: id, draft: queue[id].try_limit | 0, useDefault: false, timer: null };
  document.getElementById('opTriesEdit').hidden = false;
  renderTriesEdit();
}

function closeTriesEdit() {
  if (triesEdit && triesEdit.timer) clearTimeout(triesEdit.timer);
  triesEdit = null;
  document.getElementById('opTriesEdit').hidden = true;
}

function sendTries(value) {
  var id = triesEdit.id;
  radioPost('/api/queue/tries', id + ' ' + value, 'Setting tries…')
    .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
}

function renderTriesEdit() {
  if (!triesEdit) return;
  var q = queue[triesEdit.id];
  if (!q) { closeTriesEdit(); return; } // ended, or dropped
  var isCq = q.dxcall === 'CQ';
  document.getElementById('triesEditWho').textContent = isCq
    ? 'CQ · tries in all · ' + (q.tries_sent | 0) + ' sent'
    : q.dxcall + ' · tries at each step · ' + (q.tries_sent | 0) + ' sent';
  document.getElementById('triesValue').textContent = String(triesEdit.draft);
  var ends = triesEdit.draft <= (q.tries_sent | 0);
  document.getElementById('triesWarn').hidden = !ends;
  document.getElementById('triesWarnText').textContent = ends
    ? (q.tries_sent | 0) + ' already sent: this ends ' + (isCq ? 'the CQ' : 'this step') +
      ', after the try on the air if there is one.'
    : '';
}

function triesMaxFor(q) { return q.dxcall === 'CQ' ? TRIES_MAX_CQ : TRIES_MAX_QSO; }

function stepTries(delta) {
  if (!triesEdit || !queue[triesEdit.id]) return;
  setTriesDraft(triesEdit.draft + delta);
}

// Applies a count from a step: clamped to the entry's range,
// shown at once, sent when the changes settle.
function setTriesDraft(n) {
  if (!triesEdit || !queue[triesEdit.id]) return;
  var q = queue[triesEdit.id];
  triesEdit.draft = Math.max(1, Math.min(triesMaxFor(q), n));
  triesEdit.useDefault = false;
  renderTriesEdit();
  if (triesEdit.timer) clearTimeout(triesEdit.timer);
  triesEdit.timer = null;
  if (triesEdit.draft > (q.tries_sent | 0) && triesEdit.draft !== (q.try_limit | 0)) {
    var value = triesEdit.draft;
    triesEdit.timer = setTimeout(function () {
      if (triesEdit) { triesEdit.timer = null; sendTries(value); }
    }, 800);
  }
}

// ===================== Operate: TX HUD =====================
// The TX HUD (porta_p4_tx_hud_tick() in poe_p4/main/porta_host.cpp):
// message/power/SWR, one event per ~500 ms while transmitting,
// with a final active:false event the instant the banner would come down --
// no timeout to guess at on this side.

var txHud = null; // last TX_HUD event: {active, aborted, wrblk, pw, swr, batt, reason, x}; the radio bar shows it (radioBarState())

// TX_HUD's falling edge (active:false) is sent exactly once by the main board, not
// repeated -- see porta_p4_tx_hud_tick() in poe_p4/main/porta_host.cpp. That one frame
// can be lost same as any other: the sidekick's 64-entry event ring drops
// the oldest entry once a poll falls far enough behind (a backgrounded phone
// tab is enough), or the PORTA frame itself fails its CRC. Either way there
// is no retry, so a lost falling edge used to leave "Transmitting" showing
// forever. While genuinely active the main board re-affirms every ~500ms, so
// silence for a few seconds is itself the tell -- track the last TX_HUD
// event of *any* kind and expire the banner if none arrives in time, rather
// than trusting an "active" flag that can never un-set itself. This also
// covers a stale active:true replayed from loadStateCache() on page load,
// since lastTxHudEventMs starts at 0.
var lastTxHudEventMs = 0;
var TX_HUD_STALE_MS = 3000;

function expireStaleTxHud() {
  if (txHud && txHud.active && (Date.now() - lastTxHudEventMs) > TX_HUD_STALE_MS) {
    txHud.active = false;
    noteTxHud(swrTrack, txHud);
    sentTx = noteSentTx(sentTx, { active: false }, {});  // no time on it: counted as sent
    renderRadioBar();
    renderDecodes();
  }
}

// Whether the transmission on the air is our CQ, from its text: autoseq's CQ
// text starts with "CQ " (generate_cq_text_into()). Not from the queue: the CQ stays queued when a
// station answers it (an answer gives none of its tries back), so it sits
// behind the QSO that outranks it while our report is the one on the air.
function txIsOurCq() {
  if (!txHud || !txHud.active) return false;
  var x = String(txHud.x || '').trim().toUpperCase();
  return x.indexOf('CQ ') === 0;
}

// ===================== Operate: queue =====================

var queue = {}; // entry_id -> {dxcall, state, tries_sent, try_limit, parity, custom, lastSeenMs}
// Display order follows host emit order (autoseq priority), not state enum.
// porta_queue_state_tick re-sends the full active list ~1Hz; rebuild from each
// poll's QUEUE_ENTRY stream (latest full emit wins). Sorting by state (B64)
// put a fresh REPLYING below CALLING/CQ.
var queueOrder = [];

// Safety net against a lost IDLE (docs/architecture/webapp.md (Screens)'s removal signal): /api/events
// is a bounded 64-entry ring shared by every event type (decodes, slot_state,
// TX HUD, queue), and porta_queue_state_tick() re-sends QUEUE_ENTRY for every
// still-active id every single second whether or not it changed -- so the
// ring can wrap in well under a minute from steady 1Hz churn alone, with
// nothing decoding at all. A browser that misses one poll (backgrounded tab,
// a slow WiFi hiccup) can have its `since` cursor skip past a wrapped IDLE
// with no way to detect the gap (the server clamps silently, host_link.c),
// leaving a "cq"/CALLING ghost in `queue` forever since nothing ever tells it
// to remove one. But the server's own re-send-every-tick behavior means an
// entry still genuinely active is *reconfirmed* every ~1s regardless -- so
// anything not reconfirmed for a few ticks is gone, IDLE or not.
var QUEUE_STALE_MS = 4000;
var QUEUE_STATE_IDLE = 6; // porta_proto.h PORTA_QUEUE_STATE_IDLE: the entry is gone
function sweepStaleQueue() {
  var now = Date.now();
  var changed = false;
  Object.keys(queue).forEach(function (id) {
    if (now - queue[id].lastSeenMs > QUEUE_STALE_MS) {
      delete queue[id];
      changed = true;
    }
  });
  if (changed) {
    queueOrder = queueOrder.filter(function (id) { return !!queue[id]; });
  }
  return changed;
}

// Newest-first walk so the last complete host emit defines order; append any
// live ids this poll did not mention (partial ring read).
function rebuildQueueOrderFromEvents(events) {
  var seen = {};
  var order = [];
  for (var i = events.length - 1; i >= 0; i--) {
    var e = events[i];
    if (e.d !== 2 || e.st === QUEUE_STATE_IDLE) continue;
    var id = String(e.eid);
    if (seen[id]) continue;
    seen[id] = true;
    order.unshift(id);
  }
  if (!order.length) {
    queueOrder = queueOrder.filter(function (id) { return !!queue[id]; });
    return;
  }
  Object.keys(queue).forEach(function (id) {
    if (!seen[id]) order.push(id);
  });
  queueOrder = order.filter(function (id) { return !!queue[id]; });
}

// A queue row's channel tag: its mode while more than one channel is listened to, its band before the mode while
// more than one band is ("10m FT8"), so two FT8 bands' QSOs are told apart, and its frequency after the mode where
// its band has two channels of that mode ("FT8 14.090"). '' with one channel. Pure.
function queueModeTag(cfg, q) {
  var chans = listenedChannels(cfg);
  if (chans.length < 2) return '';
  var mode = q.mode === 1 ? 'FT4' : 'FT8';
  var band = q.dial_hz ? khzToBand(q.dial_hz / 1000) : null;
  var bands = chans.filter(function (c, i) { return chans.findIndex(function (d) { return d.band === c.band; }) === i; });
  var freq = band && channelAmbiguous(cfg, { mode: mode, dial_hz: q.dial_hz, band: band })
    ? ' ' + khzToMhzLabel(q.dial_hz / 1000) : '';
  return '<span class=qmode>' + esc((bands.length > 1 && band ? band.name + ' ' : '') + mode + freq) + '</span>';
}

// The queue for the map's Queue layer (map_ui.js): each station once, in the sequencer's order, the first marked
// as the lead, the one it works now or next. The CQ is not a station.
function queueMapStations() {
  var ids = queueOrder.filter(function (id) { return !!queue[id]; });
  Object.keys(queue).forEach(function (id) { if (ids.indexOf(id) < 0) ids.push(id); });
  var seen = {}, out = [];
  ids.forEach(function (id) {
    var call = queue[id].dxcall;
    if (!call || call === 'CQ' || seen[call]) return;
    seen[call] = true;
    out.push({ call: call, lead: !out.length });
  });
  return out;
}

function renderQueue() {
  // The CQ is not a station -- it gets its own static row (#opCqRow,
  // webapp.md, The CQ row) instead of one of these.
  var ids = queueOrder.filter(function (id) { return !!queue[id] && queue[id].dxcall !== 'CQ'; });
  Object.keys(queue).forEach(function (id) {
    if (queue[id].dxcall !== 'CQ' && ids.indexOf(id) < 0) ids.push(id);
  });
  var rows = document.getElementById('opQueueRows');
  if (reconcileReplies()) renderDecodes();
  var pending = pendingReplyCalls().filter(function (c) { return !queueHasCall(c); });
  // One line a row (webapp.md, Operate's pinned regions): call, its mode, its count, state, ×. No "Queue"
  // label and no empty line: with nothing queued the CQ row is the first row.
  var placeholders = pending.map(function (c) {
    return '<div class="qrow pending"><span class=call>' + esc(c) + '</span><span class=qgap></span>' +
      '<span class="qstate">Queued\u2026</span></div>';
  }).join('');
  var nowMs = Date.now();
  rows.innerHTML = placeholders + ids.map(function (id) {
    var q = queue[id];
    return '<div class="qrow' + (flashCalls[q.dxcall] ? ' flash' : '') + '">' +
      '<span class="call callink" data-call="' + esc(q.dxcall) + '">' + esc(q.dxcall) + '</span>' +
      queueModeTag(lastCfg, q) +
      '<button type=button class="qtries' + (q.custom ? ' custom' : '') + '" data-id="' + id + '"' +
      (writesEnabled ? '' : ' disabled') + '>' + esc(triesLabel(q)) + '</button>' +
      '<span class=qcue>' + (showQueueMarks ? esc(queueLastHeard(q.dxcall, nowMs)) : '') + '</span>' +
      '<span class="qstate qs-' + q.state + '">' + esc(QUEUE_STATE_NAMES[q.state] || '?') + '</span>' +
      '<button type=button class=qcancel data-id="' + id + '" aria-label="Cancel ' + esc(q.dxcall) + '">&times;</button>' +
      '</div>';
  }).join('');
  rows.querySelectorAll('.qcancel').forEach(function (b) {
    b.onclick = function () {
      radioPost('/api/queue/cancel', b.getAttribute('data-id'), 'Cancel…')
        .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
    };
  });
  rows.querySelectorAll('.qtries').forEach(function (b) {
    b.onclick = function () { openTriesEdit(b.getAttribute('data-id')); };
  });
  renderTriesEdit();
  renderQueueMore();
  rows.querySelectorAll('.callink').forEach(function (el) {
    el.onclick = function (ev) {
      ev.stopPropagation();
      showCallInfo(el.getAttribute('data-call'));
    };
  });
  mapQueueChanged();
}

// How many queue rows are scrolled out of sight above and below, shown as a fade and a count
// at that edge. A row counts as hidden once less than half of it shows.
function renderQueueMore() {
  var box = document.getElementById('opQueueRows');
  var top = box.scrollTop, bottom = top + box.clientHeight, above = 0, below = 0;
  Array.prototype.forEach.call(box.children, function (row) {
    var mid = row.offsetTop - box.offsetTop + row.offsetHeight / 2;
    if (mid < top) above++;
    else if (mid > bottom) below++;
  });
  var up = document.getElementById('opQueueAbove'), down = document.getElementById('opQueueBelow');
  up.hidden = !above;
  up.textContent = above + ' above \u25b4';
  down.hidden = !below;
  down.textContent = '+' + below + ' more \u25be';
}

// AutoseqState wire values (main/autoseq.h). 6 = IDLE = remove from display.
var QUEUE_STATE_NAMES = ['CALLING', 'REPLYING', 'REPORT', 'ROGER REPORT', 'ROGERS', 'SIGNOFF'];

// What ran as app.html's script loaded, run from there at the same place.
function opQueueInit() {
  // One tap keys the transmitter, as Reply does: a call button is the explicit action,
  // and it names the mode it calls in. The main board picks the parity (an active QSO's,
  // or the slot it can still key) and the tries (the CQs setting); both show on the row
  // once queued.
  Object.keys(CQ_CALL_BUTTONS).forEach(function (mode) {
    document.getElementById(CQ_CALL_BUTTONS[mode]).onclick = function () {
      var chan = cqCallModel(lastCfg)[mode];
      if (!chan) { failMsg('No band yet'); return; }
      if (!swrStopAsk(swrTrack, confirm)) return;
      radioPost('/api/cq', cqCallBody(chan), 'Calling CQ in ' + mode + '…')
        .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
    };
  });

  // A tap moves the queued CQ to the other period, for a strong station nearby.
  document.getElementById('cqParityBtn').onclick = function () {
    var id = cqEntryId();
    if (!id) return;
    radioPost('/api/queue/parity', id + ' ' + (queue[id].parity ? 0 : 1), 'Moving CQ…')
      .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
  };

  document.getElementById('cqTriesBtn').onclick = function () { openTriesEdit(cqEntryId()); };

  // The CQ row's x drops the CQ; one on the air stops at once (porta_host_queue_cancel()).
  document.getElementById('cqCancelBtn').onclick = function () {
    var id = cqEntryId();
    if (!id) return;
    radioPost('/api/queue/cancel', id, 'Ending CQ…')
      .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
  };

  holdRepeat(document.getElementById('triesDown'), function () { stepTries(-1); });

  holdRepeat(document.getElementById('triesUp'), function () { stepTries(1); });

  document.getElementById('triesEnd').onclick = function () {
    if (triesEdit) sendTries(triesEdit.useDefault ? 0 : triesEdit.draft);
  };

  // Back on Settings › Station's Tries. A default at or below the tries already
  // sent would end the entry, so that waits for End it like a step down does.
  document.getElementById('triesDefault').onclick = function () {
    if (!triesEdit || !queue[triesEdit.id]) return;
    if (triesEdit.timer) clearTimeout(triesEdit.timer);
    triesEdit.timer = null;
    var dflt = parseInt(lastCfg[queue[triesEdit.id].dxcall === 'CQ' ? 'cq_tries' : 'tries'], 10);
    if (dflt > 0) triesEdit.draft = dflt;
    triesEdit.useDefault = true;
    renderTriesEdit();
    if (!(dflt > 0) || dflt > (queue[triesEdit.id].tries_sent | 0)) sendTries(0);
  };

  document.getElementById('triesEditDone').onclick = closeTriesEdit;

  // A tap on the CQ's text opens the chooser for what it sends (webapp.md, The CQ row): a menu that rises
  // from the row, one of the Decodes bar's panels (openDvPanel(), which opDecodesInit() wires to the button).
  // A choice writes the Station key cq_mod, the one Settings › Station's Type writes. The last row, any other
  // modifier, stays open on a box to type it in, held to Type's rule (cqModOk()); the panel lifts over the
  // keyboard while the box has it (placeDvPanel()). The links beside CQ POTA and CQ SOTA open the references
  // sheet over Operate (SettingsUi.openRefsSheet()).
  DV_PANELS.cqSendsBtn = {
    sheet: 'cqSendsSheet',
    menu: true,
    bar: 'opCqRow',
    up: true,
    fill: function (rows) {
      var choices = cqSendsChoices(lastCfg);
      rows.forEach(function (b, i) {
        b.dataset.mod = choices[i].mod;
        b.querySelector('.dvftext').firstChild.nodeValue = choices[i].label;
        b.setAttribute('aria-checked', choices[i].on ? 'true' : 'false');
      });
      Array.prototype.forEach.call(document.querySelectorAll('#cqSendsSheet .dvflink'), function (a) {
        a.textContent = cqRefLinkText(lastCfg, a.dataset.ref);
      });
      document.getElementById('cqOtherRow').hidden = true;
      document.getElementById('cqGridInput').value = String(lastCfg.grid || '');
    },
    // Other keeps the panel open (false) and shows its box, holding the modifier in use when it is one of its own.
    tap: function (rows, b) {
      rows.forEach(function (r) { r.setAttribute('aria-checked', r === b ? 'true' : 'false'); });
      if (b.dataset.mod !== '*') return true;
      var mod = String(lastCfg.cq_mod || '').toUpperCase();
      var box = document.getElementById('cqOtherInput');
      box.value = cqSendsChoices(lastCfg).filter(function (c) { return c.mod === '*' && c.on; }).length ? mod : '';
      document.getElementById('cqOtherRow').hidden = false;
      box.focus();
      return false;
    },
    apply: function (rows) {
      var picked = rows.filter(function (b) { return b.getAttribute('aria-checked') === 'true'; })[0];
      // Other is set from its box (cqOtherSet()), not by closing the panel on it.
      if (!picked || picked.dataset.mod === '*') return;
      if (picked.dataset.mod === String(lastCfg.cq_mod || '').toUpperCase()) return;
      SettingsUi.setCqMod(picked.dataset.mod);
      renderCqRow();
    },
  };

  // Call CQ ▴ (webapp.md, The CQ row), while the channels that transmit span more than one band: a drop-down hung
  // from the button, as the Sends text opens its own, a row for each channel the station may transmit on
  // (cqMenuModel()). One tap on a row keys the transmitter there, as
  // Reply does; the main board picks the parity (an active QSO's, or the slot it can still key) and the tries (the
  // CQs setting), and both show on the row once queued. A tap outside closes it, sending nothing.
  DV_PANELS.cqCallBtn = {
    sheet: 'cqCallSheet',
    menu: true,
    bar: 'opCqRow',
    up: true,
    fill: function () {
      fillChannelMenu('cqCallRows', 'cqCallNote', function (r) {
        if (!swrStopAsk(swrTrack, confirm)) return;
        radioPost('/api/cq', r.body, 'Calling CQ on ' + r.band + ' ' + r.mode + '…')
          .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
      });
    },
    tap: function () { return false; },
    apply: function () {},
  };

  // Other's box: Set, or the keyboard's Enter, writes it and closes the chooser; a word a CQ cannot carry is
  // refused here in Settings › Station's words, and the box stays.
  function cqOtherSet() {
    var v = document.getElementById('cqOtherInput').value.trim().toUpperCase();
    if (!v || !SettingsUi.cqModOk(v)) {
      failMsg('Not a CQ modifier: "' + v + '". Use 1 to 4 letters, or 3 digits, e.g. HI or 123.');
      return;
    }
    closeDvPanel(false);
    if (v !== String(lastCfg.cq_mod || '').toUpperCase()) SettingsUi.setCqMod(v);
    renderCqRow();
  }
  document.getElementById('cqOtherSet').onclick = cqOtherSet;
  document.getElementById('cqOtherInput').addEventListener('keydown', function (ev) {
    if (ev.key === 'Enter') { ev.preventDefault(); cqOtherSet(); }
  });
  Array.prototype.forEach.call(document.querySelectorAll('#cqSendsSheet .dvflink'), function (a) {
    a.onclick = function () { closeDvPanel(false); SettingsUi.openRefsSheet(a.dataset.ref); };
  });
  // The grid the CQ carries, set here as on Settings › Station: the same check, the same write. A grid that
  // is not one is refused in that page's words, and the box stays; the one already set closes and writes nothing.
  function cqGridSet() {
    var v = document.getElementById('cqGridInput').value.trim();
    if (v && !SettingsUi.gridFormatOk(v)) {
      failMsg('Not a valid grid: "' + v + '". A grid is 4, 6 or 8 characters, e.g. FN20 or FN20aa.');
      return;
    }
    closeDvPanel(false);
    if (v !== String(lastCfg.grid || '')) SettingsUi.setGrid(v);
  }
  document.getElementById('cqGridSet').onclick = cqGridSet;
  document.getElementById('cqGridInput').addEventListener('keydown', function (ev) {
    if (ev.key === 'Enter') { ev.preventDefault(); cqGridSet(); }
  });
  document.getElementById('cqGridGps').onclick = function () { closeDvPanel(false); SettingsUi.locateGrid(); };

  document.getElementById('opQueueRows').addEventListener('scroll', renderQueueMore, { passive: true });
}
