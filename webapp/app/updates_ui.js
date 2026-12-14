// The station's one Update (docs/architecture/webapp.md, Settings › Software update). This page
// reads each channel's release manifest over HTTPS. One tap hands the sidekick the firmware plan:
// each image's URL, size and hash, the main board's first. The sidekick holds transmit off, does
// the rest and reports at /api/fw/status, so it goes on with this page closed, and every phone
// shows the same progress. The web app is part of the sidekick's image and moves with it. The
// plan, the steps and every sentence are FwUpdates' (updates.js); this is the drawing and the
// requests.
//
// How this file sits beside app.html (docs/architecture/webapp.md, Build: The script by area): it needs
// updates.js, and uses app.html's own globals (lastCfg, paired(), askConfirm(), syncAppSheet() and others)
// when called, never while loading. Loading it only defines, so webapp/tests/test_update_flow.js runs the
// update under node with no page; app.html calls init() once, where its script held these handlers, the
// first check and its timer.
//
// Plain global, like callinfo.js: no module system. Not strict, as app.html's script is not.
var UpdatesUi = (function () {

var fwManifests = { dev: null, stable: null };  // each channel's manifest as last read, or null
var fwManifestErr = false;  // the last read failed: no internet from here
var fwTarget = '';          // the channel the last review was for: '' the station's own, else a switch
var fwRunning = {};         // board -> the version it reports
var fwLink = { hostLinked: false, mainProto: 0, sidekickProto: 0 };
var fwStatus = null;        // the last GET /api/fw/status with a plan in it
var fwMine = null;          // the plan this page is running, from the tap to its result
var fwPolling = false;
var fwSheetMode = '';       // '', 'progress' or 'result'
var fwReloadOnClose = false;
var fwStartNote = '';       // what postFwPlan() had to do to start this update, for its result

async function readPublished() {
  try {
    var r = await fetch(FwUpdates.MANIFEST_URLS.dev, { cache: 'no-store' });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    fwManifests.dev = await r.json();
    fwManifestErr = false;
  } catch (e) {
    fwManifestErr = true;
  }
  // The stable channel's: not there until a release is cut, which is no error.
  try {
    var sr = await fetch(FwUpdates.MANIFEST_URLS.stable, { cache: 'no-store' });
    fwManifests.stable = sr.ok ? await sr.json() : null;
  } catch (e) {
    fwManifests.stable = null;
  }
}

async function checkFwUpdates() {
  if (document.visibilityState !== 'visible' || fwPolling || fwMine) return;
  // An update started from another phone: show its progress here too.
  try {
    var sr = await fetch('/api/fw/status', { cache: 'no-store' });
    if (sr.ok && FwUpdates.busy(await sr.json())) { followFw(); return; }
  } catch (e) { /* no answer: nothing to follow */ }
  await readPublished();
  renderFwUpdates();
}

// Release notes (webapp.md, Settings › Software update): every release's, newest first, from the
// stable manifest as last read, and read now when it has not been. One row a release, opened in
// place, all closed at first, its row saying the day it was released. Drawn each time the page opens, so a release cut since shows.
async function loadNotes() {
  var list = document.getElementById('relList'), msg = document.getElementById('relMsg');
  if (!fwManifests.stable) {
    msg.textContent = 'Loading\u2026';
    await readPublished();
  }
  var notes = FwUpdates.allNotes(fwManifests.stable, fwRunning);
  list.textContent = '';
  msg.textContent = notes.length ? '' :
    fwManifestErr ? 'Release notes cannot be read from here: this phone has no internet on this network.' :
    'No release notes are published yet.';
  notes.forEach(function (n) {
    var det = document.createElement('details');
    det.className = 'licitem relitem';
    var sum = document.createElement('summary');
    var b = document.createElement('b');
    b.textContent = n.version;
    sum.appendChild(b);
    var under = [n.date, n.here ? 'This station runs it' : ''].filter(function (x) { return x; }).join(' \u00b7 ');
    if (under) {
      var sub = document.createElement('span');
      sub.textContent = under;
      sum.appendChild(sub);
    }
    det.appendChild(sum);
    [['New', n.new], ['Changed', n.changed], ['Removed', n.removed]].forEach(function (k) {
      if (!k[1].length) return;
      var h = document.createElement('h3');
      h.textContent = k[0];
      var ul = document.createElement('ul');
      k[1].forEach(function (l) {
        var li = document.createElement('li');
        li.textContent = l;
        ul.appendChild(li);
      });
      det.appendChild(h);
      det.appendChild(ul);
    });
    list.appendChild(det);
  });
}

// The plan to `target`, a channel: the station's own (an update), or the other (a switch).
function fwPlan(target) {
  var cfg = lastCfg || {};
  var link = {
    hostLinked: fwLink.hostLinked && mainBoardLinked !== false, ap: cfg.sk_wifi_mode === 'ap',
    mainProto: fwLink.mainProto, sidekickProto: fwLink.sidekickProto,
  };
  var channel = FwUpdates.channelOf(fwRunning);
  target = target || channel;
  return FwUpdates.plan(fwManifests[target], fwRunning, link, target !== channel);
}

// One line, the station's: whether a newer build is published and about how long it takes. The
// boards are named only in the progress and in a failure.
function renderFwUpdates() {
  var list = document.getElementById('updList');
  var msg = document.getElementById('updMsg');
  var plan = fwPlan();
  var offered = plan.any && !plan.unavailable;
  list.textContent = '';
  if (offered) {
    var row = document.createElement('div');
    row.className = 'setrow';
    var line = document.createElement('div');
    line.className = 'diagrow';
    var name = document.createElement('span');
    name.textContent = 'A newer build is published';
    var what = document.createElement('span');
    what.textContent = plan.time;
    line.appendChild(name);
    line.appendChild(what);
    row.appendChild(line);
    list.appendChild(row);
  }
  // Not while the progress or result sheet is up: its backdrop lets the page show through, and an
  // Update button behind "Updated to …" reads as one more to run.
  var busy = fwPolling || !!fwMine || !!fwSheetMode;
  document.getElementById('updOpen').hidden = !offered || !!plan.blocked || busy;
  document.getElementById('tabUpdate').hidden = !offered || !paired();
  // The other channel, under Update: offered when it has published a build this station's boards
  // do not run, on the terms an update is.
  document.getElementById('fwChannel').textContent = fwLink.hostLinked ? FwUpdates.channelName(plan.channel) : '—';
  var other = fwPlan(plan.channel === 'stable' ? 'dev' : 'stable');
  var sw = document.getElementById('updSwitch');
  sw.hidden = !other.steps.length || !!other.unavailable || !!other.blocked || busy;
  sw.textContent = FwUpdates.switchLabel(other);
  if (plan.unavailable) msg.textContent = FwUpdates.unavailableText(plan.unavailable);
  else if (offered) msg.textContent = FwUpdates.offerNote(plan);
  else if (!fwManifests[plan.channel]) msg.textContent = fwManifestErr ? 'Updates cannot be checked from here: this phone has no internet on this network.' : 'Not checked yet.';
  else msg.textContent = 'No updates: this is the published build.';
}

function fwFill(id, items) {
  var ul = document.getElementById(id);
  ul.textContent = '';
  items.forEach(function (it) {
    var li = document.createElement('li');
    var text = document.createElement('span');
    text.textContent = it.text;
    li.appendChild(text);
    // The step in hand's percentage, in its own box at the end of the first line: appended to the
    // text, it wrapped onto a line of its own on a long step.
    if (it.pct) {
      var pct = document.createElement('span');
      pct.className = 'pct';
      pct.textContent = it.pct;
      li.appendChild(pct);
    }
    li.className = it.at;
    ul.appendChild(li);
  });
  ul.hidden = !items.length;
}

function fwShow(mode, o) {
  fwSheetMode = mode;
  var sheet = document.getElementById('fwSheet');
  sheet.hidden = !mode;
  sheet.classList.toggle('failed', !!o.failed);
  document.getElementById('fwTitle').textContent = o.title || '';
  fwFill('fwSteps', o.steps || []);
  document.getElementById('fwNote').textContent = o.note || '';
  document.getElementById('fwRetry').hidden = !o.retry;
  var cancel = document.getElementById('fwCancel');
  cancel.hidden = !o.cancel;
  cancel.textContent = o.cancel || '';
  // The app's own sheet waits behind this one, and shows when this one goes.
  syncAppSheet();
}

// Review, before anything happens, in the dialog a band change asks in: what stops (a running CQ
// included), about how long, and that the radio is switched off. What is published is read again first, so the
// plan is the build on offer now, a Retry's included.
async function openFwReview(target) {
  var msg = document.getElementById('updMsg');
  fwTarget = target || '';
  await readPublished();
  renderFwUpdates();
  var plan = fwPlan(fwTarget);
  // A switch that failed after the main board changed channel is an update now, and reads as one.
  if (!plan.switching) fwTarget = '';
  if (!plan.any || plan.unavailable || plan.blocked) return;
  if (!paired()) {
    msg.textContent = 'Press the button on the sidekick first.';
    MicroFT8Pairing.needsReauth();
    return;
  }
  // First, with anything in progress, the band change's own dialog and its ending, the same code
  // (maintainer, 2026-11-13); then the update's own, which stops nothing.
  var stopping = retuneEnds().length > 0;
  if (!(await confirmRetune('Update'))) return;
  if (stopping) await endQueueAndTx();
  var yes = await askConfirm(plan.switching
    ? { title: FwUpdates.switchLabel(plan) + '?', text: FwUpdates.reviewText(plan), ok: 'Switch' }
    : { title: 'Update the station?', text: FwUpdates.reviewText(plan), ok: 'Update' });
  if (yes) runUpdate(plan);
}

// One tap of Update: the firmware plan, in one request, which the sidekick runs by itself. It
// holds transmit off from the moment it accepts the plan (sidekick.md, Firmware updates), so this
// page holds nothing and may be locked or closed from here on.
async function runUpdate(plan) {
  fwMine = plan;
  fwStatus = null;
  fwReloadOnClose = false;
  fwStartNote = '';
  renderFwUpdates();
  fwShow('progress', { title: 'Updating the station', steps: [], note: '' });
  var why = await postFwPlan(plan);
  if (why) return fwResult({ ok: false, text: why }, '');
  followFw();
}

// POST /api/fw/start, once. {sent: false, err} when the request did not get through, with the
// browser's own words for it. Else {sent: true, why, code}: why '' when the update started, or
// why not, in words, and the sidekick's code for it.
async function sendFwPlan(body) {
  var r;
  try {
    r = await MicroFT8Pairing.authFetch('/api/fw/start', {
      method: 'POST', headers: { 'Content-Type': 'text/plain' }, body: body,
    });
  } catch (e) {
    return { sent: false, err: String(e && e.message ? e.message : e) };
  }
  if (r.status == 401) {
    MicroFT8Pairing.needsReauth();
    return { sent: true, why: 'Press the button on the sidekick', code: '' };
  }
  var j = null;
  try { j = await r.json(); } catch (e) { /* an older sidekick answers 404 with no JSON */ }
  if (!r.ok || !j || j.ok !== true) {
    return { sent: true, code: (j && j.why) || '',
      why: j && j.why ? FwUpdates.whyText(j.why) : 'This sidekick’s firmware cannot update over the air yet; flash it over USB once' };
  }
  return { sent: true, why: '', code: '' };
}

// What the sidekick says of the plan a start request carried (FwUpdates.startCheck()).
async function fwStartCheck(plan) {
  var status = null;
  try {
    var r = await fetch('/api/fw/status', { cache: 'no-store' });
    if (r.ok) status = await r.json();
  } catch (e) { /* no answer here either: the next try says so */ }
  return FwUpdates.startCheck(status, plan.steps);
}

// Starts the firmware plan: '' when it started, else why not, in words. A request that did not
// get through is not known to have failed (FwUpdates.startCheck()), so the page asks the sidekick
// what it is doing and sends the request once more unless the plan is already running. Seen once
// (2026-11-15), cause unknown, so a start that needed this says so on the result (fwStartNote).
async function postFwPlan(plan) {
  fwStartNote = '';
  var a = await sendFwPlan(plan.body);
  if (a.sent) return a.why;
  await new Promise(function (resolve) { setTimeout(resolve, 1000); });
  var check = await fwStartCheck(plan);
  if (check === 'started') {
    fwStartNote = 'The start request got no answer (' + a.err + '), but the sidekick had it.';
    return '';
  }
  if (check === 'busy') return FwUpdates.whyText('busy');
  var b = await sendFwPlan(plan.body);
  if (!b.sent) {
    fwStartNote = 'The start request was sent twice (' + a.err + (b.err !== a.err ? '; ' + b.err : '') + ').';
    return 'The sidekick did not answer';
  }
  // Refused as busy: the first request arrived after all, between the question and the second.
  if (b.code === 'busy' && (await fwStartCheck(plan)) === 'started') b.why = '';
  if (!b.why) fwStartNote = 'The start request was sent twice: the first did not get through (' + a.err + ').';
  return b.why;
}

// How the firmware this page started ended, or null while it has not: a failure at any step, the
// main board's `done` when it was the last, or the sidekick's own result after its restart.
function fwOutcome(status) {
  if (!status) return null;
  if (status.state === 'failed') return FwUpdates.outcome(status, status.board, status.version);
  if (!fwMine) return null;
  var lastStep = fwMine.steps[fwMine.steps.length - 1];
  return FwUpdates.outcome(status, lastStep.board, lastStep.to);
}

// Polls the sidekick once a second while the firmware updates, on whichever phone notices one, and
// draws the progress sheet. A poll that fails is taken as the sidekick's own restart. It ends at
// a result, or when nothing is in flight any more on a phone that did not start it.
var FW_FOLLOW_MS = 12 * 60 * 1000;
async function followFw() {
  if (fwPolling) return;
  fwPolling = true;
  renderFwUpdates();
  var began = Date.now();
  var end = null;
  var seenBusy = false;
  var forgotten = 0;
  while (Date.now() - began < FW_FOLLOW_MS) {
    var status = null, reachable = true;
    try {
      var r = await fetch('/api/fw/status', { cache: 'no-store' });
      if (r.ok) status = await r.json(); else reachable = false;
    } catch (e) { reachable = false; }
    if (status && status.plan && status.plan.length) fwStatus = status;
    if (FwUpdates.busy(status)) seenBusy = true;
    end = fwOutcome(status);
    if (end) break;
    // The sidekick is answering, idle, with no word of this page's update: it lost power or
    // restarted partway and forgot it (bench, 2026-11-10). Ten seconds of that is an answer.
    forgotten = fwMine && reachable && status && status.state === 'idle' && seenBusy &&
      !(status.last && status.last.version === fwMine.steps[fwMine.steps.length - 1].to) ? forgotten + 1 : 0;
    if (forgotten >= 10) { end = { ok: false, text: 'The sidekick restarted during the update' }; break; }
    // Not this page's update, and it is over (or the sidekick restarted and forgot it).
    if (!fwMine && reachable && !FwUpdates.busy(status) && (seenBusy || Date.now() - began > 5000)) break;
    var canCancel = reachable && status && ['downloading', 'verifying', 'transferring'].indexOf(status.state) >= 0;
    fwShow('progress', {
      title: 'Updating the station',
      steps: FwUpdates.stepRows(fwStatus, reachable && FwUpdates.busy(status)),
      note: 'Keep the station powered.',
      cancel: canCancel ? 'Cancel update' : '',
    });
    await new Promise(function (resolve) { setTimeout(resolve, 1000); });
  }
  fwPolling = false;
  if (!fwMine) {
    if (end) {  // another phone's update: the same result, with no Retry, since it has no plan
      fwShow('result', { title: end.text, failed: !end.ok, cancel: 'Close' });
    } else {    // it ended; the radio bar and Settings say the rest
      fwShow('', {});
      renderFwUpdates();
    }
    checkFwUpdates();
    return;
  }
  if (!end) return fwResult(null, '');
  // The sidekick's new image carries its app, and Close reloads into it. A reload after the main
  // board's alone is harmless, and reads the station afresh.
  if (end.ok) fwReloadOnClose = true;
  fwResult(end, '');
}

// The result of this page's update. `end` null: the sidekick stopped answering for good.
function fwResult(end, detail) {
  // The app is the sidekick's: there is a new one to open only when the sidekick was updated.
  var newApp = !!fwMine && fwMine.steps.some(function (o) { return o.board === 'sidekick'; });
  // A page that did not start the update does not know its plan, so it says the radio may be off.
  // A failed one that restarted the main board (a roll-back) switched it off too.
  var mayBeOff = !fwMine || FwUpdates.updatesMain(fwMine);
  var radioNote = !fwMine ? 'If the radio switched itself off, switch it back on.'
    : FwUpdates.updatesMain(fwMine) ? 'Switch the radio back on. If it does not connect, switch it off and on.' : '';
  fwMine = null;
  var failed = !end || !end.ok;
  var fwFailedRows = end && !end.ok && fwStatus && fwStatus.state === 'failed' ? FwUpdates.stepRows(fwStatus, true) : [];
  fwShow('result', {
    title: end ? end.text : 'No answer from the sidekick',
    steps: failed ? fwFailedRows : [],
    note: !end ? 'Check that this phone is on the sidekick’s network, then reload.'
      : end.ok ? [radioNote,
        newApp ? 'Close opens the new app.' : '', fwStartNote].filter(Boolean).join(' ')
      : [detail || fwStartNote, mayBeOff ? 'If the radio switched itself off, switch it back on.' : ''].filter(Boolean).join(' '),
    // Retry opens the review again, against what is published then.
    failed: failed, retry: failed && !!end, cancel: 'Close',
  });
  renderFwUpdates();
}

function fwCloseReloads() {
  return fwReloadOnClose || appIsStale;
}

// One line for Software update's Installed: the station's version, or each board's while they differ.
function installedText(cfg) {
  var sk = FwUpdates.versionText(cfg.sk_fw_version), host = FwUpdates.versionText(cfg.host_fw_version);
  if (!sk && !host) return '\u2014';
  if (!host || sk === host) return sk || host;
  return 'Sidekick ' + (sk || '\u2014') + ' \u00b7 Main board ' + host;
}

// What the sidekick says each board runs, from every config reply (settings_ui.js, updateNetInfo()):
// [sidekick version, main board version, sidekick proto, main board proto]. Drawn again when it changes.
function noteFirmware(fwNow) {
  if (fwNow.join('|') !== [fwRunning.sidekick || '', fwRunning.main || '', fwLink.sidekickProto, fwLink.mainProto].join('|')) {
    fwRunning.sidekick = fwNow[0];
    fwRunning.main = fwNow[1];
    fwLink = { hostLinked: !!fwNow[1], sidekickProto: fwNow[2], mainProto: fwNow[3] };
    renderFwUpdates();
  }
}

function init() {
  document.getElementById('updOpen').onclick = function () { openFwReview(''); };
  document.getElementById('updSwitch').onclick = function () {
    openFwReview(FwUpdates.channelOf(fwRunning) === 'stable' ? 'dev' : 'stable');
  };
  // Retry is for what was tried: the update, or the switch to the channel it was for.
  document.getElementById('fwRetry').onclick = function () { fwShow('', {}); openFwReview(fwTarget); };
  document.getElementById('fwCancel').onclick = async function () {
    if (fwSheetMode === 'progress') {
      try { await MicroFT8Pairing.authFetch('/api/fw/cancel', { method: 'POST' }); } catch (e) { /* the next poll shows where it is */ }
      return;
    }
    // The page that ran the update reloads into what it installed, and so does a page that only
    // watched one and is now older than the app the sidekick serves.
    if (fwCloseReloads()) { location.reload(); return; }
    fwShow('', {});
    // At once, from what is already read: checkFwUpdates() draws only after its fetches, and Update
    // is hidden while the sheet is up.
    renderFwUpdates();
    checkFwUpdates();
  };
  checkFwUpdates();
  document.addEventListener('visibilitychange', checkFwUpdates);
  setInterval(checkFwUpdates, 60000);
}

return {
  loadNotes: loadNotes,
  fwManifests: fwManifests, fwManifestErr: function () { return fwManifestErr; },
  fwSheetMode: function () { return fwSheetMode; },
  fwMine: function () { return fwMine; }, fwPolling: function () { return fwPolling; },
  fwReloadOnClose: function () { return fwReloadOnClose; },
  fwPlan: fwPlan, renderFwUpdates: renderFwUpdates, noteFirmware: noteFirmware, fwCloseReloads: fwCloseReloads,
  installedText: installedText,
  runUpdate: runUpdate,
  init: init
};
})();
