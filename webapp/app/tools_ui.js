// docs/architecture/webapp.md (Tools): what the operator consults *instead of* the radio. A menu, as
// Settings is, and a page per tool, each declaring its own tier. No new protocol verbs, no
// new HTTP routes -- everything below is either already-held state
// or a direct fetch to the public internet.
//
// How this file sits beside app.html (docs/architecture/webapp.md, Build: The script by area): it needs
// pskr_core.js and pskr_live.js, and uses app.html's own globals (lastCfg, currentView, esc(), fmtAgo(),
// showCallInfo() and others) when called, never while loading. Loading it only defines; app.html calls init()
// once, where its script held these handlers and started the feed, and toolsShown() each time Tools is shown.
//
// Plain global, like callinfo.js: no module system. Not strict, as app.html's script is not.
var ToolsUi = (function () {

var toolsLoadedOnce = false;

// ---- the menu and its pages ----
// One of them shows at a time, as in Settings (showMenuPage(), page.js). SWR sweep's row and Listen's are links to their own
// pages, not pages here.
var toolsPage = 'root';
function showToolsPage(name) {
  var from = toolsPage, view = document.getElementById('view-tools');
  if (!view.querySelector('.setpage[data-page="' + name + '"]')) name = 'root';
  toolsPage = name;
  if (from === 'hears' && name !== 'hears') document.getElementById('pskrListRows').innerHTML = '';
  showMenuPage(view, name, from);
  renderToolsMenu();
  if (name === 'hears') PskrLive.tick(); // draws the rows now that the page shows
}

// What each menu row says under its name, and its tone. Pure, so webapp/tests/test_tools_menu.js runs it.
// s: call (the station's; undefined before the first config reply), hearsStatus (PskrLive.status()), stations
// (distinct stations reporting us in the last hour), wxLoaded (band conditions were asked for and the reply, or its
// absence, is in), sfi, kp, wxAgo (how long ago they were observed, in words), sweep (an SWR sweep is running),
// listen (Listen has the radio). Amber is for what wants the operator now: a running sweep, and Listen, which stops FT8. No internet is ordinary on a summit, so an
// unreachable source says so quietly.
function toolsMenuModel(s) {
  var m = {};
  var row = function (text, tone, glyph) { return { text: text, tone: tone || '', glyph: glyph || '' }; };
  var cant = s.hearsStatus === 'offline' || s.hearsStatus === 'unreachable';
  if (!s.call) m.hears = row(s.call === undefined ? 'Stations that report hearing you' : 'Set your call in Settings');
  else if (cant) m.hears = row('Can\u2019t reach PSKReporter');
  else if (s.hearsStatus === 'refused') m.hears = row('PSKReporter refused the connection');
  else if (s.stations) m.hears = row(s.stations + (s.stations === 1 ? ' station' : ' stations') + ' \u00b7 last hour');
  else m.hears = row(s.hearsStatus === 'listening' ? 'Listening \u00b7 none in the last hour' : 'Connecting\u2026');
  var wx = [];
  if (s.sfi != null) wx.push('SFI ' + Math.round(s.sfi));
  if (s.kp != null) wx.push('K ' + Math.round(s.kp * 10) / 10);
  if (wx.length) m.wx = row(wx.concat(s.wxAgo ? [s.wxAgo] : []).join(' \u00b7 '));
  else m.wx = row(s.wxLoaded ? 'Can\u2019t reach solar.w5mmw.net' : 'Loading\u2026');
  m.swr = s.sweep ? row('Sweep running', 'amber', '!') : row('Tune an antenna \u00b7 keys the radio');
  m.listen = s.listen ? row('Listening \u00b7 FT8 is stopped', 'amber', '!') : row('Voice and CW by ear \u00b7 stops FT8');
  return m;
}
// Drawn when Tools or its menu shows, when the feed or the band conditions say something new, and once a second while the
// tab is up, since the ages and the sweep change without telling it.
function renderToolsMenu() {
  var state = PskrLive.state(), now = Date.now();
  drawMenuRows(document.getElementById('toolsRoot'), toolsMenuModel({
    call: lastCfg.call,
    hearsStatus: PskrLive.status(),
    stations: state ? PskrCore.hourFacts(state, now, pskrDistKm).stations : 0,
    wxLoaded: wxLoaded, sfi: condx && condx.sfi, kp: condx && condx.kp,
    wxAgo: condx && !isNaN(condx.at) ? fmtAgo(condx.at) : '',
    sweep: yn(lastCfg.swr_sweep) === 'yes',
    listen: yn(lastCfg.listen) === 'yes'
  }));
  // Listen is a Hermes-Lite 2's for now (docs/architecture/listen.md): no row for a radio that cannot.
  document.getElementById('toolsListenLink').hidden = String(lastCfg.radio) !== '6';
}

// ---- online-optional: band conditions ----
// docs/architecture/webapp.md (Tools). One file, solar.w5mmw.net's solar.json (Matt Manjos W5MMW; about 11 KB,
// rewritten hourly, CORS-open at our asking, 2026-12-21): his Good/Fair/Poor verdict for each band group by day and
// by night, worked out from NOAA SWPC's data, and the solar indices beside them. What is read here is checked, since a
// verdict the operator picks a band on must not be a guess, and the file's shape is his to change. The file has one
// time, when its figures were observed, and the page shows everything with that age and never the time of the fetch:
// a figure from an earlier read, still up after a later one fails, is never mistaken for current.
var CONDX_URL = 'https://solar.w5mmw.net/solar.json';
var CONDX_REFRESH_MS = 60 * 60 * 1000;  // the file is hourly, and an hour is what its author was told
var wxLoaded = false;  // the file has been asked for once, and it or its absence is in
var condx = null;      // condxModel() of the last good read

// The indices shown, in order: the file's key under `current`, and our label. The rest are a tap away, on his page.
var CONDX_ROWS = [['solarflux', 'Solar flux (SFI)'], ['sunspots', 'Sunspots'], ['aindex', 'A-index'], ['kindex', 'K-index'],
  ['xray', 'X-ray'], ['solarwind', 'Solar wind'], ['magneticfield', 'Bz'], ['geomagfield', 'Geomagnetic field'],
  ['signalnoise', 'Noise']];

// What the page draws from solar.json, or null when it is not that file. Pure, so test_tools_menu.js runs it.
// bands: [{ name, day, night }], a verdict one of Good, Fair, Poor or '' (anything else the file says is not shown as
// a verdict); rows: [[label, value]], a figure the file has none for left out; sfi and kp for the menu; at: when the
// figures were observed, ms, or NaN.
function condxModel(j) {
  if (!j || typeof j !== 'object' || (!Array.isArray(j.bands) && !j.current)) return null;
  var cur = j.current && typeof j.current === 'object' ? j.current : {};
  var verdict = function (side) {
    var c = side && typeof side.conditions === 'string' ? side.conditions.trim() : '';
    return /^(Good|Fair|Poor)$/.test(c) ? c : '';
  };
  var num = function (key) {
    var v = cur[key] && cur[key].value;
    return typeof v === 'number' && isFinite(v) ? v : null;
  };
  var m = { bands: [], rows: [], sfi: num('solarflux'), kp: num('kindex'), at: parseUtcIso(String(j.observed_utc || '')) };
  (Array.isArray(j.bands) ? j.bands : []).forEach(function (b) {
    if (!b || typeof b.name !== 'string' || !b.name) return;
    var span = /^(\d+)m-(\d+)m$/.exec(b.name);
    m.bands.push({ name: (span ? span[1] + '\u2013' + span[2] + ' m' : b.name).slice(0, 16), day: verdict(b.day), night: verdict(b.night) });
  });
  CONDX_ROWS.forEach(function (r) {
    var f = cur[r[0]], d = f && typeof f.display === 'string' ? f.display.trim() : '';
    if (!d || /^-+$/.test(d)) return;
    var u = typeof f.units === 'string' ? f.units : '';
    // A unit is added to a bare number only: the file writes some figures with theirs, and words ("Quiet") have none.
    m.rows.push([r[1], (u && /^-?[\d.]+$/.test(d) ? d + ' ' + u : d).slice(0, 24)]);
  });
  return m.bands.length || m.rows.length ? m : null;
}

async function fetchCondx() {
  try {
    // no-cache: the browser asks whether its copy still stands, and an unchanged file costs no download.
    var r = await fetch(CONDX_URL, { cache: 'no-cache' });
    var m = r.ok ? condxModel(await r.json()) : null;
    if (m) condx = m;
  } catch (e) { /* offline or blocked: what was read before stays, with its age */ }
  wxLoaded = true;
  renderCondx();
  renderToolsMenu();
}
function renderCondx() {
  var note = document.getElementById('condxNote');
  var body = document.getElementById('condxBody');
  if (!condx) {
    body.hidden = true;
    note.removeAttribute('data-ts');
    note.textContent = wxLoaded ? 'unreachable' : 'loading\u2026';
    return;
  }
  body.hidden = false;
  if (isNaN(condx.at)) { note.removeAttribute('data-ts'); note.textContent = ''; }
  else { note.setAttribute('data-ts', condx.at); note.textContent = fmtAgo(condx.at); }
  var cell = function (v) { return '<span class="cx cx-' + (v ? v.toLowerCase() : 'none') + '">' + (v || '\u2013') + '</span>'; };
  var bands = document.getElementById('condxBands');
  bands.hidden = !condx.bands.length;
  bands.innerHTML = '<div class="swrow cxrow cxhead"><span>Band</span><span>Day</span><span>Night</span></div>' +
    condx.bands.map(function (b) {
      return '<div class="swrow cxrow"><span>' + esc(b.name) + '</span>' + cell(b.day) + cell(b.night) + '</div>';
    }).join('');
  document.getElementById('condxRows').innerHTML = condx.rows.map(function (r) {
    return '<div class=swrow><span>' + esc(r[0]) + '</span><span class=v>' + esc(r[1]) + '</span></div>';
  }).join('');
}

// ---- online-required: who hears me (PSKReporter) ----
// docs/architecture/webapp.md (Who hears me). pskr_live.js listens and pskr_core.js holds the logic; this file
// names the call, listens while Tools is on screen or the map's layer wants it (page.js, mapPskWanted()), and
// draws the menu's line and the page. The list's rows are built only while the page shows.
var PSKR_ROWS = 200;
var PSKR_NOTE = { connecting: 'connecting…', listening: 'listening', offline: 'offline',
                  unreachable: 'can’t reach PSKReporter', refused: 'PSKReporter refused the connection' };

// The list's band and sort, kept on the phone like the map's time window.
var PSKR_VIEW_KEY = 'microft8_pskr_list_v1';
var pskrView = { band: '', sort: 'time' };
try {
  var pskrViewSaved = JSON.parse(localStorage.getItem(PSKR_VIEW_KEY) || 'null');
  if (pskrViewSaved && typeof pskrViewSaved.band === 'string' && /^(time|distance|snr)$/.test(pskrViewSaved.sort)) pskrView = pskrViewSaved;
} catch (e) { /* unreadable: the defaults */ }
function pskrSaveView() {
  try { localStorage.setItem(PSKR_VIEW_KEY, JSON.stringify(pskrView)); } catch (e) { /* this session keeps it */ }
}

function pskrDistKm(grid) {
  var a = gridToLatLon(lastCfg.grid || ''), b = gridToLatLon(String(grid || '').slice(0, 6));
  return a && b ? greatCircle(a, b).km : null;
}
function pskrJoinAnd(list) {
  return list.length < 2 ? list.join('') : list.slice(0, -1).join(', ') + ' and ' + list[list.length - 1];
}
// HTML: the farthest station's call is tappable.
function pskrSummaryHtml(state, status, now) {
  if (!state) return lastCfg.call === undefined ? '' : 'Set your call in Settings to see who hears you.'; // no config read yet says nothing
  var call = esc(state.call), f = PskrCore.hourFacts(state, now, pskrDistKm), head;
  if (f.stations) {
    head = f.stations + (f.stations === 1 ? ' station' : ' stations') + ' reported hearing ' + call + ' in the last hour' +
      (f.bands.length ? ', on ' + esc(pskrJoinAnd(f.bands)) : '') + '.';
    if (f.farthest) {
      head += ' Farthest: <span class=callink data-call="' + esc(f.farthest.rx) + '" data-grid="' + esc(f.farthest.grid.slice(0, 6)) + '">' +
        esc(f.farthest.rx) + '</span>, ' + esc(fmtKm(f.farthest.km)) + '.';
    }
  } else if (state.spots.length) head = 'No one has reported hearing ' + call + ' in the last hour.';
  else head = 'Stations that hear ' + call + ' show here, usually a minute or two after you transmit.';
  if (status === 'offline' || status === 'unreachable') head += ' Can’t reach PSKReporter, so nothing new arrives.';
  return head + ' From PSKReporter’s live feed (mqtt.pskreporter.info, M0LTE).';
}
function pskrChip(attr, value, label, on) {
  return '<button type=button class="pskchip' + (on ? ' on' : '') + '" ' + attr + '="' + esc(value) + '">' + esc(label) + '</button>';
}
// One row per receiver and band (PskrCore.receivers()); the field the list is sorted by is the one emphasised.
function pskrRowsHtml(state, now) {
  var v = PskrCore.rows(state, now, { band: pskrView.band, sort: pskrView.sort, distKm: pskrDistKm }, PSKR_ROWS);
  if (!v.rows.length) {
    return '<div class=pskrsum>' + (pskrView.band ? 'No reports on ' + esc(pskrView.band) + ' yet.' : 'No reports yet.') + '</div>';
  }
  return v.rows.map(function (row) {
    if (row.gap) {
      return '<div class="pskrow pskgap"><span>Not listening</span><span class=r>' + esc(PskrCore.gapLabel(row.gap, now)) + '</span></div>';
    }
    var r = row.rx, grid = r.grid.slice(0, 6), dist = pskrDistKm(grid) == null ? '' : fmtDistBearing(lastCfg.grid, grid);
    return '<div class=pskrow><span><span class=callink data-call="' + esc(r.rx) + '" data-grid="' + esc(grid) + '">' +
      esc(r.rx) + '</span></span>' +
      '<span class=snr>' + (r.snr == null ? '' : esc((r.snr > 0 ? '+' : '') + r.snr) + ' dB') + '</span>' +
      '<span class=sub>' + esc(grid) + (dist ? ' · <span class=k-dist>' + esc(dist) + '</span>' : '') + '</span>' +
      '<span class="sub r">' + esc([r.band, (r.modes || []).join('+')].filter(Boolean).join(' ')) + (r.count > 1 ? ' · <span title="' + r.count + ' reports">×' + r.count + '</span>' : '') +
      ' · <span class="toolsnote k-age" data-ts="' + r.t + '">' + fmtAgo(r.t) + '</span></span></div>';
  }).join('') + (v.more ? '<div class=pskrsum>' + v.more + ' more not shown.</div>' : '');
}
// The receiver's own grid, from its spot, is a reliable pairing for the shared cache (callinfo.js, learnGrid());
// learned on the tap rather than per spot, which would rewrite the whole cache dozens of times a minute.
function pskrBindCalls(el) {
  el.querySelectorAll('.callink').forEach(function (c) {
    c.onclick = function () {
      CallInfo.learnGrid(c.getAttribute('data-call'), c.getAttribute('data-grid'));
      showCallInfo(c.getAttribute('data-call'));
    };
  });
}
function renderPskr() {
  if (currentView !== 'tools') return;
  renderToolsMenu();
  if (toolsPage !== 'hears') return;
  var state = PskrLive.state(), status = PskrLive.status(), now = Date.now();
  document.getElementById('pskrNote').textContent = PSKR_NOTE[status] || '';
  var sum = document.getElementById('pskrSummary');
  sum.innerHTML = pskrSummaryHtml(state, status, now);
  pskrBindCalls(sum);
  var bands = state ? PskrCore.bandsIn(state) : [];
  if (pskrView.band && bands.indexOf(pskrView.band) === -1) pskrView.band = ''; // that band's reports aged out
  document.getElementById('pskrBandChips').innerHTML = '<span class=pskchiplabel>Band</span>' +
    pskrChip('data-band', '', 'All', !pskrView.band) +
    bands.map(function (b) { return pskrChip('data-band', b, b, pskrView.band === b); }).join('');
  document.querySelectorAll('#pskrSort .pskchip').forEach(function (b) {
    b.classList.toggle('on', b.getAttribute('data-sort') === pskrView.sort);
  });
  var list = document.getElementById('pskrListRows');
  list.setAttribute('data-sort', pskrView.sort);
  list.innerHTML = state ? pskrRowsHtml(state, now) : '';
  pskrBindCalls(list);
}

// Each time Tools is shown (page.js, showView()): the first time, band conditions are read, then every hour.
function toolsShown() {
  if (!toolsLoadedOnce) {
    toolsLoadedOnce = true;
    fetchCondx();
    setInterval(fetchCondx, CONDX_REFRESH_MS);
  }
  renderToolsMenu();
}

function init() {
  var view = document.getElementById('view-tools');
  view.addEventListener('click', function (ev) {
    var row = ev.target.closest('button.navrow[data-page]');
    if (row) showToolsPage(row.getAttribute('data-page'));
  });
  view.querySelectorAll('.setback').forEach(function (b) {
    b.onclick = function () { showToolsPage('root'); };
  });
  setInterval(function () { if (currentView === 'tools') renderToolsMenu(); }, 1000);
  document.getElementById('pskrListTools').onclick = function (ev) {
    var b = ev.target.closest('button');
    if (!b) return;
    if (b.hasAttribute('data-band')) pskrView.band = b.getAttribute('data-band');
    else if (b.hasAttribute('data-sort')) pskrView.sort = b.getAttribute('data-sort');
    else return;
    pskrSaveView();
    renderPskr();
  };
  PskrLive.start({
    call: function () { return lastCfg.call; },
    want: function () { return currentView === 'tools' || mapPskWanted(); },
    // A new spot can mark a decode already listed (heardMarkText()), and is a diamond on the map's layer.
    changed: function (what) {
      renderPskr(what);
      mapPskChanged();
      if (what === 'spots' && showHeardMarks) renderDecodes();
    }
  });
}

return {
  toolsShown: toolsShown, showToolsPage: showToolsPage, toolsMenuModel: toolsMenuModel, condxModel: condxModel,
  renderToolsMenu: renderToolsMenu, init: init
};
})();
