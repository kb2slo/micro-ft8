// Operate's cues on decodes (docs/architecture/webapp.md, Worked and activation cues on decodes; Activation
// progress): the queue's marks on the decodes, the worked and dupe marks, activator spots' badges, Operate's
// read of today's QSOs for the activation line (refreshOpLog()) and the line itself, and the callsign-to-grid
// cache decode rows fill.
//
// One of Operate's files (docs/architecture/webapp.md, Build: The script by area): plain globals, as helpers.js's
// are, since Operate's parts call each other throughout. Loading it only defines; opCuesInit() is what ran as
// the script loaded (the activation line's read, every LOG_REFRESH_MS and once 3 s in), and app.html calls it
// where that was.

// ===================== Operate: the queue in the decodes (webapp.md, Decode rows and tap to reply) =====================
// What a decode says about a station in our queue (never our CQ entry): it is calling CQ again,
// working someone else, done with someone else (73 or RR73), being called by someone else, or
// sending to us. null when it names no queued station. queued: the queued calls; myCall: ours.
// {call, kind: 'cq'|'busy'|'done'|'called'|'you', other}.
function queueInvolvement(text, queued, myCall) {
  if (!text || !queued || !queued.length) return null;
  var tokens = String(text).trim().toUpperCase().split(/\s+/).map(function (t) { return t.replace(/^<|>$/g, ''); });
  var me = String(myCall || '').toUpperCase();
  var sender = extractSenderCall(text);
  var cq = tokens[0] === 'CQ';
  var to = !cq && looksLikeCallsign(tokens[0]) ? tokens[0] : '';
  var last = tokens[tokens.length - 1];
  if (sender && queued.indexOf(sender) !== -1) {
    if (cq) return { call: sender, kind: 'cq', other: '' };
    if (to && to === me) return { call: sender, kind: 'you', other: '' };
    if (to) return { call: sender, kind: last === '73' || last === 'RR73' ? 'done' : 'busy', other: to };
    return null;
  }
  if (to && queued.indexOf(to) !== -1 && sender && sender !== me) {
    return { call: to, kind: 'called', other: sender };
  }
  return null;
}

function involvementLabel(inv) {
  return { cq: 'CQ again', busy: 'Working ' + inv.other, done: 'Done with ' + inv.other,
           called: 'Called by ' + inv.other, you: '\u2192 you' }[inv.kind];
}

// The CQ we answered is not "CQ again": a CQ counts only from a slot that began after the station
// was queued. Other involvement (working, done, called) is unaffected.
function queueInvolvementAt(text, queued, myCall, slotTs) {
  var inv = queueInvolvement(text, queued, myCall);
  if (inv && inv.kind === 'cq') {
    var id = Object.keys(queue).filter(function (k) { return queue[k].dxcall === inv.call; })[0];
    if (id !== undefined && !(slotTs > queue[id].since)) return null;
  }
  return inv;
}

// The queued calls, not our CQ entry.
function queuedCalls() {
  return Object.keys(queue).map(function (id) { return queue[id].dxcall; })
    .filter(function (c) { return c && c !== 'CQ'; });
}

// A queue row's cue: what the newest slot that names that station said about it, while that slot
// is recent (two slot lengths), as "Working W1XYZ · 6s". Within a slot, what the station sent
// itself outranks someone else calling it. '' when nothing recent names it.
function queueLastHeard(call, nowMs) {
  var me = lastCfg.call;
  for (var i = 0; i < decodeSlots.length; i++) {
    var slot = decodeSlots[i];
    if (!slotReplyOpen(slot, nowMs)) break;
    var best = null;
    for (var k = 0; k < slot.length; k++) {
      var inv = queueInvolvementAt(slot[k].x, [call], me, slot.ts);
      if (inv && (!best || (best.kind === 'called' && inv.kind !== 'called'))) best = inv;
    }
    if (best) return involvementLabel(best) + ' \u00b7 ' + Math.max(0, Math.round((nowMs - slot.ts) / 1000)) + 's';
  }
  return '';
}

function decodeDistKm(d) {
  var call = extractSenderCall(d.x);
  var theirGrid = call && CallInfo.cachedGrid(call);
  var a = gridToLatLon(lastCfg.grid), b = theirGrid ? gridToLatLon(theirGrid) : null;
  return a && b ? greatCircle(a, b).km : null;
}

// ===================== Operate: worked and activation cues (docs/architecture/webapp.md) =====================
// The dupe cue reads today's day file (opLog, loaded by refreshOpLog() below, not the Log tab's
// list); the badges, only while the station has references, read callinfo.js's spot cache.
// A dupe is the same call, band, mode and UTC day (the file); with references, only a QSO logged
// at one of them counts, since each park or summit is its own log. A cue, never a block.
function refsOverlap(q, refs) {
  var mine = {};
  (q.my_pota_ref || '').split(',').forEach(function (r) { if (r.trim()) mine['POTA:' + r.trim()] = true; });
  (q.my_sota_ref || '').split(',').forEach(function (r) { if (r.trim()) mine['SOTA:' + r.trim()] = true; });
  return refs.some(function (r) { return mine[r.token]; });
}

// A call on a band: FT8 and FT4 count as one mode, as POTA counts every digital mode as DATA (maintainer, 2026-11-27).
function dupeKey(call, band) {
  return String(call).toUpperCase() + '|' + String(band || '').toLowerCase();
}

// Our program matches the spot's: P2P for POTA, S2S for SOTA; otherwise the plain program.
function spotBadgeLabel(spot, refs) {
  if (!spot) return '';
  var ours = refs.some(function (r) { return r.program === spot.program; });
  var tag = ours ? (spot.program === 'POTA' ? 'P2P' : 'S2S') : spot.program;
  return tag + ' ' + spot.ref;
}

function slotMode(slot) {
  return slot.lenMs && slot.lenMs < 10000 ? 'FT4' : 'FT8';
}

var opLog = { day: '', rows: [], ids: {}, busy: false };
// How often Operate (refreshOpLog()) and the open Log tab (refreshLogHead()) check today's file
// for new QSOs: a QSO just logged shows without a reload, and steady polling stays modest on the
// sidekick's one-request server. Assigned before either setInterval() below reads it: read while
// still undefined, the interval was 0 and Operate re-read the log back to back.
var LOG_REFRESH_MS = 8000;

// Follows today's QSOs while the station has references, for the activation line under the slot bar on every
// tab (activationCounts()); the marks on decodes come from the main board. Each read takes the newest pages of
// today's until one holds a QSO already held.
async function refreshOpLog() {
  if (opLog.busy || !SettingsUi.parseActRefs(lastCfg).length) return;
  opLog.busy = true;
  try {
    var day = utcDayFile().slice(0, 8);
    if (day !== opLog.day) { opLog.day = day; opLog.rows = []; opLog.ids = {}; }
    var got = await LogUi.readLogPages('&date=' + day, '', 0, opLog.ids);
    got.rows.forEach(function (q) { opLog.ids[q.id] = true; });
    if (got.rows.length) {
      opLog.rows = got.rows.concat(opLog.rows);
      renderDecodes();
      renderActLine();
    }
  } catch (e) { /* next tick */ } finally {
    opLog.busy = false;
  }
  if (SettingsUi.parseActRefs(lastCfg).length) {
    CallInfo.loadActiveSpots().then(function () { renderDecodes(); }).catch(function () {});
  }
}

// ===================== Operate: activation progress (webapp.md, Activation progress) =====================
// Only while the station has references: each one's count of today's QSOs (opLog.rows, today's UTC
// QSOs) against its target, on the line under the slot bar. A QSO counts for every reference on its record,
// so an n-fer counts for each. A park counts calls unique by band, FT8 and FT4 being one mode (DATA), to 10; a
// summit counts different calls, to 4 (SOTA's "four different stations").
function activationCounts(rows, refs) {
  return refs.map(function (r) {
    var seen = {}, n = 0;
    rows.forEach(function (q) {
      if (!q.call || !refsOverlap(q, [r])) return;
      var k = r.program === 'SOTA' ? String(q.call).toUpperCase() : dupeKey(q.call, q.band);
      if (!seen[k]) { seen[k] = true; n++; }
    });
    return { ref: r.ref, program: r.program, n: n, target: r.program === 'SOTA' ? 4 : 10 };
  });
}

function renderActLine() {
  var el = document.getElementById('opActLine');
  var refs = SettingsUi.parseActRefs(lastCfg);
  el.hidden = !refs.length;
  if (!refs.length) { el.innerHTML = ''; return; }
  el.innerHTML = activationCounts(opLog.rows, refs).map(function (c) {
    var done = c.n >= c.target;
    return '<span' + (done ? ' class=done' : '') + '><span class=ref>' + esc(c.ref) + '</span> ' +
      '<span class=cnt>' + c.n + '/' + c.target + (done ? ' ✓' : '') + '</span></span>';
  }).join('');
}

// ---- Opportunistic callsign -> grid cache (Operate decode rows) ----
// FT8 carries a grid only on some messages (a CQ, or a first exchange
// reply), never on every line -- so a decode row showing just a signal
// report has nowhere to read the other station's grid from *that* row.
// Instead: every decode that *does* carry a grid updates a persistent
// callsign->grid map (localStorage, survives reload), and every row -- with
// or without its own grid -- looks its sender up in that map. A later
// decode for the same callsign with a *different* grid simply overwrites
// the entry (portable/mobile operators, or an earlier bad read). `ts` is
// re-stamped on *every* such decode, not only one that actually changes the
// grid -- it means "last heard sending a resolvable grid", which is what
// the map's "over the last..." filter needs; stamping it only on a changed
// grid (the first cut of this, 2026-09-22) silently froze it at first-heard
// for every station whose grid never moves, which is nearly all of them --
// found from a real phone's decode cache, accumulated over real operating
// sessions, showing under "All time" only and nothing shorter, days after
// those stations were last actually heard.
//
// Message parsing here is deliberately conservative, not a full FT8 grammar
// parser: false negatives (missing a real mapping) are harmless, it just
// tries again next decode; false positives (caching a WRONG grid) are what
// actually misleads the operator, so anything ambiguous is skipped rather
// than guessed at.
//
// Read/write both live in callinfo.js now (CallInfo.cachedGrid()/.learnGrid())
// -- moved there 2026-09-22 so every source of a call+grid pairing (decodes
// here, QSO log rows, POTA/SOTA spots) writes through one owner instead of
// each page keeping its own in-memory mirror that could drift from what
// another page just wrote to the same localStorage key.

var GRID_TOKEN_RE = /^[A-R]{2}[0-9]{2}([A-X]{2})?$/;
// Region/activity modifiers and control words that are never a callsign,
// even though some (RR73) are coincidentally grid-shaped (R,R = valid field
// letters, 7,3 = valid digits) and would otherwise false-positive as one.
var NON_CALL_WORDS = { CQ: 1, DE: 1, RR73: 1, RRR: 1, 73: 1, QRZ: 1, POTA: 1,
                       SOTA: 1, DX: 1, NA: 1, EU: 1, AS: 1, AF: 1, OC: 1,
                       SA: 1, AM: 1, FD: 1, QRP: 1 };
function looksLikeCallsign(tok) {
  return !!tok && tok.length >= 3 && tok.length <= 10 &&
        /^[A-Z0-9\/]+$/.test(tok) && /[0-9]/.test(tok) && /[A-Z]/.test(tok) &&
        !NON_CALL_WORDS[tok] && !GRID_TOKEN_RE.test(tok);
}

// The sender's callsign, independent of whether this message carries a
// grid -- same shape either way: "CQ [modifiers...] <SENDER> [GRID]", or
// "<ADDRESSEE> <SENDER> [REPORT/GRID/RRR/73/...]". Hashed/compressed calls
// (<W1ABC/QRP>) have their brackets stripped first.
function extractSenderCall(text) {
  if (!text) return '';
  var tokens = text.trim().toUpperCase().split(/\s+/).map(function (t) {
    return t.replace(/^<|>$/g, '');
  });
  if (tokens.length < 2) return '';
  var sender;
  if (tokens[0] === 'CQ') {
    var last = tokens[tokens.length - 1];
    sender = GRID_TOKEN_RE.test(last) ? tokens[tokens.length - 2] : tokens[tokens.length - 1];
  } else {
    sender = tokens[1];
  }
  return looksLikeCallsign(sender) ? sender : '';
}

// Every callsign token in a decode's own text, not just the sender --
// "<ADDRESSEE> <SENDER> ..." names two stations, and both should be
// clickable. A "CQ ..." line only ever names one (its tokens[0] is the CQ
// keyword, not a station), so extractSenderCall's own result is already
// complete there.
function extractAllCallsigns(text) {
  if (!text) return [];
  var tokens = text.trim().toUpperCase().split(/\s+/).map(function (t) {
    return t.replace(/^<|>$/g, '');
  });
  if (tokens.length < 2) return [];
  var out = [];
  if (tokens[0] !== 'CQ' && looksLikeCallsign(tokens[0])) out.push(tokens[0]);
  var sender = extractSenderCall(text);
  if (sender && out.indexOf(sender) === -1) out.push(sender);
  return out;
}

// [call, grid] when a message carries its sender's grid, else null.
function callsignGridOf(text) {
  if (!text) return null;
  var tokens = text.trim().toUpperCase().split(/\s+/);
  var last = tokens[tokens.length - 1].replace(/^<|>$/g, '');
  if (!GRID_TOKEN_RE.test(last) || NON_CALL_WORDS[last]) return null;
  var call = extractSenderCall(text);
  return call ? [call, last] : null;
}
function learnCallsignGrid(text) {
  var pair = callsignGridOf(text);
  if (pair) CallInfo.learnGrid(pair[0], pair[1]); // validates the grid itself
}
// The same for the heard ring's rows (newest first), in one write: what the station decoded while this page was
// asleep or not open teaches the cache as a live decode does, or a row with no grid of its own has no distance
// and no place until its sender is heard again.
function learnHistoryGrids(rows) {
  var pairs = [];
  for (var i = (rows || []).length - 1; i >= 0; i--) {
    var pair = rows[i].tx ? null : callsignGridOf(rows[i].x);
    if (pair) pairs.push(pair);
  }
  CallInfo.learnGrids(pairs);
  noteHeardRows(rows);
}

// When and where each sender was last heard (callinfo.js, noteHeard()), from decodes as /api/events and
// /api/heard give them: the slot's end and the dial. A row with no clock is dated now. Tells the map, which
// draws its Decodes layer from it, at most once a second.
var heardNoteTimer = null;
function noteHeardRows(rows) {
  var list = [];
  (rows || []).forEach(function (r) {
    if (!r || r.tx) return;
    var call = extractSenderCall(r.x);
    if (!call) return;
    var len = (r.sl || 150) / 10;
    list.push({ call: call, ts: r.si ? (r.si * len + len) * 1000 : (r.t ? r.t * 1000 : Date.now()),
                khz: r.fq ? r.fq / 1000 : 0 });
  });
  if (!CallInfo.noteHeard(list) || heardNoteTimer) return;
  heardNoteTimer = setTimeout(function () { heardNoteTimer = null; mapDecodesChanged(); }, 1000);
}

// What ran as app.html's script loaded, run from there at the same place.
function opCuesInit() {
  setInterval(refreshOpLog, LOG_REFRESH_MS);

  setTimeout(refreshOpLog, 3000);
}
