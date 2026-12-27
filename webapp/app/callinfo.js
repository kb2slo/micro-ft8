// Shared callsign-info card, operator-requested 2026-09-22: "make it a
// common experience any time we select a callsign anywhere in the web
// app." Loaded by app.html via a plain <script> tag, for Operate's decode
// rows, QSOs' log rows and the map's pins; this file is a
// single self-contained IIFE that injects its own markup/styles into
// whichever page loads it and exposes one small API, `window.CallInfo`,
// rather than assuming the host page already defines any particular
// global. The host supplies what only *it* can know (the operator's own
// grid, a cached grid-lookup, QSO history, decode history) through a
// small options object; this file owns everything that's genuinely the
// same everywhere it's shown -- grid/distance/bearing math, and now
// (operator-requested, same day) live POTA/SOTA spot awareness, since a
// callsign's current activation is exactly the kind of thing that
// shouldn't depend on which page happened to already have that data
// loaded.
(function () {
'use strict';

function esc(s) {
  return String(s == null ? '' : s).replace(/[&<>"]/g, function (c) {
    return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c];
  });
}
// Every place a grid square is printed anywhere in the app (operator-
// requested 2026-09-23: "universal ... decodes, QSOs, call sign detail
// cards") should route through here rather than a bare esc(grid), so the
// link (#map?grid=..., app.html's hash route, which opens the Map tab
// framed on the square) and its exact shape live in one place.
function gridLink(grid) {
  return '<a class=gridlink href="#map?grid=' + encodeURIComponent(grid) + '">' + esc(grid) + '</a>';
}
function toRad(d) { return d * Math.PI / 180; }
function gridToLatLon(grid) {
  if (!grid || grid.length < 4) return null;
  var g = grid.toUpperCase();
  var A = 'A'.charCodeAt(0), Z0 = '0'.charCodeAt(0);
  var fl = g.charCodeAt(0) - A, fu = g.charCodeAt(1) - A;
  var sl = g.charCodeAt(2) - Z0, su = g.charCodeAt(3) - Z0;
  if (fl < 0 || fl > 17 || fu < 0 || fu > 17 || sl < 0 || sl > 9 || su < 0 || su > 9) return null;
  var lon = fl * 20 - 180 + sl * 2;
  var lat = fu * 10 - 90 + su * 1;
  if (g.length >= 6) {
    var tl = g.charCodeAt(4) - A, tu = g.charCodeAt(5) - A;
    if (tl >= 0 && tl <= 23 && tu >= 0 && tu <= 23) {
      lon += tl * (2 / 24) + (2 / 24) / 2;
      lat += tu * (1 / 24) + (1 / 24) / 2;
      return { lat: lat, lon: lon };
    }
  }
  lon += 1;
  lat += 0.5;
  return { lat: lat, lon: lon };
}
// Same field/square/subsquare parsing as gridToLatLon() above, but returns
// the square's real extent rather than collapsing it to one point -- needed
// below to tell whether a grid straddles a border, and to find a named
// place that falls inside the square itself rather than just near its
// center.
function gridToBBox(grid) {
  if (!grid || grid.length < 4) return null;
  var g = grid.toUpperCase();
  var A = 'A'.charCodeAt(0), Z0 = '0'.charCodeAt(0);
  var fl = g.charCodeAt(0) - A, fu = g.charCodeAt(1) - A;
  var sl = g.charCodeAt(2) - Z0, su = g.charCodeAt(3) - Z0;
  if (fl < 0 || fl > 17 || fu < 0 || fu > 17 || sl < 0 || sl > 9 || su < 0 || su > 9) return null;
  var lonMin = fl * 20 - 180 + sl * 2, latMin = fu * 10 - 90 + su * 1;
  var lonSpan = 2, latSpan = 1;
  if (g.length >= 6) {
    var tl = g.charCodeAt(4) - A, tu = g.charCodeAt(5) - A;
    if (tl >= 0 && tl <= 23 && tu >= 0 && tu <= 23) {
      lonMin += tl * (2 / 24);
      latMin += tu * (1 / 24);
      lonSpan = 2 / 24;
      latSpan = 1 / 24;
    }
  }
  return { lonMin: lonMin, lonMax: lonMin + lonSpan, latMin: latMin, latMax: latMin + latSpan };
}
function greatCircle(a, b) {
  var R = 6371;
  var dLat = toRad(b.lat - a.lat), dLon = toRad(b.lon - a.lon);
  var la1 = toRad(a.lat), la2 = toRad(b.lat);
  var h = Math.sin(dLat / 2) ** 2 + Math.cos(la1) * Math.cos(la2) * Math.sin(dLon / 2) ** 2;
  var km = R * 2 * Math.atan2(Math.sqrt(h), Math.sqrt(1 - h));
  var y = Math.sin(dLon) * Math.cos(la2);
  var x = Math.cos(la1) * Math.sin(la2) - Math.sin(la1) * Math.cos(la2) * Math.cos(dLon);
  var bearing = (Math.atan2(y, x) * 180 / Math.PI + 360) % 360;
  return { km: km, bearing: bearing };
}
// The station's distance unit (dist_unit in the config), which the page that loads this sets.
var distUnit = 'km';
function setDistUnit(u) {
  if (u === 'km' || u === 'mi') distUnit = u;
}
function fmtKmBearing(km, bearingDeg) {
  var value = distUnit === 'mi' ? km * 0.621371 : km;
  var bearing = String(Math.round(bearingDeg)).padStart(3, '0') + '°';
  return Math.round(value).toLocaleString() + ' ' + distUnit + ' ' + bearing;
}
function fmtDuration(totalSeconds) {
  var s = Math.max(0, Math.floor(totalSeconds));
  var d = Math.floor(s / 86400); s -= d * 86400;
  var h = Math.floor(s / 3600); s -= h * 3600;
  var m = Math.floor(s / 60); s -= m * 60;
  if (d > 0) return d + 'd ' + h + 'h';
  if (h > 0) return h + 'h ' + m + 'm';
  if (m > 0) return totalSeconds > 300 ? m + 'm' : m + 'm ' + s + 's';
  return s + 's';
}
function fmtAgo(ts) {
  if (!ts) return '';
  var secs = (Date.now() - ts) / 1000;
  return secs < 1 ? 'just now' : fmtDuration(secs) + ' ago';
}
function parseUtcIso(s) {
  if (!s) return NaN;
  return Date.parse(/Z$/.test(s) ? s : s + 'Z');
}
function fmtRst(v) {
  return (v === -99 || v == null) ? '—' : (v > 0 ? '+' + v : String(v));
}
// ---- the log on the main board (docs/architecture/webapp.md, QSOs and the callsign card) ----
// 'YYYYMMDD' as "Nov 11, 2026"; without the year when `noYear`.
var MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
function fmtLogDate(d, noYear) {
  var m = /^(\d{4})(\d{2})(\d{2})$/.exec(String(d || ''));
  if (!m || +m[2] < 1 || +m[2] > 12) return '';
  return MONTHS[+m[2] - 1] + ' ' + (+m[3]) + (noYear ? '' : ', ' + m[1]);
}
// From one date to another: "Nov 11 – Nov 27, 2026", the year once when both share it; one day alone.
function fmtLogRange(first, last) {
  if (!first) return '';
  if (!last || first === last) return fmtLogDate(first);
  var sameYear = String(first).slice(0, 4) === String(last).slice(0, 4);
  return fmtLogDate(first, sameYear) + ' – ' + fmtLogDate(last);
}
// The QSOs tab's line over the whole log: "303 QSOs · Nov 11 – Nov 27, 2026 · 16 days on the air". '' with no
// QSO. `sum` is the summary /api/log/entries serves, with its `total`.
function logSummaryText(total, sum) {
  if (!total) return '';
  var parts = [Number(total).toLocaleString('en-US') + (total === 1 ? ' QSO' : ' QSOs')];
  if (sum && sum.first) parts.push(fmtLogRange(sum.first, sum.last));
  if (sum && sum.days) parts.push(Number(sum.days).toLocaleString('en-US') + (sum.days === 1 ? ' day' : ' days') + ' on the air');
  return parts.join(' · ');
}
// The card's line for one call: "20m FT8 ×3 · 40m FT4 ×1 · first Nov 11, 2026, last Nov 25, 2026", and
// "· and 2 more" when the summary named only some of the bands and modes; "· worked today" when the last was
// `today` ('YYYYMMDD', UTC), which says why a decode of it may read Dupe.
function callSummaryText(sum, today) {
  if (!sum || !sum.pairs) return '';
  var parts = sum.pairs.map(function (p) {
    return String(p.band || '').toLowerCase() + ' ' + (p.mode || '') + ' ×' + p.n;
  });
  if (sum.pairs_total > sum.pairs.length) parts.push('and ' + (sum.pairs_total - sum.pairs.length) + ' more');
  if (sum.first) parts.push(sum.first === sum.last ? fmtLogDate(sum.first) : 'first ' + fmtLogDate(sum.first) + ', last ' + fmtLogDate(sum.last));
  if (today && sum.last === today) parts.push('worked today');
  return parts.join(' · ');
}
// One QSO of the card's list: "2026-11-25 21:54 · 20m FT8 · 14.074 MHz · -08/-12".
function callQsoText(q) {
  var d = /^(\d{4})(\d{2})(\d{2})$/.exec(String(q.date || ''));
  var head = [String(q.band || '').toLowerCase(), q.mode].filter(function (x) { return x; }).join(' ');
  var when = [d ? d[1] + '-' + d[2] + '-' + d[3] : '', q.time || ''].filter(function (x) { return x; }).join(' ');
  return [when, head, q.freq ? q.freq + ' MHz' : '', fmtRst(q.rst_sent) + '/' + fmtRst(q.rst_rcvd)]
    .filter(function (x) { return x; }).join(' \u00b7 ');
}
// A page of one call's QSOs from the station, newest first, from after `before` ('' for the newest), with the
// summary of all of them. Given up after 10 s, as the app's other log reads are (logFetchJson(), log_ui.js).
var CALL_QSO_PAGE = 10;
async function fetchCallQsos(call, before) {
  var ac = new AbortController();
  var timer = setTimeout(function () { ac.abort(); }, 10000);
  try {
    var r = await fetch('/api/log/entries?take=' + CALL_QSO_PAGE + '&call=' + encodeURIComponent(call) +
                        (before ? '&before=' + before : ''), { cache: 'no-store', signal: ac.signal });
    var j = await r.json();
    if (!j.ok) throw new Error(j.why || 'entries failed');
    return j;
  } finally {
    clearTimeout(timer);
  }
}
// A list that reads on as it is scrolled (webapp.md, the callsign card; maintainer, 2026-12-27: "instead of a
// 'show more' button, I would prefer an 'infinite' scroll paradigm"): a quiet line at the end of `list` while
// there is more, and the next page is asked for when that line scrolls into sight, whichever box does the
// scrolling (the list's own on a phone, the heard column on a wide screen). It is a button, so a keyboard or a
// tap reads on too, and it is what says so when a page does not come. load: reads the next page, or null at
// the list's end. One page is asked for at a time.
function moreLine(list, id, load) {
  var old = document.getElementById(id);
  if (old) { if (old._seen) old._seen.disconnect(); old.remove(); }
  if (!load) return;
  var line = document.createElement('button');
  line.type = 'button';
  line.id = id;
  line.className = 'ci-moreline';
  line.textContent = 'Loading more\u2026';
  var asked = false;
  var go = function () {
    if (asked) return;
    asked = true;
    line.textContent = 'Loading more\u2026';
    line._retry = function () { asked = false; };
    load();
  };
  line.onclick = go;
  list.appendChild(line);
  if (typeof IntersectionObserver === 'function') {
    line._seen = new IntersectionObserver(function (es) {
      if (es.some(function (e) { return e.isIntersecting; })) go();
    });
    line._seen.observe(line);
  }
}
// The page asked for did not come: the line says so, and a tap asks again, or scrolling it out of sight and back.
function moreLineFailed(id) {
  var line = document.getElementById(id);
  if (!line) return;
  line.textContent = 'No reply from the station. Tap to try again';
  if (line._retry) line._retry();
}
function callQsoCursor(q) {
  return (q.date || '0') + '.' + (String(q.time || '').replace(/\D/g, '').slice(0, 4) || '0') + '.' + q.id;
}
// Fills the card's QSO section for `call` once the station answers: the summary, then a page of QSOs, and
// the next as the list is scrolled to its end (moreLine()). Touches the card only while it is still open on the same call.
function fillCallQsos(call) {
  var shown = 0, cursor = '';
  function stillOpen() {
    var modal = document.getElementById('callInfoModal');
    return !modal.hidden && document.getElementById('callInfoCallName').textContent === call &&
      document.getElementById('ciQsos');
  }
  function more() {
    return fetchCallQsos(call, cursor).then(function (j) {
      if (!stillOpen()) return;
      var section = document.getElementById('ciQsos');
      var rows = j.entries || [];
      var total = j.total || 0;
      if (!shown) {
        section.innerHTML = '<div class=ci-label>QSOs in log (' + total + ')</div>' +
          (total ? '<div class=ci-heard id=ciQsoSum>' + esc(callSummaryText(j.summary, new Date().toISOString().slice(0, 10).replace(/-/g, ''))) + '</div><div id=ciQsoRows></div>'
                 : 'No QSOs with this callsign in the log');
      }
      var list = document.getElementById('ciQsoRows');
      if (!list) return;
      rows.forEach(function (q) {
        var el = document.createElement('div');
        el.className = 'ci-heard';
        el.textContent = callQsoText(q);
        list.appendChild(el);
      });
      shown += rows.length;
      if (rows.length) cursor = callQsoCursor(rows[rows.length - 1]);
      moreLine(list, 'ciQsoMore', rows.length && shown < total ? more : null);
    }, function () {
      if (stillOpen() && shown) moreLineFailed('ciQsoMore');
      if (!stillOpen() || shown) return;
      document.getElementById('ciQsos').innerHTML = '<div class=ci-label>QSOs in log</div>' +
        '<span style="color:GrayText">No reply from the station</span>';
    });
  }
  return more();
}

// ---- What the station heard of a call (docs/architecture/webapp.md, the callsign card): the main board's heard ring, GET /api/heard ----
// Its rows are /api/events' decodes (`s` the ring's seq, the page's cursor); its groups each band and mode with
// the median SNR of each UTC hour, oldest first, null for an hour with nothing heard.
function heardModeName(sl) { return sl === 75 ? 'FT4' : 'FT8'; }
function fmtUtcHm(secs) {
  var d = new Date(secs * 1000);
  return String(d.getUTCHours()).padStart(2, '0') + ':' + String(d.getUTCMinutes()).padStart(2, '0') + 'z';
}
var MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
function fmtUtcDayHm(secs) {
  var d = new Date(secs * 1000);
  return MONTHS[d.getUTCMonth()] + ' ' + d.getUTCDate() + ' ' + fmtUtcHm(secs);
}
function fmtDb(n) { return (n > 0 ? '+' : '') + n + ' dB'; }
// When a span ran: "14:02–16:41z" in one UTC day, each end with its date across midnight, the time alone for one.
function heardSpanText(first, last) {
  if (!first) return '';
  if (fmtUtcDayHm(first) === fmtUtcDayHm(last)) return fmtUtcHm(first);
  if (Math.floor(first / 86400) !== Math.floor(last / 86400)) return fmtUtcDayHm(first) + ' – ' + fmtUtcDayHm(last);
  return fmtUtcHm(first).slice(0, 5) + '–' + fmtUtcHm(last);
}
// One band and mode: "20m FT8 ×40 · 14:02–16:41z · -7 dB now, median -12, best -3".
function heardGroupText(g) {
  if (!g) return '';
  var head = [g.band, heardModeName(g.sl)].filter(function (x) { return x; }).join(' ') + ' ×' + g.n;
  var parts = [head];
  var span = heardSpanText(g.first, g.last);
  if (span) parts.push(span);
  parts.push(fmtDb(g.now) + ' now, median ' + fmtDb(g.median).replace(' dB', '') + ', best ' + fmtDb(g.best).replace(' dB', ''));
  return parts.join(' · ');
}
// One decode: "16:41:15z · 20m FT8 · -7 dB · 1500 Hz · CQ K1ABC FN42", the time its slot started.
// One decode, in the parts its row shows on one line: its age · SNR · message, its band and mode in the header
// above it, its UTC time and offset in the tooltip only (maintainer, 2026-11-28: a row wrapped to two lines on a
// phone; without the offset a long message fits whole; an age reads at a glance where a clock time needs sums).
// The age counts from the slot's end, as Operate's slot headers do.
function heardRowAge(endMs, nowMs) {
  return endMs ? fmtDuration(((nowMs || Date.now()) - endMs) / 1000) : '';
}
function heardRowParts(r) {
  var start = r.si ? r.si * (r.sl || 150) / 10 : 0;
  var when = '';
  if (start) {
    var d = new Date(start * 1000);
    when = String(d.getUTCHours()).padStart(2, '0') + ':' + String(d.getUTCMinutes()).padStart(2, '0') + ':' +
      String(d.getUTCSeconds()).padStart(2, '0') + 'z';
  }
  var band = r.fq ? khzToBandName(r.fq / 1000) : '';
  return { when: when, endMs: start ? (start + (r.sl || 150) / 10) * 1000 : 0,
           band: [band, heardModeName(r.sl)].filter(function (x) { return x; }).join(' '),
           snr: (r.snr > 0 ? '+' : '') + r.snr, hz: r.hz ? String(r.hz) : '', msg: r.x };
}
// The whole of one decode as text, for its row's tooltip: "16:41:15z · 20m FT8 · -7 dB · 1500 Hz · CQ K1ABC FN42".
function heardRowText(r) {
  var p = heardRowParts(r);
  return [p.when, p.band, p.snr + ' dB', p.hz ? p.hz + ' Hz' : '', p.msg].filter(function (x) { return x; }).join(' \u00b7 ');
}
// The section's label: "Heard (46) · since 14:02z", since being where the ring's history starts (a restart, or
// its oldest decode once it has wrapped), dated when not today (UTC).
function heardLabelText(j, nowMs) {
  var label = 'Heard (' + (j.total || 0) + ')';
  if (!j.since) return label;
  var today = Math.floor((nowMs || Date.now()) / 86400000) === Math.floor(j.since / 86400);
  return label + ' · since ' + (today ? fmtUtcHm(j.since) : fmtUtcDayHm(j.since));
}
// The hourly medians as a small line, oldest left, broken where an hour had nothing; an hour alone between gaps
// is a dot. The values are written out for a screen reader. '' with fewer than two hours heard: one point is no
// trend.
var HEARD_SPARK_W = 120, HEARD_SPARK_H = 20;
function heardSparkSvg(hourly) {
  var vals = (hourly || []).filter(function (v) { return v !== null && v !== undefined; });
  if (vals.length < 2) return '';
  var lo = Math.min.apply(null, vals), hi = Math.max.apply(null, vals);
  if (hi - lo < 6) { var mid = (hi + lo) / 2; lo = mid - 3; hi = mid + 3; }  // a flat line is drawn flat, not as noise
  var n = hourly.length, step = n > 1 ? (HEARD_SPARK_W - 4) / (n - 1) : 0;
  function x(i) { return (2 + i * step).toFixed(1); }
  function y(v) { return (2 + (hi - v) / (hi - lo) * (HEARD_SPARK_H - 4)).toFixed(1); }
  var paths = [], dots = [], run = [];
  function flush() {
    if (run.length === 1) dots.push('<circle cx="' + run[0][0] + '" cy="' + run[0][1] + '" r="1.6"/>');
    else if (run.length > 1) paths.push('<path d="M' + run.map(function (p) { return p.join(' '); }).join(' L') + '"/>');
    run = [];
  }
  hourly.forEach(function (v, i) {
    if (v === null || v === undefined) flush(); else run.push([x(i), y(v)]);
  });
  flush();
  var said = hourly.map(function (v) { return v === null || v === undefined ? 'none' : String(v); }).join(', ');
  return '<svg class=ci-spark width="' + HEARD_SPARK_W + '" height="' + HEARD_SPARK_H + '" viewBox="0 0 ' +
    HEARD_SPARK_W + ' ' + HEARD_SPARK_H + '" role=img aria-label="Hourly median SNR, oldest first: ' + esc(said) + ' dB">' +
    // A faint rule the width of the series, so an hour with nothing reads as a gap in it.
    '<line x1="2" y1="' + (HEARD_SPARK_H - 0.5) + '" x2="' + (HEARD_SPARK_W - 2) + '" y2="' + (HEARD_SPARK_H - 0.5) +
    '" stroke=GrayText stroke-opacity=.35 stroke-width=1 />' +
    '<g fill=none stroke=currentColor stroke-width=1.5 stroke-linejoin=round stroke-linecap=round>' + paths.join('') +
    '</g><g fill=currentColor stroke=none>' + dots.join('') + '</g></svg>';
}
// ---- Calling a station from its card (docs/architecture/webapp.md, the callsign card: Call) ----
// A heard row's id (`s`) is a decode the main board can still answer (decode.md, The heard ring), so the card
// calls a station by naming one of its rows to POST /api/queue/reply, as a tap on a decode row does. Which row:
// the newest, unless it is a message to us from an exchange that is over. The main board answers a message to us
// as the next step of that exchange, so a report or an RR73 from an hour ago would be answered as if just sent;
// such a row is passed over for the newest that is not one. A call to us with a locator is answered with a
// report at any age, which is what answering it means.
var CALL_FRESH_SLOTS = 2;  // as a decode row's reply window (op_decodes.js, slotReplyOpen())
function heardRowToMe(r, mycall) {
  var t = String((r && r.x) || '').trim().toUpperCase().split(/\s+/);
  var first = (t[0] || '').replace(/^<|>$/g, '');
  if (!mycall || first !== String(mycall).toUpperCase()) return 'no';
  var last = t.length > 2 ? t[t.length - 1] : '';
  return (!last || (/^[A-R]{2}[0-9]{2}$/.test(last) && last !== 'RR73')) ? 'call' : 'exchange';
}
function heardCallPick(rows, mycall, nowMs) {
  for (var i = 0; i < (rows || []).length; i++) {
    var r = rows[i], to = heardRowToMe(r, mycall);
    if (to !== 'exchange') return r;
    var p = heardRowParts(r), lenMs = (r.sl || 150) * 100;
    if (p.endMs && nowMs - p.endMs < CALL_FRESH_SLOTS * lenMs) return r;
  }
  return null;
}
// The Call row, from the first page of what the station heard: a button, and where and how long ago the station
// was heard, or why it cannot be called now. Hidden with no row to call from. `cs` is the page's (page.js,
// showCallInfo()): mycall, refusal(row) -> why not, or '', and send(row, call) -> a promise of why not, or ''.
function fillCallRow(call, rows, cs) {
  var row = document.getElementById('ciCall');
  if (!row || !cs) return;
  var pick = heardCallPick(rows, cs.mycall, Date.now());
  if (!pick) { row.hidden = true; return; }
  var p = heardRowParts(pick), why = cs.refusal(pick);
  row.innerHTML = '<button type=button id=ciCallBtn class=ci-call' + (why ? ' disabled' : '') + '>Call</button>' +
    '<span id=ciCallNote>' + (why ? esc(why)
      : esc(p.band) + ' \u00b7 heard <span class=hage data-ts="' + p.endMs + '">' + esc(heardRowAge(p.endMs)) + '</span> ago') +
    '</span>';
  row.hidden = false;
  var btn = document.getElementById('ciCallBtn'), note = document.getElementById('ciCallNote');
  btn.onclick = function () {
    btn.disabled = true;
    note.className = '';
    note.textContent = 'Calling\u2026';
    // The newest now, not the newest when the card opened.
    fetchCallHeard(call, 0).then(function (j) {
      var now = heardCallPick(j.decodes || [], cs.mycall, Date.now()) || pick;
      return cs.refusal(now) || cs.send(now, call);
    }, function () { return 'No reply from the station'; }).then(function (whyNot) {
      var modal = document.getElementById('callInfoModal');
      if (modal.hidden || document.getElementById('callInfoCallName').textContent !== call) return;
      if (!whyNot) { hide(); return; }
      note.className = 'ci-callfail';
      note.textContent = whyNot;
      btn.disabled = false;
    });
  };
}
var CALL_HEARD_PAGE = 10;
async function fetchCallHeard(call, before) {
  var ac = new AbortController();
  var timer = setTimeout(function () { ac.abort(); }, 10000);
  try {
    var r = await fetch('/api/heard?take=' + CALL_HEARD_PAGE + '&call=' + encodeURIComponent(call) +
                        (before ? '&before=' + before : ''), { cache: 'no-store', signal: ac.signal });
    var j = await r.json();
    if (!j.ok) throw new Error(j.why || 'heard failed');
    return j;
  } finally {
    clearTimeout(timer);
  }
}
// Fills the card's heard section for `call` once the station answers: the label, a line and a trend per band and
// mode, then a page of decodes, and the next as the list is scrolled to its end (moreLine()). Touches the card only while it is still open
// on the same call. `onGrid(grid)` is called once, with the first locator the rows show the call sending: the
// station heard it though this browser may not have (asleep, or opened since), so the card must not say no grid
// was seen above a list that shows one.
function fillCallHeard(call, onGrid, onFirstRows) {
  var shown = 0, cursor = 0, lastBand = null;
  function stillOpen() {
    var modal = document.getElementById('callInfoModal');
    return !modal.hidden && document.getElementById('callInfoCallName').textContent === call &&
      document.getElementById('ciHeard');
  }
  function more() {
    return fetchCallHeard(call, cursor).then(function (j) {
      if (!stillOpen()) return;
      var section = document.getElementById('ciHeard');
      var rows = j.decodes || [];
      var total = j.total || 0;
      if (!shown && onFirstRows) onFirstRows(rows);
      if (!shown) {
        var groups = (j.groups || []).map(function (g) {
          return '<div class=ci-heard>' + esc(heardGroupText(g)) + '</div>' + heardSparkSvg(g.hourly);
        }).join('');
        section.innerHTML = '<div class=ci-label>' + esc(heardLabelText(j)) + '</div>' +
          (total ? groups + '<div id=ciHeardRows></div>'
                 : 'No decodes from this callsign' + (j.since ? ' since ' + esc(fmtUtcHm(j.since)) : ''));
      }
      var list = document.getElementById('ciHeardRows');
      if (!list) return;
      rows.forEach(function (r) {
        var p = heardRowParts(r);
        // The band and mode head the rows below them, wherever they change (as QSOs heads each day).
        if (p.band !== lastBand) {
          var h = document.createElement('div');
          h.className = 'ci-hband';
          h.textContent = p.band;
          list.appendChild(h);
          lastBand = p.band;
        }
        var el = document.createElement('div');
        el.className = 'ci-hrow';
        el.title = heardRowText(r);
        [heardRowAge(p.endMs), p.snr, p.msg].forEach(function (t, k) {
          var c = document.createElement('span');
          c.textContent = t;
          if (k === 0 && p.endMs) { c.className = 'hage'; c.setAttribute('data-ts', String(p.endMs)); }
          el.appendChild(c);
        });
        list.appendChild(el);
      });
      shown += rows.length;
      if (rows.length) cursor = rows[rows.length - 1].s;
      var sent = onGrid ? heardGrid(call, rows) : '';
      if (sent) { learnGrid(call, sent); onGrid(sent); onGrid = null; }
      moreLine(list, 'ciHeardMore', rows.length && (j.more || j.cut) && shown < total ? more : null);
    }, function () {
      if (stillOpen() && shown) moreLineFailed('ciHeardMore');
      if (!stillOpen() || shown) return;
      document.getElementById('ciHeard').innerHTML = '<div class=ci-label>Heard</div>' +
        '<span style="color:GrayText">No reply from the station</span>';
    });
  }
  return more();
}

// Same {grid, ts} shape app.html's learnCallsignGrid() writes -- read
// directly from the shared localStorage key rather than depending on the
// host page to hand it over, since this is exactly the kind of "same
// everywhere" data this file exists to own.
// The cache parsed once for as long as its stored text is the same: Operate asks once or twice a decode row, and
// parsing it each time was a tenth of a redraw. Read from storage every call, so a write from another tab counts.
var gridCacheRaw = null, gridCacheParsed = null;
function cachedGrid(call) {
  try {
    var raw = localStorage.getItem('microft8_callsign_grids_v1');
    if (raw !== gridCacheRaw) { gridCacheParsed = raw ? JSON.parse(raw) : null; gridCacheRaw = raw; }
    var cache = gridCacheParsed;
    var entry = cache && cache[call];
    if (!entry) return '';
    return typeof entry === 'string' ? entry : (entry.grid || '');
  } catch (e) { return ''; }
}
// Write side of the cache above (operator-requested 2026-09-22: "save the
// callsign to grid square mapping as long as possible" -- every reliable
// call+grid pairing anywhere in the app should land here, not just decodes).
// Same last-write-wins policy app.html's own learnCallsignGrid() already
// established for decodes: ts means "last seen with this grid," not "first
// learned," so a later sighting always re-stamps rather than being compared
// against what's already cached. Validates the grid itself (cheap, already
// have gridToLatLon here) so a caller can pass anything without checking
// first; a bad or empty grid is silently a no-op.
function learnGrid(call, grid) {
  if (!call || !grid || !gridToLatLon(grid)) return;
  try {
    var raw = localStorage.getItem('microft8_callsign_grids_v1');
    var cache = raw ? (JSON.parse(raw) || {}) : {};
    cache[call] = { grid: grid.toUpperCase(), ts: Date.now() };
    localStorage.setItem('microft8_callsign_grids_v1', JSON.stringify(cache));
  } catch (e) { /* localStorage unavailable -- cache just stays cold */ }
}

// Many pairs in one write: the decode history is hundreds of rows at a wake, and a write each would parse and
// store the whole cache that many times. `pairs` is oldest first, so the newest sighting of a call wins.
function learnGrids(pairs) {
  var good = (pairs || []).filter(function (p) { return p && p[0] && p[1] && gridToLatLon(p[1]); });
  if (!good.length) return;
  try {
    var raw = localStorage.getItem('microft8_callsign_grids_v1');
    var cache = raw ? (JSON.parse(raw) || {}) : {};
    var now = Date.now();
    good.forEach(function (p) { cache[p[0]] = { grid: p[1].toUpperCase(), ts: now }; });
    localStorage.setItem('microft8_callsign_grids_v1', JSON.stringify(cache));
  } catch (e) { /* localStorage unavailable -- cache just stays cold */ }
}
// ---- When and where each call was last heard (docs/architecture/webapp.md, Map: the Decodes layer) ----
// The grid cache above says where a station is, and its ts is when that pairing was last learned: a station
// sending reports is heard and teaches nothing, and a wake's history is all learned at once. The map's Decodes
// layer is what was heard lately, by band, so it wants the decode's own time and dial: {call: [endMs, khz]},
// the newest decode of each call, from the live decodes and the heard ring's rows alike (op_cues.js,
// noteHeardRows()). Kept in localStorage as the grid cache is, written at most every few seconds, and held to
// the newest HEARD_LAST_MAX calls.
var HEARD_LAST_KEY = 'microft8_heard_last_v1', HEARD_LAST_MAX = 4000, HEARD_LAST_SAVE_MS = 5000;
var heardLastMap = null, heardLastTimer = null;
function heardLast() {
  if (!heardLastMap) {
    try { heardLastMap = JSON.parse(localStorage.getItem(HEARD_LAST_KEY)) || {}; } catch (e) { heardLastMap = {}; }
  }
  return heardLastMap;
}
function heardLastPruned(map, max) {
  var calls = Object.keys(map);
  if (calls.length <= max) return map;
  calls.sort(function (a, b) { return map[b][0] - map[a][0]; });
  var kept = {};
  calls.slice(0, max).forEach(function (k) { kept[k] = map[k]; });
  return kept;
}
// rows: [{call, ts, khz}]. True when any was newer than what was held.
function noteHeard(rows) {
  var map = heardLast(), changed = false;
  (rows || []).forEach(function (r) {
    if (!r || !r.call || !(r.ts > 0)) return;
    var cur = map[r.call];
    if (cur && cur[0] >= r.ts) return;
    map[r.call] = [r.ts, r.khz || 0];
    changed = true;
  });
  if (changed && !heardLastTimer && typeof setTimeout === 'function') {
    heardLastTimer = setTimeout(heardLastSave, HEARD_LAST_SAVE_MS);
  }
  return changed;
}
function heardLastSave() {
  if (!heardLastTimer) return;
  clearTimeout(heardLastTimer);
  heardLastTimer = null;
  heardLastMap = heardLastPruned(heardLastMap, HEARD_LAST_MAX);
  try { localStorage.setItem(HEARD_LAST_KEY, JSON.stringify(heardLastMap)); } catch (e) { /* held for this load */ }
}
// What is waiting to be written goes out as the page is hidden or left, or a reload within the delay loses it.
if (typeof window.addEventListener === 'function') window.addEventListener('pagehide', heardLastSave);
// The locator `call` sent in a message: its last word, when the word before it is the call ("CQ K1ABC FN42",
// "CQ POTA K1ABC FN42", "W9XYZ K1ABC FN42"). '' for a report, RR73, or a message another station sent.
function gridSentBy(call, text) {
  var t = String(text || '').trim().toUpperCase().split(/\s+/).map(function (w) { return w.replace(/^<|>$/g, ''); });
  if (t.length < 2) return '';
  var last = t[t.length - 1];
  if (last === 'RR73' || !/^[A-R]{2}[0-9]{2}$/.test(last)) return '';
  return t[t.length - 2] === String(call || '').toUpperCase() ? last : '';
}
// The newest locator `call` sent among heard rows (newest first), '' for none.
function heardGrid(call, rows) {
  for (var i = 0; i < (rows || []).length; i++) {
    var g = gridSentBy(call, rows[i].x);
    if (g) return g;
  }
  return '';
}

// ---- CQ POTA / CQ SOTA heard here (operator-requested 2026-11-09) ----
// A station calling CQ POTA or CQ SOTA is activating, whether or not anyone has spotted it, so every decode
// is offered here (app.html's decode intake) and the card says so beside the internet spots. Kept for the UTC
// day in this browser only, newest sighting per call, capped; a CQ decoded while no page listened is not seen.
var CQ_HEARD_KEY = 'microft8_cq_heard_v1';
var CQ_HEARD_MAX = 500;
function utcDayOf(ms) {
  var d = new Date(ms);
  return d.getUTCFullYear() * 10000 + (d.getUTCMonth() + 1) * 100 + d.getUTCDate();
}
// {program, call} for "CQ POTA K1ABC FN42" or "CQ SOTA K1ABC/P", else null.
function parseActivatorCq(text) {
  var t = String(text || '').trim().toUpperCase().split(/\s+/);
  if (t.length < 3 || t[0] !== 'CQ' || (t[1] !== 'POTA' && t[1] !== 'SOTA')) return null;
  var call = t[2].replace(/^<|>$/g, '');
  if (!/^[A-Z0-9/]*[0-9][A-Z0-9/]*$/.test(call) || !/[A-Z]/.test(call)) return null;
  return { program: t[1], call: call };
}
function readCqHeard(now) {
  try {
    var c = JSON.parse(localStorage.getItem(CQ_HEARD_KEY) || 'null');
    if (c && c.day === utcDayOf(now) && c.calls) return c;
  } catch (e) { /* unavailable or unreadable: start the day empty */ }
  return { day: utcDayOf(now), calls: {} };
}
// text: a decode's message; dialKhz: its dial (fq); mode: 'FT8' or 'FT4'; ms: when it was heard.
function learnCq(text, dialKhz, mode, ms) {
  var cq = parseActivatorCq(text);
  if (!cq) return;
  var now = ms || Date.now();
  var c = readCqHeard(now);
  c.calls[cq.call] = { program: cq.program, band: dialKhz ? khzToBandName(dialKhz) : '', mode: mode || '', ts: now };
  var calls = Object.keys(c.calls);
  if (calls.length > CQ_HEARD_MAX) {
    calls.sort(function (a, b) { return c.calls[a].ts - c.calls[b].ts; });
    calls.slice(0, calls.length - CQ_HEARD_MAX).forEach(function (k) { delete c.calls[k]; });
  }
  try { localStorage.setItem(CQ_HEARD_KEY, JSON.stringify(c)); } catch (e) { /* stays in this page only */ }
}
// The day's latest CQ POTA/SOTA heard from call, or null.
function heardCqFor(call, now) {
  return readCqHeard(now || Date.now()).calls[String(call || '').toUpperCase()] || null;
}
function heardCqHtml(h) {
  if (!h) return '';
  return '<div class=ci-heard>Called CQ ' + esc(h.program) + ' here · ' +
    esc([h.band, h.mode].filter(Boolean).join(' ')) + ' · <span class=ago data-ts="' + h.ts + '">' +
    esc(fmtAgo(h.ts)) + '</span></div>';
}

// ---- live POTA/SOTA spot awareness (operator-requested 2026-09-22) ----
// On-demand, not a background poll: fetched the first time a card actually
// needs it, cached for a short window (SPOT_CACHE_MS) so browsing several
// decode rows in a row doesn't refetch on every tap, but never so long
// that a stale "still active" reading would mislead. Filtered to FT8 --
// this app only operates FT8/FT4, so a CW/SSB/FM activation isn't
// actionable here the way an FT8 one is, same reasoning the map's own
// Spots layer already applies.
var POTA_ACTIVATOR_URL = 'https://api.pota.app/spot/activator';
var SOTA_SPOTS_URL = 'https://api-db2.sota.org.uk/api/spots/50/all/all';
var SPOT_CACHE_MS = 60000;
var spotCache = null; // [{call, program, ref, name, band, ts, points}]
var spotCacheAt = 0;
var spotFetchPromise = null;
var BAND_EDGES_KHZ = [
  { name: '160m', lo: 1800, hi: 2000 }, { name: '80m', lo: 3500, hi: 4000 },
  { name: '60m', lo: 5250, hi: 5450 }, { name: '40m', lo: 7000, hi: 7300 },
  { name: '30m', lo: 10100, hi: 10150 }, { name: '20m', lo: 14000, hi: 14350 },
  { name: '17m', lo: 18068, hi: 18168 }, { name: '15m', lo: 21000, hi: 21450 },
  { name: '12m', lo: 24890, hi: 24990 }, { name: '10m', lo: 28000, hi: 29700 },
  { name: '6m', lo: 50000, hi: 54000 }, { name: '2m', lo: 144000, hi: 148000 }
];
function khzToBandName(khz) {
  for (var i = 0; i < BAND_EDGES_KHZ.length; i++) {
    var e = BAND_EDGES_KHZ[i];
    if (khz >= e.lo && khz <= e.hi) return e.name;
  }
  return '';
}
// The cached activator spot for call, or null; never fetches (loadActiveSpots() does), so a decode
// row can ask while it draws.
function activeSpotFor(call) {
  if (!spotCache) return null;
  call = String(call).toUpperCase();
  for (var i = 0; i < spotCache.length; i++) if (spotCache[i].call === call) return spotCache[i];
  return null;
}
async function loadActiveSpots() {
  if (spotCache && Date.now() - spotCacheAt < SPOT_CACHE_MS) return spotCache;
  if (spotFetchPromise) return spotFetchPromise;
  spotFetchPromise = (async function () {
    var rows = [];
    try {
      var pr = await fetch(POTA_ACTIVATOR_URL, { cache: 'no-store' });
      var pj = await pr.json();
      pj.forEach(function (s) {
        if (!s.mode || s.mode.toUpperCase() !== 'FT8') return;
        rows.push({ call: (s.activator || '').toUpperCase(), program: 'POTA', ref: s.reference,
                    name: s.parkName || s.name, band: khzToBandName(parseFloat(s.frequency)), ts: s.spotTime });
      });
    } catch (e) { /* POTA down this tick -- SOTA half may still be good */ }
    try {
      var sr = await fetch(SOTA_SPOTS_URL, { cache: 'no-store' });
      var sj = await sr.json();
      sj.forEach(function (s) {
        if (!s.summitCode || s.summitCode === 'DEPRECATED') return;
        if (!s.mode || s.mode.toUpperCase() !== 'FT8') return;
        rows.push({ call: (s.activatorCallsign || '').toUpperCase(), program: 'SOTA', ref: s.summitCode,
                    name: s.summitName, band: khzToBandName(s.frequency * 1000), ts: s.timeStamp, points: s.points });
      });
    } catch (e) { /* SOTA down this tick -- POTA half may still be good */ }
    spotCache = rows;
    spotCacheAt = Date.now();
    spotFetchPromise = null;
    return rows;
  })();
  return spotFetchPromise;
}
// QRZ's /db/ page is keyed by the home call. A portable call ("K1ABC/2", "K1ABC/P") or a foreign-prefixed
// one ("PJ4/K1ABC") escapes to %2F and lands nowhere, so link the longest segment: the suffix or the
// prefix is always the shorter part.
function qrzUrl(call) {
  var parts = String(call).replace(/[<>]/g, '').toUpperCase().split('/').filter(Boolean);
  var base = parts.reduce(function (a, b) { return b.length > a.length ? b : a; }, parts[0] || '');
  return 'https://www.qrz.com/db/' + encodeURIComponent(base);
}
function officialLink(program, ref) {
  if (program === 'POTA') return 'https://pota.app/#/park/' + encodeURIComponent(ref);
  // A SOTA summit code is itself two path segments ("W7O/CC-001" ==
  // association/summit) -- encodeURIComponent on the whole string escapes
  // that meaningful "/" to %2F, which SOTA's own router doesn't decode
  // back (found live 2026-09-22: %2F lands on the site's generic homepage,
  // not the summit page). Encode each segment on its own and rejoin with a
  // literal "/" instead.
  if (program === 'SOTA') return 'https://www.sotadata.org.uk/en/summit/' + ref.split('/').map(encodeURIComponent).join('/');
  return '';
}

// ---- grid square -> location text (operator-requested 2026-09-23) ----
// Static reference data (country/state borders, world cities), not spot
// data -- fetched once and cached for the life of the page, unlike the
// POTA/SOTA cache above which has to keep expiring. These are the same
// three files the map draws from (ne_110m_*.json), but this file
// fetches its own copy rather than depending on the map having loaded
// them first: the map's code loads only when its tab is opened, same "host supplies what only it can know, this file owns
// what's genuinely the same everywhere" reasoning the rest of this file
// already follows for POTA/SOTA.
var geoData = null;
var geoFetchPromise = null;
async function loadGeoData() {
  if (geoData) return geoData;
  if (geoFetchPromise) return geoFetchPromise;
  geoFetchPromise = (async function () {
    var files = await Promise.all(
      ['ne_110m_countries.json', 'ne_110m_us_states.json', 'ne_110m_places.json'].map(function (f) {
        return fetch(f).then(function (r) { return r.ok ? r.json() : null; }).catch(function () { return null; });
      })
    );
    geoData = { countries: files[0], states: files[1], places: files[2] };
    geoFetchPromise = null;
    return geoData;
  })();
  return geoFetchPromise;
}
// Standard even-odd ray-cast: XOR-ing every ring of a Polygon (exterior
// plus any holes) gives "inside exterior, outside every hole" for free,
// since a valid hole is wound inside its own exterior. A MultiPolygon
// (Hawaii, an island nation, Russia split at the antimeridian) is a match
// if any one of its pieces contains the point -- its pieces are separate
// landmasses, not holes of each other, so those are OR'd rather than XOR'd.
function pointInRing(lon, lat, ring) {
  var inside = false;
  for (var i = 0, j = ring.length - 1; i < ring.length; j = i++) {
    var xi = ring[i][0], yi = ring[i][1], xj = ring[j][0], yj = ring[j][1];
    if (((yi > lat) !== (yj > lat)) && (lon < (xj - xi) * (lat - yi) / (yj - yi) + xi)) inside = !inside;
  }
  return inside;
}
function pointInGeometry(lon, lat, geometry) {
  var polys = geometry.type === 'Polygon' ? [geometry.coordinates]
    : geometry.type === 'MultiPolygon' ? geometry.coordinates : [];
  return polys.some(function (poly) {
    var inside = false;
    poly.forEach(function (ring) { if (pointInRing(lon, lat, ring)) inside = !inside; });
    return inside;
  });
}
// A grid square can straddle a border -- resolving only its center point
// would silently pick a side and hide the other one. Sample a 3x3 grid of
// points across the square's real extent (corners, edge midpoints, center)
// instead, and rank every country/state that owns at least one sample by
// how many of the 9 it owns. "More likely first" = whichever owns more of
// the square's area, which this approximates cheaply without real
// polygon-clipping; ties keep whatever order Array#sort leaves them in.
function sampleBBox(bbox) {
  var pts = [];
  [0, 0.5, 1].forEach(function (fx) {
    [0, 0.5, 1].forEach(function (fy) {
      pts.push({ lon: bbox.lonMin + fx * (bbox.lonMax - bbox.lonMin), lat: bbox.latMin + fy * (bbox.latMax - bbox.latMin) });
    });
  });
  return pts;
}
function rankByPoints(features, points) {
  var counts = [];
  features.forEach(function (f) {
    var n = 0;
    points.forEach(function (p) { if (pointInGeometry(p.lon, p.lat, f.geometry)) n++; });
    if (n > 0) counts.push({ props: f.properties, n: n });
  });
  counts.sort(function (a, b) { return b.n - a.n; });
  return counts.slice(0, 2).map(function (c) { return c.props; });
}
var COUNTRY_DISPLAY_NAME = { 'United States of America': 'United States' };
function displayCountryName(name) { return COUNTRY_DISPLAY_NAME[name] || name; }
// Nearest-named-place rubric: Natural Earth's ~243 largest cities/capitals
// are single points, not areas, so no sampling is needed -- any of them
// that land inside the grid square's own extent qualify, ranked by `rank`
// (0 = most prominent, Natural Earth's own scalerank) and, among equal
// ranks, by distance to the square's center.
function placeInGrid(places, bbox, center) {
  var hits = places.filter(function (f) {
    var lon = f.geometry.coordinates[0], lat = f.geometry.coordinates[1];
    return lon >= bbox.lonMin && lon <= bbox.lonMax && lat >= bbox.latMin && lat <= bbox.latMax;
  });
  if (!hits.length) return null;
  hits.sort(function (a, b) {
    if (a.properties.rank !== b.properties.rank) return a.properties.rank - b.properties.rank;
    var pa = { lat: a.geometry.coordinates[1], lon: a.geometry.coordinates[0] };
    var pb = { lat: b.geometry.coordinates[1], lon: b.geometry.coordinates[0] };
    return greatCircle(center, pa).km - greatCircle(center, pb).km;
  });
  return hits[0].properties.name;
}
// The point-sampling/ranking above is all synchronous once geoData itself
// is in hand -- split out so both the modal's full-text row (locateGrid(),
// async: waits on the fetch) and the decode/QSO rows' compact badge
// (shortLocation(), sync: skips silently if the fetch hasn't landed yet
// rather than blocking a row render on it) can share one implementation
// instead of the ranking logic drifting between two copies.
// One answer per grid for as long as the page lives: geoData never changes once it is in hand, and Operate asks
// for every decode row on every redraw, which made the point tests below four fifths of a redraw's time.
var gridResolved = new Map();
function resolveGridSync(grid) {
  if (!geoData) return null;
  var key = String(grid).toUpperCase();
  if (gridResolved.has(key)) return gridResolved.get(key);
  var r = resolveGridNow(grid);
  gridResolved.set(key, r);
  return r;
}
function resolveGridNow(grid) {
  var bbox = gridToBBox(grid), center = gridToLatLon(grid);
  if (!bbox || !center) return null;
  var pts = sampleBBox(bbox);
  var countries = geoData.countries ? rankByPoints(geoData.countries.features, pts) : [];
  if (!countries.length) return { countries: [], states: [], place: null };
  var isUS = countries.some(function (c) { return c.name === 'United States of America'; });
  var states = (isUS && geoData.states) ? rankByPoints(geoData.states.features, pts) : [];
  var place = geoData.places ? placeInGrid(geoData.places.features, bbox, center) : null;
  return { countries: countries, states: states, place: place };
}
async function locateGrid(grid) {
  await loadGeoData();
  var r = resolveGridSync(grid);
  if (!r || !r.countries.length) return null;
  var parts = [];
  if (r.place) parts.push(r.place);
  if (r.states.length) parts.push(r.states.map(function (s) { return s.name; }).join('/'));
  parts.push(r.countries.map(function (c) { return displayCountryName(c.name); }).join('/'));
  return parts.join(' · ');
}
// Compact form for decode/QSO rows, where a full "Texas · United States"
// doesn't fit: 2-letter codes only (state postal abbreviation, country
// ISO 3166-1 alpha-2), no place name -- "TX·US", or "NM/AZ·US" for a
// straddling grid, or a bare "CA" (Canada) when there's no US state to
// pair it with. A bare 2-letter code is always a *country* in this
// scheme -- a US state code never appears without its "·US" suffix -- so
// "CA" alone can't be misread as California. Returns '' rather than
// blocking the caller when the geo data hasn't finished loading yet or
// the grid doesn't resolve to anything (open ocean); every call site
// already treats '' as "nothing to show this render", same as an unfilled
// distance/bearing badge, so the row just quietly gains the badge on its
// next redraw once the fetch lands.
// Natural Earth leaves iso_a2 as the placeholder '-99' for France, Norway,
// Kosovo, N. Cyprus and Somaliland, and as 'CN-TW' for Taiwan (ne_110m_countries.json).
// The badge named these by the placeholder ("-99" for JN07, in France), so
// they get their codes here and any other non-2-letter value shows nothing.
var COUNTRY_CODE_FIX = { 'France': 'FR', 'Norway': 'NO', 'Kosovo': 'XK', 'Taiwan': 'TW', 'N. Cyprus': 'CY', 'Somaliland': 'SO' };
function countryCode(c) {
  var code = COUNTRY_CODE_FIX[c.name] || c.iso_a2;
  return /^[A-Z]{2}$/.test(code || '') ? code : '';
}
function shortLocation(grid) {
  var r = resolveGridSync(grid);
  if (!r || !r.countries.length) return '';
  var countryCodes = r.countries.map(countryCode).filter(Boolean);
  var stateCodes = r.states.map(function (s) { return s.postal; }).filter(Boolean);
  if (stateCodes.length) return stateCodes.join('/') + (countryCodes.length ? '·' + countryCodes.join('/') : '');
  return countryCodes.join('/');
}

// ---- modal markup/styles, injected once ----
// #callInfoModal[hidden] is not redundant with the UA stylesheet's own
// [hidden]{display:none} -- #callInfoModal's own display:flex (an author
// rule) wins over it purely on origin precedence regardless of specificity,
// so the modal would stay visible despite hidden=true without this. Found
// live 2026-09-22 on a host page (the map, then a page of its own) that had no global
// [hidden]{display:none!important} override of its own (app.html does, so
// it never hit there) -- self-contained here rather than assuming every
// future host page defines one, same reasoning this whole file exists for.
var STYLE = '#callInfoModal{position:fixed;inset:0;z-index:20;display:flex;align-items:flex-end;justify-content:center}' +
  '#callInfoModal[hidden]{display:none}' +
  '#callInfoBackdrop{position:absolute;inset:0;background:rgba(0,0,0,.4)}' +
  '#callInfoCard{position:relative;width:100%;max-width:26rem;max-height:80vh;overflow-y:auto;background:Canvas;color:CanvasText;border-radius:.75rem .75rem 0 0;padding:1rem;box-shadow:0 -2px 16px rgba(0,0,0,.25);box-sizing:border-box}' +
  // The sheet's header stays at its top as the body scrolls: the grabber, a pill that says the sheet drags shut
  // (and closes it on a tap), over the row with the callsign. Neither scrolls the page under a finger.
  '#callInfoGrab{position:sticky;top:-1rem;z-index:2;display:block;width:calc(100% + 2rem);height:1.4rem;margin:-1rem -1rem -.4rem;padding:0;border:0;border-radius:0;background:Canvas;touch-action:none}' +
  '#callInfoGrab::before{content:"";display:block;width:2.25rem;height:.3rem;margin:.45rem auto 0;border-radius:999px;background:color-mix(in srgb, GrayText 55%, transparent)}' +
  '#callInfoHead{position:sticky;top:.4rem;z-index:2;display:flex;justify-content:space-between;align-items:center;margin:0 -1rem .4rem;padding:.4rem 1rem 0;background:Canvas;touch-action:none}' +
  '#callInfoCallName{font-family:ui-monospace,monospace;font-weight:700;font-size:1.2rem}' +
  '#callInfoClose{border:0;background:transparent;font-size:1.5rem;line-height:1;padding:.2rem .6rem;color:GrayText}' +
  '.ci-row{padding:.5rem 0;border-top:1px solid color-mix(in srgb, GrayText 20%, transparent);font-size:.85rem}' +
  // Call: a button a thumb finds, and beside it where the station was heard or why it cannot be called.
  '#ciCall{display:flex;align-items:center;gap:.7rem}#ciCall[hidden]{display:none}' +
  '.ci-call{font:inherit;font-weight:700;padding:.5rem 1.1rem;border-radius:.5rem;border:1px solid currentColor;background:transparent;color:inherit}' +
  '.ci-call:disabled{color:GrayText}.ci-callfail{color:#b3261e}' +
  '.ci-label{font-size:.7rem;color:GrayText;text-transform:uppercase;letter-spacing:.04em;margin-bottom:.15rem}' +
  '.ci-heard{font-family:ui-monospace,monospace;font-size:.75rem;padding:.15rem 0}' +
  // A heard decode on one line: its age and SNR in fixed columns, the message the rest, cut with … if long.
  '.ci-hrow{display:grid;grid-template-columns:6ch 2.2em minmax(0,1fr);column-gap:.45em;align-items:baseline;' +
    'font-family:ui-monospace,monospace;font-size:.75rem;padding:.1rem 0;white-space:nowrap}' +
  '.ci-hrow span:nth-child(1),.ci-hrow span:nth-child(2){text-align:right}' +
  '.ci-hrow span:last-child{overflow:hidden;text-overflow:ellipsis}' +
  '.ci-hband{font-size:.68rem;color:GrayText;padding:.35rem 0 .05rem}' +
  // The card's two lists each scroll in a box about ten rows tall, the last row cut short to say there is more,
  // and read on as they are scrolled (moreLine()); the rest of the card stays in reach under them.
  '#ciQsoRows,#ciHeardRows{max-height:11.5rem;overflow-y:auto}' +
  '.ci-moreline{display:block;width:100%;margin:0;padding:.35rem 0;border:0;background:transparent;color:GrayText;font:inherit;font-size:.72rem;text-align:left}' +
  '.ci-spark{display:block;color:var(--accent, #1d4ed8);margin:.05rem 0 .25rem}' +
  '.ci-link{display:inline-block;margin-top:.3rem;color:var(--accent, #1d4ed8);font-size:.8rem}' +
  // Same affordance app.html's own .callink already uses for a clickable
  // callsign (dotted underline, no color shift) -- a grid square link is
  // the same kind of "this plain-looking text is tappable" case, just a
  // real <a href> rather than a JS-driven modal open, so it gets its own
  // class instead of literally reusing .callink (app.html's click-handler
  // rebinding for that class expects a data-call attribute this isn't).
  '.gridlink{text-decoration:underline;text-decoration-style:dotted;cursor:pointer;color:inherit}' +
  '#callInfoQrz{display:block;text-align:center;margin-top:.8rem;padding:.6rem;background:ButtonFace;color:var(--accent, #1d4ed8);border:1px solid GrayText;border-radius:.4rem;text-decoration:none;font-weight:700}' +
  // A wide screen (docs/architecture/webapp.md, The callsign card): a dialog in the middle of the window, not a
  // sheet at its foot. With what the station heard (.ci-two), that list is a column of its own on the right,
  // as tall as the facts on the left and scrolling in itself, so a long list never pushes the facts off.
  '@media (min-width:60rem) and (min-height:32rem){' +
    '#callInfoModal{align-items:center}' +
    '#callInfoGrab{display:none}#callInfoHead{position:static;margin:0 0 .4rem;padding:0;touch-action:auto}' +
    '#callInfoCard{width:calc(100% - 4rem);max-width:30rem;max-height:88vh;border-radius:.75rem;padding:1.25rem 1.5rem;box-shadow:0 4px 28px rgba(0,0,0,.3)}' +
    '#callInfoCard.ci-two{max-width:60rem}' +
    '.ci-two #callInfoBody{position:relative;padding-right:calc(56% + 1.5rem);min-height:min(26rem,56vh)}' +
    '.ci-two #ciHeard{position:absolute;top:0;right:0;bottom:0;width:56%;box-sizing:border-box;overflow-y:auto;' +
      'border-top:0;border-left:1px solid color-mix(in srgb, GrayText 20%, transparent);padding:0 0 0 1.5rem}' +
    '.ci-two #callInfoBody>.ci-row:first-child,.ci-two #callInfoBody>#ciCall[hidden]+.ci-row{border-top:0;padding-top:0}' +
    '.ci-two #ciHeardRows{max-height:none;overflow:visible}' +
    '.ci-two #callInfoQrz{width:calc(44% - 1.5rem);box-sizing:border-box}' +
  '}';
var HTML = '<div id=callInfoModal hidden>' +
  '<div id=callInfoBackdrop></div>' +
  '<div id=callInfoCard>' +
    '<button id=callInfoGrab type=button aria-label="Close"></button>' +
    '<div id=callInfoHead><span id=callInfoCallName></span>' +
      '<button id=callInfoClose type=button aria-label=Close>&times;</button></div>' +
    '<div id=callInfoBody></div>' +
    '<a id=callInfoQrz href=# target=_blank rel="noopener">View on QRZ.com</a>' +
  '</div>' +
'</div>';
function inject() {
  var styleEl = document.createElement('style');
  styleEl.textContent = STYLE;
  document.head.appendChild(styleEl);
  var wrap = document.createElement('div');
  wrap.innerHTML = HTML;
  document.body.appendChild(wrap.firstChild);
  document.getElementById('callInfoClose').onclick = hide;
  document.getElementById('callInfoBackdrop').onclick = hide;
  document.getElementById('callInfoGrab').onclick = hide;
  injectDrag();
}
// The sheet closes by a drag down from its header (sheet_drag.js; webapp.md, Sheets close by a drag): the grabber
// and the row the callsign is on, kept at the sheet's top as its body scrolls. The card follows the finger and the
// backdrop clears with it; let go, it slides the rest of the way out or back. Only as a sheet: the wide screen's
// dialog has no grabber and is not dragged.
function injectDrag() {
  if (typeof SheetDrag === 'undefined') return;   // a page that does not load sheet_drag.js: no drag
  var card = document.getElementById('callInfoCard'), back = document.getElementById('callInfoBackdrop');
  var asSheet = function () { return getComputedStyle(document.getElementById('callInfoGrab')).display !== 'none'; };
  var settle = function (to, then) {
    var still = window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    card.style.transition = still ? 'none' : 'transform .18s ease-out';
    back.style.transition = still ? 'none' : 'opacity .18s ease-out';
    card.style.transform = to ? 'translateY(' + to + 'px)' : '';
    back.style.opacity = to ? '0' : '';
    setTimeout(function () {
      card.style.transition = back.style.transition = card.style.transform = back.style.opacity = '';
      if (then) then();
    }, still ? 0 : 190);
  };
  var opts = {
    height: function () { return card.offsetHeight; },
    enabled: asSheet,
    skip: function (t) { return !!t.closest('#callInfoClose'); },
    move: function (dy) {
      card.style.transition = back.style.transition = 'none';
      card.style.transform = 'translateY(' + dy + 'px)';
      back.style.opacity = String(Math.max(0, 1 - dy / card.offsetHeight));
    },
    end: function (close) { settle(close ? card.offsetHeight : 0, close ? hide : null); }
  };
  SheetDrag.attach(document.getElementById('callInfoGrab'), opts);
  SheetDrag.attach(document.getElementById('callInfoHead'), opts);
}
// Nothing to hide before inject() has put the card in: app.html's hash route opens the map while the page is still
// parsing (the return from the location page), and a throw there stopped the rest of its script.
function hide() { var m = document.getElementById('callInfoModal'); if (m) m.hidden = true; }

// ---- card assembly ----
// opts (all optional -- a section is simply omitted when the host page
// can't supply it):
//   myGrid            operator's own grid (string)
//   qsoLog            true: the section of this call's QSOs, read from the station's whole log (fillCallQsos())
//   heardLog          true: the section of what the station heard of this call (fillCallHeard())
//   callStation       {mycall, refusal(row), send(row, call)}: with heardLog, the Call row (fillCallRow())
//   heardUs(call)     -> [{band, snr, t, count, grid}]: PSKReporter reports of this station hearing us
//                        (PskrCore.heardBy(), docs/architecture/webapp.md, Who hears me); the section shows only
//                        when there are some
function gridRowHtml(grid, myGrid) {
  var distBearing = (grid && myGrid) ? (function () {
    var a = gridToLatLon(myGrid), b = gridToLatLon(grid);
    if (!a || !b) return '';
    var gc = greatCircle(a, b);
    return fmtKmBearing(gc.km, gc.bearing);
  })() : '';
  return '<div class=ci-label>Grid square</div>' +
    (grid
      ? gridLink(grid) + (distBearing ? ' · ' + esc(distBearing) : '') +
        ' <span style="color:GrayText;font-size:.75rem">(cached)</span>'
      : 'No grid heard from this station yet');
}
// The country row for `grid`, filled when the lookup answers and the card is still open on `call`.
function fillCountry(call, grid) {
  locateGrid(grid).then(function (text) {
    var modal = document.getElementById('callInfoModal');
    var nameEl = document.getElementById('callInfoCallName');
    var section = document.getElementById('ciCountry');
    if (!section || modal.hidden || nameEl.textContent !== call) return;
    section.innerHTML = '<div class=ci-label>Country / DXCC</div>' +
      (text ? esc(text) : 'No country match for this grid square -- check QRZ below.');
  });
}
async function show(call, opts) {
  if (!call) return;
  call = call.toUpperCase();
  opts = opts || {};

  var heardUs = typeof opts.heardUs === 'function' ? (opts.heardUs(call) || []) : [];
  var grid = cachedGrid(call);
  // A station that reported hearing us sent its own locator with the report: a reliable pairing for the cache.
  if (!grid) {
    var reported = heardUs.filter(function (h) { return h.grid; })[0];
    if (reported) { learnGrid(call, reported.grid); grid = cachedGrid(call); }
  }
  document.getElementById('callInfoCallName').textContent = call;
  var body = '';
  // Call (fillCallRow()): filled once the station says what it heard, and never for the station's own call.
  var cs = opts.heardLog && opts.callStation && opts.callStation.mycall !== call ? opts.callStation : null;
  if (cs) body += '<div class=ci-row id=ciCall hidden></div>';
  body += '<div class=ci-row id=ciGrid>' + gridRowHtml(grid, opts.myGrid) + '</div>';

  if (opts.qsoLog) {
    body += '<div class=ci-row id=ciQsos><div class=ci-label>QSOs in log</div>' +
      '<span style="color:GrayText">reading the log…</span></div>';
  }

  if (opts.heardLog) {
    body += '<div class=ci-row id=ciHeard><div class=ci-label>Heard</div>' +
      '<span style="color:GrayText">reading what the station heard…</span></div>';
  }

  if (heardUs.length) {
    body += '<div class=ci-row><div class=ci-label>PSKReporter: heard you</div>' +
      heardUs.map(function (h) {
        return '<div class=ci-heard>' + esc(h.band) +
          (h.snr == null ? '' : ' · ' + (h.snr > 0 ? '+' : '') + h.snr + ' dB') +
          ' · <span class=ago data-ts="' + h.t + '">' + esc(fmtAgo(h.t)) + '</span>' +
          (h.count > 1 ? ' · ' + h.count + ' reports' : '') + '</div>';
      }).join('') + '</div>';
  }

  // Country/state/place row: placeholder immediately when a grid is cached
  // (same never-block-on-network pattern as the POTA/SOTA row below), or a
  // plain message when there's no grid to look up at all.
  body += '<div class=ci-row id=ciCountry><div class=ci-label>Country / DXCC</div>' +
    (grid ? '<span style="color:GrayText">checking…</span>' : 'No grid square cached yet -- check QRZ below.') +
    '</div>';

  // POTA/SOTA row: placeholder immediately (never blocks the rest of the
  // card on a network round trip), filled in once the fetch resolves --
  // the modal may already be closed by then, so this only ever touches the
  // DOM if it's still showing this same callsign.
  var heard = heardCqFor(call);
  body += '<div class=ci-row id=ciPotaSota><div class=ci-label>POTA / SOTA</div>' +
    '<span style="color:GrayText">checking spots…</span>' + heardCqHtml(heard) + '</div>';

  document.getElementById('callInfoBody').innerHTML = body;
  document.getElementById('callInfoCard').classList.toggle('ci-two', !!opts.heardLog);
  document.getElementById('callInfoQrz').href = qrzUrl(call);
  document.getElementById('callInfoModal').hidden = false;
  if (opts.qsoLog) fillCallQsos(call);
  if (opts.heardLog) {
    fillCallHeard(call, grid ? null : function (heard) {
      var row = document.getElementById('ciGrid'), country = document.getElementById('ciCountry');
      if (row) row.innerHTML = gridRowHtml(heard, opts.myGrid);
      if (country) country.innerHTML = '<div class=ci-label>Country / DXCC</div><span style="color:GrayText">checking…</span>';
      fillCountry(call, heard);
    }, cs ? function (rows) { fillCallRow(call, rows, cs); } : null);
  }

  if (grid) fillCountry(call, grid);

  loadActiveSpots().then(function (rows) {
    var modal = document.getElementById('callInfoModal');
    var nameEl = document.getElementById('callInfoCallName');
    var section = document.getElementById('ciPotaSota');
    // Still open, and still the same callsign -- the operator may have
    // closed this or opened a different one while the fetch was in flight.
    if (!section || modal.hidden || nameEl.textContent !== call) return;
    var spot = rows.filter(function (r) { return r.call === call; })
      .sort(function (a, b) { return parseUtcIso(b.ts) - parseUtcIso(a.ts); })[0];
    heard = heardCqFor(call);
    if (!spot) {
      section.innerHTML = '<div class=ci-label>POTA / SOTA</div>' +
        (heard ? 'Not spotted' : 'No active spot right now') + heardCqHtml(heard);
      return;
    }
    var link = officialLink(spot.program, spot.ref);
    var progRef = esc(spot.program) + ' ' + esc(spot.ref);
    section.innerHTML = '<div class=ci-label>POTA / SOTA</div>' +
      'Active on ' + (link
        ? '<a href="' + esc(link) + '" target=_blank rel=noopener style="color:var(--accent, #1d4ed8)">' + progRef + '</a>'
        : progRef) +
      (spot.name ? ' · ' + esc(spot.name) : '') +
      (spot.program === 'SOTA' && spot.points != null ? ' · ' + esc(spot.points) + ' pts' : '') +
      '<div class=ci-heard>' + esc(spot.band || '') + ' · <span class=ago data-ts="' +
        parseUtcIso(spot.ts) + '">' + esc(fmtAgo(parseUtcIso(spot.ts))) + '</span></div>' + heardCqHtml(heard);
  });
}

// Keeps the card's "X ago"s counting while it is open (the POTA/SOTA spot, PSKReporter's reports) -- cheap (a few
// elements) and only does anything while the modal is actually visible, so it costs nothing the rest of the time.
setInterval(function () {
  var modal = document.getElementById('callInfoModal');
  if (!modal || modal.hidden) return;
  modal.querySelectorAll('.ci-heard .ago[data-ts]').forEach(function (el) {
    el.textContent = fmtAgo(parseInt(el.getAttribute('data-ts'), 10));
  });
  modal.querySelectorAll('.hage[data-ts]').forEach(function (el) {
    el.textContent = heardRowAge(parseInt(el.getAttribute('data-ts'), 10));
  });
}, 5000);

// Injected at load, not lazily on first show() -- the map's own lighter
// static-location popup (#mapPopup, not this file's modal) reuses this
// file's .ci-link class for its "official page" link, so that class needs
// to exist as soon as the page can tap anything, not only after the first
// time a real callsign card actually opens.
if (document.readyState === 'loading') {
  document.addEventListener('DOMContentLoaded', inject);
} else {
  inject();
}

// Fired eagerly at load, not lazily on first show()/shortLocation() call --
// shortLocation() is synchronous and gives up rather than waiting on a
// fetch (a decode/QSO row can't block its own render on one), so the
// sooner this lands the sooner rows actually get their badge instead of
// silently going without it until whatever happens to open the modal first.
loadGeoData();

window.CallInfo = { logSummaryText: logSummaryText, heardGroupText: heardGroupText, heardRowText: heardRowText,
  heardRowParts: heardRowParts, heardRowAge: heardRowAge, heardCallPick: heardCallPick, heardRowToMe: heardRowToMe,
  heardLabelText: heardLabelText, heardSparkSvg: heardSparkSvg, callSummaryText: callSummaryText, callQsoText: callQsoText,
                    setDistUnit: setDistUnit, learnCq: learnCq, heardCqFor: heardCqFor, loadActiveSpots: loadActiveSpots, activeSpotFor: activeSpotFor, show: show, hide: hide, learnGrid: learnGrid, learnGrids: learnGrids, gridSentBy: gridSentBy, heardGrid: heardGrid, cachedGrid: cachedGrid, shortLocation: shortLocation, countryCode: countryCode, gridLink: gridLink, qrzUrl: qrzUrl };
window.CallInfo.noteHeard = noteHeard;
window.CallInfo.heardLast = heardLast;
window.CallInfo.heardLastPruned = heardLastPruned;
})();
