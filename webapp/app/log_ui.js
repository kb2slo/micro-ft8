// One continuous list of QSOs (docs/architecture/webapp.md, QSOs): the log read by record, newest first by
// date, time and ID, a page at a time as the list scrolls (loadMoreLog()), with a header wherever a row's
// date differs from the row above it. New QSOs are read from the newest down to one already shown
// (refreshLogHead()) and go on top.
//
// How this file sits beside app.html (docs/architecture/webapp.md, Build: The script by area): it needs
// bands.js, callinfo.js and qrz_ui.js, and uses app.html's own globals (currentView, esc(), fmtAgo(),
// LOG_REFRESH_MS, refreshOpLog() and others) when called, never while loading. Its reads of the log
// (logFetchJson(), readLogPages()) are Operate's and QRZ sync's too. Loading it only defines; app.html calls
// init() once, where its script held these handlers and the refresh timer, and logShown() each time the QSOs
// tab is shown.
//
// Plain global, like callinfo.js: no module system. Not strict, as app.html's script is not.
var LogUi = (function () {

// Every read of the log goes through here. A read in flight when the sidekick restarts may never
// settle (44 s in Chromium, 2026-11-11), and each caller holds a busy flag while it waits, so one
// such read stopped the QSOs list until a reload. The timer covers the body as well as the headers:
// a reply cut off after its headers hangs the same way. A live sidekick answers a log read, a
// failure included, within the 5 s it waits on the main board.
var LOG_FETCH_TIMEOUT_MS = 10000;
async function logFetchJson(url) {
  var ac = new AbortController();
  var timer = setTimeout(function () { ac.abort(); }, LOG_FETCH_TIMEOUT_MS);
  try {
    var r = await fetch(url, { cache: 'no-store', signal: ac.signal });
    return await r.json();
  } finally {
    clearTimeout(timer);
  }
}

var logLoadedOnce = false;
var logCursor = '';          // before= for the next older page; '' before the first
var logShownIds = {};        // record id -> true, for every row in the list
var logGroupEls = {};        // 'YYYYMMDD' -> its <div class=daygroup>, so a row lands under its own day
var logDone = false;         // the oldest record is in the list
var logLoading = false;
var logRefreshing = false;
var logRefreshAgain = false; // a refresh asked for while one runs: run it again after, or it misses a QSO written meanwhile
var logRenderedAny = false;
var dayFullRowsCache = {};   // 'YYYYMMDD' -> Promise<every row of that day> (fetchAllEntries()), so the
                             // header's count and POTA/SOTA link and a tap on Download ADI read a day once

var LOG_ENTRY_FETCH = 10;    // rows per /api/log/entries call
var LOG_ENTRY_GOAL = 15;     // rows to append per loadMoreLog() batch

// Pages of the log by record, newest first, from the newest or after `before` (logCursorOf()), until a page
// comes back empty, `want` rows are in (0 for no limit), or a row `held` names (id -> true) is reached:
// the list is shown newest first without a gap, so everything past it is held too. `params` narrows it
// ('&date=20261125', '&unsent=1'). A page cut short says so, and the next carries on from its last row.
async function readLogPages(params, before, want, held, onPage) {
  var rows = [], cursor = before || '', total = null, summary = null, end = false;
  for (;;) {
    var j = await logFetchJson('/api/log/entries?take=' + LOG_ENTRY_FETCH + (params || '') +
                               (cursor ? '&before=' + cursor : ''));
    if (!j.ok) throw new Error(j.why || 'entries failed');
    if (total === null && j.total != null) { total = j.total; summary = j.summary || null; }
    var page = j.entries || [];
    if (!page.length) { end = true; break; }
    var reached = false;
    for (var k = 0; k < page.length; k++) {
      if (held && held[page[k].id]) { reached = true; break; }
      rows.push(page[k]);
    }
    cursor = logCursorOf(page[page.length - 1]);
    if (onPage) onPage(rows.length, total);
    if (reached || (want && rows.length >= want)) break;
  }
  return { rows: rows, cursor: cursor, end: end, total: total, summary: summary };
}

function dayLabel(name) {
  // name is "YYYYMMDD.adi" (qso_browse.cpp / file_list.cpp). Always renders
  // YYYY-MM-DD, as the station's own date format -- "(Today)" is a suffix on that, not a replacement
  // for it, so the date itself never disappears from the one row it'd be
  // most useful to have handy (e.g. reading it off for a paper log).
  var y = name.slice(0, 4), mo = name.slice(4, 6), d = name.slice(6, 8);
  var today = new Date();
  var todayStr = today.getUTCFullYear() + String(today.getUTCMonth() + 1).padStart(2, '0') +
                String(today.getUTCDate()).padStart(2, '0');
  var date = y + '-' + mo + '-' + d;
  return (name.slice(0, 8) === todayStr) ? (date + ' (Today)') : date;
}

// Reconstructs a QSO row's UTC epoch from its day file's own date ("YYYYMMDD.adi",
// same parse as dayLabel() above) plus its own "HH:MM" time_on -- ADIF's
// TIME_ON is minute precision, which is exactly what fmtAgo()/fmtDuration()
// already render at past the first minute. Null when time_on is qso_browse.cpp's
// own "unknown" placeholder ("??:??") rather than a real time.
function qsoEpochMs(file, timeStr) {
  var m = /^(\d{2}):(\d{2})$/.exec(timeStr || '');
  if (!m || !/^\d{8}/.test(file || '')) return null;
  var y = parseInt(file.slice(0, 4), 10), mo = parseInt(file.slice(4, 6), 10), d = parseInt(file.slice(6, 8), 10);
  return Date.UTC(y, mo - 1, d, parseInt(m[1], 10), parseInt(m[2], 10));
}

// The day's group, made the first time a row of that day arrives: on top for a new QSO's day, at the end
// for an older day reached by scrolling. Every day opens (maintainer, 2026-11-26: one stream, dated as it
// goes); a tap on its header folds it.
function logGroupFor(day, atTop) {
  var group = logGroupEls[day];
  if (group) return group;
  var list = document.getElementById('logList');
  group = document.createElement('div');
  group.className = 'daygroup';
  var head = document.createElement('div');
  head.className = 'day';
  // Tapping the header toggles collapse; Download ADI is a different action and stops the click from also
  // reaching this handler below.
  head.onclick = function () { group.classList.toggle('collapsed'); };
  var toggle = document.createElement('span');
  toggle.className = 'daytoggle';
  toggle.innerHTML = '<svg class=daychevron viewBox="0 0 24 24"><path d="M6 9l6 6 6-6"/></svg>';
  var dayText = document.createElement('span');
  dayText.className = 'daydate';
  toggle.appendChild(dayText);
  head.appendChild(toggle);
  var dlink = document.createElement('a');
  dlink.className = 'dlink';
  dlink.href = '#';
  dlink.textContent = 'Download ADI';
  dlink.onclick = function (ev) {
    ev.preventDefault();
    ev.stopPropagation();
    downloadDayAdif(day, dlink);
  };
  head.appendChild(dlink);
  group.appendChild(head);
  // Rows live in their own grid/overflow wrapper, not directly under .daygroup -- that's what lets the
  // collapse animate to/from the content's real height (grid-template-rows 1fr<->0fr) instead of a guessed
  // max-height.
  var daybody = document.createElement('div');
  daybody.className = 'daybody';
  var inner = document.createElement('div');
  inner.className = 'daybody-inner';
  daybody.appendChild(inner);
  group.appendChild(daybody);
  if (atTop && list.firstChild) list.insertBefore(group, list.firstChild);
  else list.appendChild(group);
  logGroupEls[day] = group;
  return group;
}

// The header's count: the rows shown, until the day's full read says how many it holds (refreshDayLinkText()).
function setDayCount(day, n) {
  var group = logGroupEls[day];
  if (group) group.querySelector('.daydate').textContent = dayLabel(day) + ' · ' + n + ' QSO' + (n === 1 ? '' : 's');
}

// Rows newest first, each under its day: at the end as the list scrolls, or on top for QSOs logged since
// (atTop), newest on top either way. A row already shown is not shown twice.
function appendLogRows(rows, atTop) {
  var list = document.getElementById('logList');
  if (!logRenderedAny && rows.length) list.innerHTML = ''; // clear the "Loading…" placeholder
  var days = {};
  (atTop ? rows.slice().reverse() : rows).forEach(function (q) {
    if (logShownIds[q.id]) return;
    logShownIds[q.id] = true;
    var day = q.date || '';
    days[day] = true;
    var group = logGroupFor(day, atTop);
    var inner = group.querySelector('.daybody-inner');
    var row = document.createElement('div');
    row.className = 'frow';
    // Field-found 2026-09-22: a logged QSO carries the other station's own <gridsquare> right here, but
    // nothing was caching it, so opening that callsign's card right after logging said "not seen sending a
    // grid yet this session". A completed QSO is at least as trustworthy a source as a bare decode.
    CallInfo.learnGrid(q.call, q.grid);
    // data-ts, not just the rendered text -- refreshVisibleAgo() re-reads it every second while QSOs is
    // the visible view, so a QSO logged minutes ago does not show a stale age.
    var qts = qsoEpochMs(day, q.time);
    // Best-effort: geo data may still be loading on a cold page, and shortLocation() returns '' then.
    var qShortLoc = q.grid ? CallInfo.shortLocation(q.grid) : '';
    row.innerHTML =
      '<div class=frow-main>' +
        '<div><span><span class="call callink" data-call="' + esc(q.call) + '">' + esc(q.call) + '</span>' +
        (q.grid ? '<span class=grid>' + CallInfo.gridLink(q.grid) + (qShortLoc ? ' · ' + esc(qShortLoc) : '') + '</span>' : '') + '</span>' +
        (qts !== null ? '<span class=ago data-ts="' + qts + '">' + fmtAgo(qts) + '</span>' : '') + '</div>' +
        '<span class=sub><span>' + esc(q.time) + (q.imported ? ' <span class=qtag title="Imported from QRZ">QRZ</span>' : '') +
        '</span><span>' + esc(qsoBandText(q)) + '</span><span>' +
        fmtRst(q.rst_sent) + '/' + fmtRst(q.rst_rcvd) + '</span></span>' +
      '</div>' +
      (function () {
        var distBearing = (q.my_grid && q.grid) ? fmtDistBearing(q.my_grid, q.grid) : '';
        if (!q.my_grid && !q.comment && !distBearing) return '';
        return '<div class=frow-extra>' +
          (q.my_grid ? '<span class=degrid>DE ' + CallInfo.gridLink(q.my_grid) + '</span>' : '') +
          (distBearing ? '<span class=distbearing>' + esc(distBearing) + '</span>' : '') +
          (q.comment ? '<span class=comment>' + esc(q.comment) + '</span>' : '') +
        '</div>';
      })();
    if (atTop) inner.insertBefore(row, inner.firstChild || null);
    else inner.appendChild(row);
    logRenderedAny = true;
    var callEl = row.querySelector('.callink');
    if (callEl) {
      callEl.onclick = function () { showCallInfo(callEl.getAttribute('data-call')); };
    }
  });
  Object.keys(days).forEach(function (day) {
    var group = logGroupEls[day];
    setDayCount(day, group.querySelectorAll('.frow').length);
    // A QSO logged since changes the day it lands in; a day reached by scrolling is read once.
    if (atTop) delete dayFullRowsCache[day];
    refreshDayLinkText(day, group.querySelector('.dlink'));
  });
}

// Best-effort: fills in a day's POTA/SOTA reference counts once its full row
// set is fetched. A failed fetch just leaves the plain "Download ADI" text
// -- the exact single-file download in downloadDayAdif() below still works
// either way, it only loses the n-fer split.
function refreshDayLinkText(day, dlinkEl) {
  dayFullRows(day).then(function (rows) {
    setDayCount(day, rows.length);
    var refs = dayActivationRefs(rows);
    var parts = [];
    if (refs.pota.length) parts.push(refs.pota.length + ' POTA');
    if (refs.sota.length) parts.push(refs.sota.length + ' SOTA');
    dlinkEl.textContent = 'Download ADI' + (parts.length ? ' (' + parts.join(', ') + ')' : '');
  }).catch(function () {});
}

// Mirrors adif.cpp's adif_format_log_record() field-for-field: same tag
// order, same omit rules for empty grid/my_gridsquare/comment and a -99
// (no-report) rst, same no-trailing-space-after-mode quirk -- so a
// downloaded file merges cleanly with the main board's own archives on identical
// keys instead of just looking similar. mode/station_callsign came onto the
// wire (porta_proto.h's porta_qso_entry_row_t) and into /api/log/entries
// specifically to make this possible without a second, raw-bytes relay path
// -- FILE_READ deliberately never ships raw ADIF (see that header's own
// comment). time_on here is "HHMM" (the colon stripped from the already-
// truncated display value) rather than "HHMMSS": ADIF's TIME_ON accepts
// either width, and seconds were never on the wire to begin with.
function adifField(tag, value, trailingSpace) {
  return '<' + tag + ':' + value.length + '>' + value + (trailingSpace === false ? '' : ' ');
}
// A download's header (docs/architecture/logging.md, Export): what wrote it, as ADIF names a header's
// PROGRAMID and PROGRAMVERSION, which loggers and TQSL read to say where a file came from, and the ADIF version
// its fields follow (SUBMODE FT4, ADIF 3.1.1 on). The version is this page's build, or "dev" for a page served
// unbuilt.
var ADIF_VER = '3.1.4';
function adifHeader() {
  var ver = /^__/.test(APP_BUILD) || !APP_BUILD ? 'dev' : APP_BUILD;
  return 'ADIF EXPORT\n' + adifField('adif_ver', ADIF_VER) + '\n' + adifField('programid', 'micro-FT8') + '\n' +
    adifField('programversion', ver) + '\n<eoh>\n';
}
function adifFieldIfSet(tag, value) {
  return value ? adifField(tag, value) : '';
}
// q.band is qso_browse.cpp's *display* value ("20m", lower-case, matching
// this app's own convention) -- ADIF wants a unit-bearing upper-case token
// ("20M"). Only emit one when it's a band BANDS actually knows: qso_browse's
// own last-resort fallback (an unrecognized frequency, or none at all) puts
// a raw freq string or "?" in this same field for display purposes, neither
// of which is a valid ADIF BAND value.
function adifBandTag(band) {
  var known = BANDS.some(function (b) { return b.name === band; });
  return known ? band.toUpperCase() : '';
}
// `sig`, when given, is one bucket from groupRowsByReference() below: the
// n-fer export's per-file single reference replaces the device's own
// comma-list fields with the exact fields each program's importer reads
// (architecture/logging.md) -- POTA wants MY_SIG/MY_SIG_INFO (confirmed
// against pota.app's real importer, docs/architecture/logging.md; MY_POTA_REF is not read
// yet), SOTA wants
// MY_SOTA_REF scoped to the one summit this file is for. Omitted (the plain
// per-day/full-archive download), the record keeps the raw comma lists
// exactly as logged -- that download is the truthful superset, not an
// upload-ready file.
function buildAdifRecord(q, dateStr, sig) {
  var out = '';
  out += adifField('call', q.call || '');
  out += adifFieldIfSet('gridsquare', q.grid);
  // In ADIF FT4 is a submode of MFSK (adif_format_log_record() writes it the same way); FT8 is a mode.
  var ft4 = q.mode === 'FT4';
  out += adifField('mode', ft4 ? 'MFSK' : (q.mode || ''), false);
  if (ft4) out += adifField('submode', 'FT4');
  out += adifField('qso_date', dateStr);
  out += adifField('time_on', (q.time || '').replace(':', ''));
  out += adifField('freq', q.freq || '');
  out += adifFieldIfSet('band', adifBandTag(q.band));
  out += adifField('station_callsign', q.station_callsign || '');
  out += adifFieldIfSet('my_gridsquare', q.my_grid);
  if (q.rst_sent != null && q.rst_sent !== -99) out += adifField('rst_sent', String(q.rst_sent));
  if (q.rst_rcvd != null && q.rst_rcvd !== -99) out += adifField('rst_rcvd', String(q.rst_rcvd));
  out += adifFieldIfSet('comment', q.comment);
  if (sig && sig.program === 'POTA') {
    out += adifField('my_sig', 'POTA');
    out += adifField('my_sig_info', sig.ref);
  } else if (sig && sig.program === 'SOTA') {
    out += adifField('my_sota_ref', sig.ref);
  } else {
    out += adifFieldIfSet('my_pota_ref', q.my_pota_ref);
    out += adifFieldIfSet('my_sota_ref', q.my_sota_ref);
  }
  out += '<eor>\n';
  return out;
}

// A logged QSO's band, mode and frequency, as a decode batch's header names them: "20m FT4 · 14.080 MHz"
// (webapp.md, QSOs). The mode is what the main board logged, FT8 or FT4 (qso_browse.cpp folds ADIF's
// MFSK/FT4 back to FT4).
function qsoBandText(q) {
  var head = [q.band, q.mode].filter(function (x) { return x; }).join(' ');
  return head + (q.freq ? ' · ' + q.freq + ' MHz' : '');
}

// Distinct POTA/SOTA references logged across a set of rows (each row's
// my_pota_ref/my_sota_ref is a comma list, architecture/logging.md) --
// drives both the day-link's "(N POTA, M SOTA)" count and
// groupRowsByReference() below.
function dayActivationRefs(rows) {
  var pota = [], sota = [], seen = {};
  rows.forEach(function (q) {
    (q.my_pota_ref || '').split(',').forEach(function (ref) {
      ref = ref.trim();
      if (ref && !seen['P:' + ref]) { seen['P:' + ref] = true; pota.push(ref); }
    });
    (q.my_sota_ref || '').split(',').forEach(function (ref) {
      ref = ref.trim();
      if (ref && !seen['S:' + ref]) { seen['S:' + ref] = true; sota.push(ref); }
    });
  });
  pota.sort();
  sota.sort();
  return { pota: pota, sota: sota };
}

// One bucket per distinct reference, each holding every row logged under it.
// A QSO worked during more than one simultaneous activation (a 2-fer) lands
// in more than one bucket -- the device's own log is the truthful superset
// (one record per QSO, every reference as a comma list); this split only
// happens here, at export time (architecture/logging.md), never on the
// device.
function groupRowsByReference(rows) {
  var buckets = [], byKey = {};
  function bucketFor(program, ref) {
    var key = program + ':' + ref;
    if (!byKey[key]) {
      byKey[key] = { program: program, ref: ref, rows: [] };
      buckets.push(byKey[key]);
    }
    return byKey[key];
  }
  rows.forEach(function (q) {
    (q.my_pota_ref || '').split(',').forEach(function (ref) {
      ref = ref.trim();
      if (ref) bucketFor('POTA', ref).rows.push(q);
    });
    (q.my_sota_ref || '').split(',').forEach(function (ref) {
      ref = ref.trim();
      if (ref) bucketFor('SOTA', ref).rows.push(q);
    });
  });
  buckets.sort(function (a, b) {
    if (a.program !== b.program) return a.program < b.program ? -1 : 1;
    return a.ref < b.ref ? -1 : (a.ref > b.ref ? 1 : 0);
  });
  return buckets;
}

// CALL@PARK-YYYYMMDD.adi (architecture/logging.md), generalized to SOTA: a
// summit reference's own "/" (e.g. "W7O/CC-001") can't appear in a filename
// component, so only the filename gets it swapped for "-"; the ADIF field
// value itself (my_sig_info / my_sota_ref) keeps the real reference.
function exportFileBaseName(callsign, bucket, dateStr) {
  var safeRef = bucket.ref.replace(/\//g, '-');
  return (callsign || 'NOCALL') + '@' + safeRef + '-' + dateStr;
}

// Loops /api/log/entries past whatever page size the Log tab itself has
// loaded so far -- the visible list may only hold the first screenful of a
// long day, and a download has to carry all of it, not just what's rendered.
// Chrome (and others) silently append .txt to a download whose extension it
// doesn't recognize, if the Blob's MIME type is text/* -- a generic binary
// type sidesteps that guess entirely. The name is always forced to
// lowercase .adi regardless of source casing: this device's own file list
// reports names like "20260915.ADI" (uppercase -- the main board always
// writes lowercase, so something else on the path uppercases it; separate
// from this bug and not chased here, since forcing the extension makes it
// moot for the one thing the operator actually sees, the saved filename).
function triggerAdifDownload(baseName, text) {
  var blob = new Blob([text], { type: 'application/octet-stream' });
  var url = URL.createObjectURL(blob);
  var a = document.createElement('a');
  a.href = url;
  a.download = baseName.replace(/\.[^.]*$/, '') + '.adi';
  document.body.appendChild(a);
  a.click();
  a.remove();
  URL.revokeObjectURL(url);
}

// Every row of one day, in the order logged (the pages come newest first), a page of LOG_ENTRY_FETCH at a
// time, each from the last row of the one before: a page the main board's Port A queue or the sidekick's
// reply cut short (row ujtv) loses nothing.
async function fetchAllEntries(day) {
  var got = await readLogPages('&date=' + day, '', 0, null);
  return got.rows.reverse();
}
// What a download holds of a day: what this station logged. QSOs imported from QRZ are QRZ's already.
function ownRows(rows) {
  return rows.filter(function (q) { return !q.imported; });
}

// Memoized: refreshDayLinkText() (appendLogRows(), above) and a tap on the day's own link both need the
// day's complete row set, and must see the same data rather than racing two separate reads.
function dayFullRows(day) {
  if (!dayFullRowsCache[day]) {
    var p = fetchAllEntries(day);
    dayFullRowsCache[day] = p;
    // A read that failed is not kept: the next ask reads again.
    p.catch(function () { if (dayFullRowsCache[day] === p) delete dayFullRowsCache[day]; });
  }
  return dayFullRowsCache[day];
}

async function downloadDayAdif(day, linkEl) {
  var origText = linkEl.textContent;
  linkEl.textContent = 'Preparing…';
  try {
    var dateStr = day;
    var rows = ownRows(await dayFullRows(day));
    var refs = dayActivationRefs(rows);
    if (!refs.pota.length && !refs.sota.length) {
      var text = adifHeader() +
                rows.map(function (q) { return buildAdifRecord(q, dateStr); }).join('');
      triggerAdifDownload(day, text);
    } else {
      await downloadDayNfer(rows, dateStr);
    }
  } catch (e) {
    failMsg(String(e && e.message ? e.message : e));
  } finally {
    linkEl.textContent = origText;
  }
}

// The n-fer split (architecture/logging.md): one file per distinct
// reference logged that day, each with just that reference's own fields (buildAdifRecord()'s
// `sig` argument) so an upload to pota.app or the SOTA database never mixes
// two parks'/summits' QSOs in one file. Staggered per the Step 0 Safari
// de-risk test (multiple Blob downloads from one click, ~150 ms apart, all
// land without a browser prompt or block).
async function downloadDayNfer(rows, dateStr) {
  var buckets = groupRowsByReference(rows);
  var callsign = (rows[0] && rows[0].station_callsign) || '';
  for (var i = 0; i < buckets.length; i++) {
    var bucket = buckets[i];
    var text = adifHeader() +
              bucket.rows.map(function (q) { return buildAdifRecord(q, dateStr, bucket); }).join('');
    triggerAdifDownload(exportFileBaseName(callsign, bucket, dateStr), text);
    if (i < buckets.length - 1) {
      await new Promise(function (resolve) { setTimeout(resolve, 150); });
    }
  }
}

// Its own walk of the whole log, apart from the list's, so it is whole whether or not the operator has
// scrolled the tab at all: newest day first, each day in the order logged.
async function downloadAllAdif(linkEl) {
  var origText = linkEl.textContent;
  try {
    var got = await readLogPages('&own=1', '', 0, null, function (n, total) {
      linkEl.textContent = 'Preparing… ' + n + (total != null ? '/' + total : '');
    });
    var days = [], byDay = {};
    got.rows.forEach(function (q) {
      var day = q.date || '';
      if (!byDay[day]) { byDay[day] = []; days.push(day); }
      byDay[day].push(q);
    });
    var parts = [];
    days.forEach(function (day) {
      byDay[day].reverse().forEach(function (q) { parts.push(buildAdifRecord(q, day)); });
    });
    triggerAdifDownload('micro-ft8-log', adifHeader() + parts.join(''));
  } catch (e) {
    failMsg(String(e && e.message ? e.message : e));
  } finally {
    linkEl.textContent = origText;
  }
}

// Clears every QSO the main board holds.
// Confirms first — destructive. Reloads the Log list on success. Active-day
// LOCK during TX/decode leaves today's file; the host NAKs only when nothing
// could be removed.
async function clearAllAdif() {
  if (!MicroFT8Pairing.getToken()) {
    failMsg('Press the button on the sidekick');
    return;
  }
  if (!window.confirm('Delete all ADI log files on the radio?')) return;
  try {
    var r = await MicroFT8Pairing.authFetch('/api/log/files', { method: 'DELETE' });
    if (r.status === 401) {
      MicroFT8Pairing.needsReauth();
      failMsg('Press the button on the sidekick');
      return;
    }
    var j = await r.json().catch(function () { return {}; });
    if (!r.ok || j.ok === false) {
      failMsg('Clear failed: ' + (j.why || r.status));
      return;
    }
    await logReload();
  } catch (e) {
    failMsg(String(e && e.message ? e.message : e));
  }
}

// The list read again from the top: after Clear all, and after an import brings QSOs in among the days shown.
async function logReload() {
  logCursor = '';
  logShownIds = {};
  logGroupEls = {};
  renderLogSummary(null, null);
  logRenderedAny = false;
  logDone = false;
  dayFullRowsCache = {};
  if (!logLoadedOnce) return;
  document.getElementById('logList').innerHTML =
    '<p style="padding:0 1rem;color:GrayText">Loading…</p>';
  document.getElementById('logMore').hidden = false;
  await loadMoreLog();
}

// The next older page or so of the log, below what the list shows; then again while the end of the list is
// still in view, so a tall screen fills.
async function loadMoreLog() {
  if (logLoading || logDone) return;
  logLoading = true;
  try {
    var got = await readLogPages('', logCursor, LOG_ENTRY_GOAL, null);
    if (!logCursor) renderLogSummary(got.total, got.summary);
    appendLogRows(got.rows, false);
    logCursor = got.cursor;
    if (got.end) logDone = true;
  } catch (e) {
    if (!logRenderedAny) {
      document.getElementById('logList').innerHTML =
        '<p style="padding:0 1rem;color:GrayText">' + (mainBoardAway() ? noMainText() : 'no reply from sidekick') + '</p>';
    }
  } finally {
    logLoading = false;
    if (logDone && !logRenderedAny) {
      document.getElementById('logList').innerHTML =
        '<p style="padding:0 1rem;color:GrayText">No QSOs</p>';
    }
    document.getElementById('logMore').hidden = logDone;
  }
  if (logMoreInView && !logDone && logRenderedAny) setTimeout(loadMoreLog, 0);
}
// The line at the end of the list: in view, or within a screen of it, the next page loads. The list scrolls in
// its tab or in Operate's QSOs pane, whichever holds it, so each is watched: logMoreSeen, by scroller.
var logMoreInView = false;
var logMoreSeen = {};
// The line at the top of QSOs: how many QSOs, over what dates, on how many days, from the summary every page
// of the whole log carries (webapp.md, QSOs). Hidden with no QSO, and until the first page.
function renderLogSummary(total, summary) {
  var el = document.getElementById('logSummary');
  var text = total == null ? '' : CallInfo.logSummaryText(total, summary);
  el.textContent = text;
  el.hidden = !text;
}

// QSOs logged since the list was read: the newest pages down to a QSO already shown, on top. Only while the
// list is on the screen; Operate follows today's with refreshOpLog().
// Whether the list is on the screen: its tab, or Operate with a QSOs pane open (op_clock.js, Operate's panes).
function logOnScreen() {
  return currentView === 'log' || (currentView === 'operate' && !document.getElementById('opQsoPane').hidden);
}
async function refreshLogHead() {
  if (logRefreshing) { logRefreshAgain = true; return; }
  if (!logLoadedOnce || logLoading) return;
  if (!logOnScreen()) return;
  // The first page has not come: its read failed, and nothing else asks for it again, since the end of the
  // list never comes into view under "no reply". A read still in flight returned above.
  if (!logRenderedAny && !logDone) { loadMoreLog(); return; }
  logRefreshing = true;
  try {
    var got = await readLogPages('', '', 0, logShownIds);
    renderLogSummary(got.total, got.summary);
    if (got.rows.length) appendLogRows(got.rows, true);
  } catch (e) { /* next tick */ } finally {
    logRefreshing = false;
    if (logRefreshAgain) { logRefreshAgain = false; setTimeout(refreshLogHead, 0); }
  }
}

// A QSO is logged on the main board as its RR73, RRR or 73 starts (autoseq.md, The slot cycle): a TX
// event turning active with such a message is the moment to read today's file, rather than the next
// poll up to 8 s later (webapp.md, Screens: QSOs). Read twice, in case the first read races the write.
function txLogsQso(x) {
  return /\s(RR73|RRR|73)$/.test(String(x || '').trim());
}
var LOG_KICK_MS = [500, 2000];
// loggedMs: when the station logged the QSO (the TX event's time), 0 when not known.
function kickLogRefresh(loggedMs) {
  LOG_KICK_MS.forEach(function (ms) {
    setTimeout(function () { refreshLogHead(); refreshOpLog(); }, ms);
  });
  // The QRZ row counts the new QSO once it is in the file, when its tab is the one showing; with
  // sending by itself on, the QSO goes up whichever tab is.
  setTimeout(function () {
    var live = QrzUi.qrzCred().live;
    // A page that slept sees the QSO late, maybe after a run since has read it: then nothing waits.
    if (QrzUi.qrzQsoSeen(loggedMs, QrzUi.qrz.readAt)) { QrzUi.renderQrzRow(); return; }
    if (live) QrzUi.qrz.waiting += 1;  // the row says so until a run has taken it (qrzRowModel())
    if (currentView === 'log' || live) QrzUi.qrzRun(false, false, true);
  }, QrzUi.QRZ_AFTER_QSO_MS);
}

// The cursor after a row, for the next page: date, HHMM and ID.
function logCursorOf(q) {
  return (q.date || '0') + '.' + (String(q.time || '').replace(/\D/g, '').slice(0, 4) || '0') + '.' + q.id;
}

// Space left on the main board's log storage, from the live storage_*_kb lines. Hidden while the
// main board has not said (not answering, or USB mass storage has the filesystem). Turns red
// under 10% free, when the daily logs are close to filling it.
function updateLogFree(cfg) {
  var el = document.getElementById('logFree');
  var total = parseInt(cfg.storage_total_kb, 10), used = parseInt(cfg.storage_used_kb, 10);
  if (!(total > 0) || !(used >= 0)) { el.hidden = true; return; }
  var free = Math.max(0, total - used);
  var mb = function (kb) { return kb >= 1024 ? (kb / 1024).toFixed(1) + ' MB' : kb + ' KB'; };
  el.textContent = mb(free) + ' free of ' + mb(total);
  el.classList.toggle('low', free * 10 < total);
  el.hidden = false;
}

// Each time the QSOs tab is shown (app.html, showView()): the first time, its first page; after that, what was
// logged while another tab was open.
function logShown() {
  if (!logLoadedOnce) {
    logLoadedOnce = true;
    document.getElementById('logList').innerHTML = '<p style="padding:0 1rem;color:GrayText">Loading…</p>';
    loadMoreLog();
  } else {
    refreshLogHead(); // whatever was logged while another tab was open, now rather than on the next poll
  }
}

function init() {
  if (typeof IntersectionObserver === 'function') {
    ['view-log', 'paneQsoBox'].forEach(function (id) {
      new IntersectionObserver(function (entries) {
        logMoreSeen[id] = entries[entries.length - 1].isIntersecting;
        logMoreInView = !!(logMoreSeen['view-log'] || logMoreSeen.paneQsoBox);
        if (logMoreInView && logLoadedOnce) loadMoreLog();
      }, { root: document.getElementById(id), rootMargin: '0px 0px 100% 0px' }).observe(document.getElementById('logMore'));
    });
  }
  document.getElementById('logDownloadAll').onclick = function (ev) {
    ev.preventDefault();
    downloadAllAdif(this);
  };
  document.getElementById('logClearAll').onclick = function (ev) {
    ev.preventDefault();
    clearAllAdif();
  };
  setInterval(refreshLogHead, LOG_REFRESH_MS);
}

return {
  LOG_FETCH_TIMEOUT_MS: LOG_FETCH_TIMEOUT_MS, logFetchJson: logFetchJson, readLogPages: readLogPages,
  logCursorOf: logCursorOf, qsoEpochMs: qsoEpochMs, logShown: logShown, logLoadedOnce: function () { return logLoadedOnce; },
  logReload: logReload, updateLogFree: updateLogFree, buildAdifRecord: buildAdifRecord, txLogsQso: txLogsQso, kickLogRefresh: kickLogRefresh,
  // For the node tests (test_log_*.js, test_nfer_export.js): the export, the reads and the list's state.
  ADIF_VER: ADIF_VER, adifField: adifField, adifFieldIfSet: adifFieldIfSet, adifBandTag: adifBandTag, adifHeader: adifHeader,
  qsoBandText: qsoBandText, dayActivationRefs: dayActivationRefs, groupRowsByReference: groupRowsByReference,
  exportFileBaseName: exportFileBaseName, fetchAllEntries: fetchAllEntries, ownRows: ownRows, dayFullRows: dayFullRows,
  dayFullRowsCache: function () { return dayFullRowsCache; },
  downloadDayAdif: downloadDayAdif, downloadDayNfer: downloadDayNfer, downloadAllAdif: downloadAllAdif,
  loadMoreLog: loadMoreLog, refreshLogHead: refreshLogHead,
  logLoading: function () { return logLoading; }, logRefreshing: function () { return logRefreshing; },
  logDone: function () { return logDone; },
  init: init
};
})();
