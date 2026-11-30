// The QRZ row on QSOs and the key on Settings' Station page (docs/architecture/webapp.md, QRZ sync).
// The steps of a sync, the matching and the call budget are qrz_sync_core.js's; this is what the
// operator sees and taps, and the calls a run makes: the station's log, and the relay on the release
// host (docs/architecture/system.md, Third-party services), since QRZ's API cannot be read from a page.
//
// It looks by itself, and sends on a tap: a send is a write to the operator's logbook that we cannot
// take back. With Settings' switch on it also sends, by itself, the QSOs logged from that day on, and
// only those: whatever was logged before still waits for the tap.
//
// The key, its logbook's callsign and the day sending by itself was turned on are the station's
// (qrz_key, qrz_book, qrz_live in the config), so every browser at every address syncs one logbook.
// The config read open to anyone carries the key masked; the key itself comes from GET /api/qrz_key,
// with the token, once per key, and is held by this page only (qrzKeyWhole()).
//
// How this file sits beside app.html (docs/architecture/webapp.md, Build: The script by area): it needs
// qrz_sync_core.js and qrz_import_core.js, and uses app.html's own globals (lastCfg, ConfigUi.putConfigLine(),
// showView() and others) when called, never while loading. Loading it only defines, so
// webapp/tests/test_qrz_row.js runs its models under node with no page; app.html calls init() once, where
// its script held these handlers.
//
// Plain global, like callinfo.js: no module system. Not strict, as app.html's script is not.
var QrzUi = (function () {

var QRZ_RELAY = 'https://micro-ft8.kalikstein.com';
// { budget, for: the masked key the budget is for }. Per browser: the budget is this page's spending of the
// relay's calls. What has gone to QRZ is the station's, marked on its records.
var QRZ_STATE_STORE = 'microft8_qrz_state_v1';
var QRZ_AFTER_QSO_MS = 6000;
var QRZ_CALL_TIMEOUT_MS = 20000;
var QRZ_SEND_TIMEOUT_MS = 90000;  // a batch is up to 10 inserts, one after another (worker.js, QRZ_MAX_INSERTS)
// waiting: QSOs logged with sending by itself on that no run has taken yet; dueAt: when the run waiting out
// the gap starts, 0 for none; again: a QSO logged while a run was under way, which the run may have missed;
// readAt: when the last run started reading the log, 0 for none.
// queued: a run asked for while one was under way, { send }, made as asked when that one ends; the one under
// way may have read the station's settings before they changed (the switch just turned on, a new key).
var qrz = { phase: 'idle', sending: 0, result: null, keyLine: { state: 'none' }, timer: 0, waiting: 0, dueAt: 0, again: false, readAt: 0,
            queued: null };
// Whether a run has already read a QSO the station logged at loggedMs: one that started reading after
// it, by more than the phone's and the station's clocks may differ. False when the time is not known.
// Pure, so webapp/tests/test_qrz_row.js runs it.
var QRZ_CLOCK_MARGIN_MS = 10000;
function qrzQsoSeen(loggedMs, readAtMs) {
  return loggedMs > 0 && readAtMs > loggedMs + QRZ_CLOCK_MARGIN_MS;
}

// What the QRZ row reads, whether it is amber, the button it shows and what a tap on the row does: 'setup'
// opens the key on Settings, 'pair' the pairing page, and otherwise nothing, since the row looks by itself
// and the gear beside it goes to Settings (maintainer, 2026-11-26). Pure, so webapp/tests/test_qrz_row.js
// runs it.
function qrzRowModel(s) {
  var row = function (text, tap, tone, glyph, act) {
    return { text: text, tap: tap || '', tone: tone || '', glyph: glyph || '', act: act || '', chev: tap === 'setup' };
  };
  var amber = function (text, tap) { return row(text, tap, 'amber', '!'); };
  if (!s.key) return row('Not set up', 'setup');
  if (s.phase === 'sending') return row('Sending ' + s.sending + '\u2026');
  if (s.phase === 'looking') return row('Checking\u2026');
  var r = s.result;
  if (!r) return row('Not checked yet');
  if (!r.ok) {
    switch (r.error) {
      case 'auth': return amber('QRZ refused the key', 'setup');
      case 'pair': return amber('Pair this browser to reach QRZ', 'pair');
      case 'unreachable': return amber('Cannot reach QRZ');
      case 'station': return amber('No reply from the station');
      case 'wait': return amber('Try again in ' + r.waitMin + ' min');
      case 'too_many': return amber('Too many QSOs at QRZ to check');
      case 'qrz': return amber('QRZ: ' + String(r.reason || 'refused').slice(0, 60));
      default: return amber('Could not check');
    }
  }
  // A key for another callsign's logbook: every QSO here is logged under a call that is not its own.
  if (r.otherCall > 0 && !r.atQrz && r.left === 0) return amber('This key is ' + r.logbook + '\'s logbook', 'setup');
  // QSOs logged since the last run, waiting out the gap between runs: never "Up to date" while one waits.
  // No Send: they go by themselves at the time said.
  if (s.live && s.waiting > 0) {
    return row(s.waiting + (s.waiting === 1 ? ' QSO waiting' : ' QSOs waiting') + (s.dueText ? ' \u00b7 sends at ' + s.dueText : ''));
  }
  if (r.left > 0) return row(r.left + ' to send', '', '', '', 'Send');
  return row(s.live ? 'Up to date \u00b7 sends as you log' : 'Up to date', '', '', '\u2713');
}

// The line under the key on Settings: what QRZ said of it. Pure, tested with qrzRowModel().
function qrzKeyLineModel(s) {
  switch (s.state) {
    case 'checking': return { text: 'Checking\u2026', warn: false };
    case 'ok': return { text: s.book + ' logbook' + (s.count != null ? ' \u00b7 ' + Number(s.count).toLocaleString('en-US') + ' QSOs' : ''), warn: false };
    case 'refused': return { text: 'QRZ refused this key', warn: true };
    case 'unchecked': return { text: 'Saved. Cannot reach QRZ to check it', warn: true };
    default: return { text: '', warn: false };
  }
}

// What the station holds: key is whether one is set (the config carries it masked).
function qrzCred() {
  return { key: !!lastCfg.qrz_key, book: lastCfg.qrz_book || '', live: lastCfg.qrz_live || '' };
}
// The key whole, for the relay: { key } or { why: 'pair' | 'station' }.
var qrzWhole = { masked: '', key: '' };
async function qrzKeyWhole() {
  var masked = lastCfg.qrz_key || '';
  if (qrzWhole.key && qrzWhole.masked === masked) return { key: qrzWhole.key };
  if (!MicroFT8Pairing.getToken()) return { why: 'pair' };
  try {
    var r = await MicroFT8Pairing.authFetch('/api/qrz_key', { cache: 'no-store' });
    if (r.status == 401) { MicroFT8Pairing.needsReauth(); return { why: 'pair' }; }
    var j = await r.json();
    if (!r.ok || j.ok === false || !j.qrz_key) return { why: 'station' };
    qrzWhole = { masked: masked, key: j.qrz_key };
    return { key: j.qrz_key };
  } catch (e) {
    return { why: 'station' };
  }
}
// This browser's run state, started again when the key is not the one it was kept for.
function qrzState() {
  var st = {};
  try { st = JSON.parse(localStorage.getItem(QRZ_STATE_STORE) || 'null') || {}; } catch (e) { /* start afresh */ }
  if (st.for !== (lastCfg.qrz_key || '')) st = { budget: st.budget, for: lastCfg.qrz_key || '' };
  return st;
}
function qrzSaveState(st) {
  try { localStorage.setItem(QRZ_STATE_STORE, JSON.stringify(st)); } catch (e) { /* kept for this page only */ }
}
// Each config reply: a key set, changed or cleared from another browser shows here too. Not in the field
// while a key typed here is being checked and saved (qrzKeyBusy): a reply from before it would wipe it.
var qrzSeenKey = null;
var qrzKeySeq = 0;   // the latest key typed here; an older one's check or save that ends later changes nothing
var qrzKeyBusy = 0;
function qrzConfigChanged() {
  var masked = lastCfg.qrz_key || '';
  if (masked !== qrzSeenKey) {
    var first = qrzSeenKey === null;
    qrzSeenKey = masked;
    if (!first) qrz.result = null;
    qrz.keyLine = lastCfg.qrz_book ? { state: 'ok', book: lastCfg.qrz_book } : { state: 'none' };
    var field = document.getElementById('qrzKey');
    if (document.activeElement !== field && !qrzKeyBusy) field.value = masked;
  }
  renderQrzRow();
}

function renderQrzRow() {
  var cred = qrzCred();
  var m = qrzRowModel({ key: !!cred.key, live: !!cred.live, phase: qrz.phase, sending: qrz.sending, result: qrz.result,
                       waiting: qrz.waiting,
                       dueText: qrz.dueAt ? new Date(qrz.dueAt).toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' }) : '' });
  // Sending by itself has nobody watching the row: a problem then shows on the tab.
  document.getElementById('tabQrz').hidden = !(cred.live && m.tone === 'amber');
  document.getElementById('qrzLive').value = cred.live ? '1' : '0';
  document.getElementById('qrzLive').disabled = !cred.key;
  if (!qrzImporting) document.getElementById('qrzImport').disabled = !cred.key;
  var rowEl = document.getElementById('qrzRow');
  document.getElementById('qrzLine').classList.toggle('t-amber', m.tone === 'amber');
  rowEl.classList.toggle('t-amber', m.tone === 'amber');
  rowEl.querySelector('.glyph').textContent = m.glyph;
  document.getElementById('qrzRowText').textContent = m.text;
  document.getElementById('qrzSend').hidden = !m.act;
  document.getElementById('qrzGear').hidden = !cred.key;  // with no key the row itself opens the key
  document.getElementById('qrzRowChev').hidden = !m.chev;
  rowEl.dataset.tap = m.tap;
  if (m.tap) rowEl.removeAttribute('aria-disabled'); else rowEl.setAttribute('aria-disabled', 'true');
  var line = qrzKeyLineModel(qrz.keyLine);
  var lineEl = document.getElementById('qrzKeyLine');
  lineEl.hidden = !line.text;
  lineEl.textContent = line.text;
  lineEl.classList.toggle('warn', line.warn);
}

// One call to the relay. A string body goes as plain text, which keeps the post a simple request:
// no preflight, so one Worker request a call.
async function qrzRelay(path, body, timeoutMs) {
  var ac = new AbortController();
  var timer = setTimeout(function () { ac.abort(); }, timeoutMs || (path === '/qrz/insert' ? QRZ_SEND_TIMEOUT_MS : QRZ_CALL_TIMEOUT_MS));
  try {
    var r = await fetch(QRZ_RELAY + path, { method: 'POST', body: JSON.stringify(body), cache: 'no-store', signal: ac.signal });
    return await r.json();
  } finally {
    clearTimeout(timer);
  }
}

// The station's own records QRZ lacks, newest first, each with its ID and date (webapp.md, QRZ sync),
// and how many records there are in all and unsent. Its own walk of the log, apart from the list's.
async function qrzReadRows() {
  var all = await LogUi.logFetchJson('/api/log/entries?take=1&own=1');
  if (!all.ok) throw new Error(all.why || 'entries failed');
  var got = await LogUi.readLogPages('&unsent=1', '', 0, null);
  return { rows: got.rows, all: all.total || 0, unsent: got.total || 0 };
}
// Fields set on the station's record for a row: QRZ's ID and the upload mark (QrzSync.markFields()).
async function qrzMark(q, fields) {
  var r = await MicroFT8Pairing.authFetch('/api/log/entries?id=' + encodeURIComponent(q.id), { method: 'PATCH', body: fields, cache: 'no-store' });
  if (r.status == 401) { MicroFT8Pairing.needsReauth(); throw new Error('pair'); }
  var j = await r.json();
  if (!r.ok || !j.ok) throw new Error(j.why || 'not marked');
}

// One run: a look, or with `send` a look and then the sending of everything QRZ lacks. With the
// switch on, a look also sends the QSOs logged from the day it was turned on. `asked` is the
// operator's Send, which does not wait out the gap between runs the app starts itself (QrzSync.mayRun()).
// logged: started by a QSO just logged, which a run already under way may have read the log too early for.
// The station is read first: when it holds nothing QRZ lacks under this logbook's call, the row says so
// with no call to QRZ, the same on every browser.
async function qrzRun(send, asked, logged) {
  var cred = qrzCred();
  if (cred.key && qrz.phase !== 'idle') {
    if (cred.live && logged) qrz.again = true;
    if (asked) qrz.queued = { send: !!send || !!(qrz.queued && qrz.queued.send) };
  }
  if (!cred.key || qrz.phase !== 'idle') { renderQrzRow(); return; }
  qrz.phase = send ? 'sending' : 'looking';
  qrz.readAt = Date.now();
  qrz.sending = send && qrz.result ? qrz.result.left || 0 : 0;
  renderQrzRow();
  var read;
  try {
    read = await qrzReadRows();
  } catch (e) {
    return qrzFinish({ ok: false, error: 'station' });
  }
  var atStation = read.all - read.unsent;  // records the station already marks as at QRZ
  if (cred.book && QrzSync.range(read.rows, cred.book) === null) {
    return qrzFinish({ ok: true, left: 0, atQrz: atStation, logbook: cred.book,
                       otherCall: read.rows.filter(function (q) { return String(q.station_callsign || '').toUpperCase() !== cred.book.toUpperCase(); }).length });
  }
  var state = qrzState();
  // With nothing to show yet, the first look does not wait out the gap either: the row would otherwise
  // sit on "Not checked yet" for five minutes after the key's own check, or after a reload.
  var may = QrzSync.mayRun(state.budget, Date.now(), asked || !qrz.result);
  if (!may.ok) {
    qrz.phase = 'idle';
    if (asked || !qrz.result) qrz.result = { ok: false, error: 'wait', waitMin: Math.max(1, Math.ceil(may.waitMs / 60000)) };
    // A QSO logged inside the gap is not left waiting for the next one: the run is made when the gap ends.
    if (cred.live && !asked && !qrz.timer) {
      qrz.dueAt = Date.now() + may.waitMs + 1000;
      qrz.timer = setTimeout(function () { qrz.timer = 0; qrz.dueAt = 0; qrzRun(false, false); }, may.waitMs + 1000);
    }
    renderQrzRow();
    return;
  }
  var whole = await qrzKeyWhole();
  if (!whole.key) {
    qrz.queued = null;  // it would find no key either
    return qrzFinish({ ok: false, error: whole.why });
  }
  var r = await QrzSync.run({
    key: whole.key, logbook: cred.book || '', version: appServed,
    send: send || !!cred.live, sendFrom: send ? '' : cred.live || '',
    maxCalls: QrzSync.callsLeft(state.budget, Date.now()),
    relay: qrzRelay,
    readRows: function () { return Promise.resolve(read.rows); },
    mark: qrzMark,
    today: utcDayFile().slice(0, 8),
    buildAdif: function (q) { return LogUi.buildAdifRecord(q, q.date); }
  });
  state.budget = QrzSync.noteRun(state.budget, Date.now(), r.calls, r.ok);
  qrzSaveState(state);
  if (r.error === 'budget') {
    var again = QrzSync.mayRun(state.budget, Date.now(), true);
    r = { ok: false, error: 'wait', waitMin: Math.max(1, Math.ceil(again.waitMs / 60000)) };
  } else {
    r.left = r.ok ? r.unsent : 0;
    r.atQrz = atStation + r.held + r.sent + r.duplicates;
    r.otherCall = r.skipped.filter(function (x) { return x.why === 'callsign'; }).length;
    if (r.ok && !cred.book && r.logbook) {
      ConfigUi.putConfigLine('qrz_book=' + r.logbook, 'Saving the QRZ logbook…', false).catch(function () { /* kept next run */ });
    }
    if (send && r.refused.length) failMsg('QRZ refused ' + r.refused[0].row.call + ': ' + (r.refused[0].reason || 'no reason given'));
  }
  qrzFinish(r);
}
// A run's end: its result shown, and a run asked for meanwhile made now, as asked; it reads the log afresh,
// so it also takes what `again` would have.
function qrzFinish(r) {
  qrz.result = r;
  qrz.phase = 'idle';
  if (qrz.queued) {
    var next = qrz.queued;
    qrz.queued = null;
    qrz.again = false;
    setTimeout(function () { qrzRun(next.send, true); }, 0);
  } else if (qrz.again) {
    // The run read the log when it started, so a QSO logged during it is still waiting: run again for it.
    qrz.again = false;
    setTimeout(function () { qrzRun(false, false); }, 0);
  } else {
    qrz.waiting = 0;
  }
  renderQrzRow();
}

async function qrzKeyChange(key, seq) {
  qrz.result = null;
  if (!key) {
    qrz.keyLine = { state: 'none' };
    renderQrzRow();
    await ConfigUi.putConfigLine('qrz_key=\nqrz_book=\nqrz_live=', 'Clearing the QRZ key…', false).catch(function () {});
    qrzConfigChanged();
    return;
  }
  qrz.keyLine = { state: 'checking' };
  renderQrzRow();
  var reply = null;
  try { reply = await qrzRelay('/qrz/status', { key: key, app: appServed || undefined }); } catch (e) { reply = null; }
  if (seq !== qrzKeySeq) return;  // another key was typed while QRZ was asked
  var state = qrzState();
  state.budget = QrzSync.noteRun(state.budget, Date.now(), 1, !!(reply && reply.ok));
  var book = reply && reply.ok ? reply.callsign : '';
  var saved = await ConfigUi.putConfigLine('qrz_key=' + key + '\nqrz_book=' + book + '\nqrz_live=', 'Saving the QRZ key…', false)
    .catch(function () { return false; });
  if (seq !== qrzKeySeq) return;
  if (!saved) {
    qrzSeenKey = null;  // the line and row go back to what the station holds
    qrzConfigChanged();
    return;
  }
  qrzWhole = { masked: lastCfg.qrz_key || '', key: key };
  state.for = lastCfg.qrz_key || '';
  qrzSaveState(state);
  if (reply && reply.ok) {
    qrz.keyLine = { state: 'ok', book: reply.callsign, count: reply.count };
  } else if (reply && reply.error === 'auth') {
    qrz.keyLine = { state: 'refused' };
    qrz.result = { ok: false, error: 'auth' };
  } else {
    qrz.keyLine = { state: 'unchecked' };
  }
  renderQrzRow();
  if (reply && reply.ok) qrzRun(false, true);  // a key QRZ takes is looked with at once
}

// Import from QRZ (docs/architecture/webapp.md, QRZ sync): a look first, so each of our own QSOs QRZ holds
// carries QRZ's ID and is updated rather than brought in twice; then the logbook, through the relay, into the
// station's log a batch at a time (qrz_import_core.js). Its line says how it went.
var qrzImporting = false;
function qrzImportLineText(r) {
  if (!r.ok) {
    switch (r.error) {
      case 'pair': return 'Pair this browser to import';
      case 'auth': return 'QRZ refused the key';
      case 'unreachable': return 'Cannot reach QRZ';
      case 'station': return 'No reply from the station';
      case 'budget': return 'Try again in a few minutes';
      case 'too_many': return 'Too many QSOs at QRZ to import';
      default: return 'QRZ: ' + String(r.reason || r.error || 'refused').slice(0, 60);
    }
  }
  var parts = [r.imported.toLocaleString('en-US') + ' imported'];
  if (r.leftOut.mode) parts.push(r.leftOut.mode.toLocaleString('en-US') + ' not FT8 or FT4');
  if (r.leftOut.date) parts.push(r.leftOut.date + ' had no date');
  if (r.refused.length) parts.push(r.refused.length + ' refused');
  return parts.join(' · ');
}
async function qrzImportPost(lines) {
  var ac = new AbortController();
  var timer = setTimeout(function () { ac.abort(); }, 30000);
  try {
    var r = await MicroFT8Pairing.authFetch('/api/log/import', { method: 'POST', body: lines.join('\n'), cache: 'no-store', signal: ac.signal });
    if (r.status == 401) { MicroFT8Pairing.needsReauth(); throw new Error('pair'); }
    var j = await r.json();
    if (!r.ok || !j.ok) throw new Error(j.why || 'refused');
    return j;
  } finally {
    clearTimeout(timer);
  }
}
async function qrzImport() {
  var cred = qrzCred();
  if (!cred.key || qrzImporting) return;
  var line = document.getElementById('qrzImportLine');
  var btn = document.getElementById('qrzImport');
  var show = function (text, warn) { line.hidden = !text; line.textContent = text; line.classList.toggle('warn', !!warn); };
  qrzImporting = true;
  btn.disabled = true;
  try {
    var whole = await qrzKeyWhole();
    if (!whole.key) { show(qrzImportLineText({ ok: false, error: whole.why }), true); return; }
    show('Matching your QSOs with QRZ…');
    await qrzRun(false, true);
    while (qrz.phase !== 'idle') await new Promise(function (res) { setTimeout(res, 300); });
    var state = qrzState();
    show('Reading your QRZ logbook…');
    var r = await QrzImport.run({
      key: whole.key, version: appServed, relay: qrzRelay, post: qrzImportPost,
      today: new Date().toISOString().slice(0, 10),
      maxCalls: QrzSync.callsLeft(state.budget, Date.now()),
      progress: function (done, total) { show('Importing ' + done.toLocaleString('en-US') + ' of ' + total.toLocaleString('en-US') + '…'); }
    });
    state.budget = QrzSync.noteRun(state.budget, Date.now(), r.calls, r.ok || r.error === 'station');
    qrzSaveState(state);
    show(qrzImportLineText(r), !r.ok || r.refused.length > 0);
    if (r.refused.length) failMsg('The station refused ' + r.refused[0].call + ': ' + r.refused[0].why);
    if (r.imported) LogUi.logReload();
  } finally {
    qrzImporting = false;
    btn.disabled = !qrzCred().key;
  }
}

// The handlers of the row, the key, Import and the switch: app.html calls this once, where its script
// wired them, after the markup and its own globals exist.
function init() {
  document.getElementById('qrzRow').onclick = function () {
    switch (this.dataset.tap) {
      case 'setup':
        SettingsUi.showSetPage('station');
        showView('settings');
        document.getElementById('qrzKey').focus();
        break;
      case 'pair':
        SettingsUi.showSetPage('pairing');
        showView('settings');
        break;
      default:
        break;
    }
  };
  document.getElementById('qrzSend').onclick = function () { qrzRun(true, true); };
  // The key and the switch, on Settings' Station page: shown, not focused, so no keyboard opens.
  document.getElementById('qrzGear').onclick = function () {
    SettingsUi.showSetPage('station');
    showView('settings');
    document.getElementById('qrzKey').scrollIntoView({ block: 'center' });
  };

  // A key typed or cleared. QRZ is asked what logbook it opens, which also says whether it is a key at
  // all, and the key goes to the station with it, sending by itself off: a new key starts with it off.
  // The field shows the station's key masked, so a change that leaves the mask as it was is no change.
  document.getElementById('qrzKey').onchange = async function () {
    var field = this;
    var key = field.value.trim();
    if (key === (lastCfg.qrz_key || '')) return;
    var seq = ++qrzKeySeq;
    qrzKeyBusy++;
    try {
      await qrzKeyChange(key, seq);
    } finally {
      qrzKeyBusy--;
    }
    // The field then shows what the station holds: the new key masked, or the old one when the save failed.
    if (seq === qrzKeySeq && document.activeElement !== field) field.value = lastCfg.qrz_key || '';
  };

  document.getElementById('qrzImport').onclick = function () { qrzImport(); };

  // Sending by itself, from today on: the day is kept so that turning it on never sends what was logged before.
  document.getElementById('qrzLive').onchange = async function () {
    if (!qrzCred().key) { renderQrzRow(); return; }
    var day = this.value === '1' ? utcDayFile().slice(0, 8) : '';
    var ok = await ConfigUi.putConfigLine('qrz_live=' + day, 'Setting QRZ sending…', false).catch(function () { return false; });
    renderQrzRow();
    if (ok && day) qrzRun(false, true);
  };
}

return {
  QRZ_RELAY: QRZ_RELAY, QRZ_AFTER_QSO_MS: QRZ_AFTER_QSO_MS,
  qrz: qrz, qrzImporting: function () { return qrzImporting; },
  qrzQsoSeen: qrzQsoSeen, qrzRowModel: qrzRowModel, qrzKeyLineModel: qrzKeyLineModel,
  qrzCred: qrzCred, qrzConfigChanged: qrzConfigChanged, renderQrzRow: renderQrzRow, qrzRun: qrzRun,
  init: init
};
})();
