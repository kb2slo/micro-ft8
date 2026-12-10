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
// One of them shows at a time, as in Settings (showMenuPage(), page.js). SWR sweep's row is a link to its own
// page, not a page here.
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
// (distinct stations reporting us in the last hour), wxLoaded (NOAA was asked and the replies are in), sfi, kp,
// wxAgo (the age of the older of the two, in words), sweep (an SWR sweep is running).
// Amber is for what wants the operator now: only a running sweep. No internet is ordinary on a summit, so an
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
  if (s.kp != null) wx.push('K ' + Number(s.kp).toFixed(1));
  if (wx.length) m.wx = row(wx.concat(s.wxAgo ? [s.wxAgo] : []).join(' \u00b7 '));
  else m.wx = row(s.wxLoaded ? 'Can\u2019t reach NOAA' : 'Loading\u2026');
  m.swr = s.sweep ? row('Sweep running', 'amber', '!') : row('Tune an antenna \u00b7 keys the radio');
  return m;
}
// Drawn when Tools or its menu shows, when the feed or NOAA says something new, and once a second while the
// tab is up, since the ages and the sweep change without telling it.
function renderToolsMenu() {
  var state = PskrLive.state(), now = Date.now();
  var times = [spaceWx.sfi != null ? parseUtcIso(spaceWx.sfiTime) : NaN, spaceWx.kp != null ? parseUtcIso(spaceWx.kpTime) : NaN]
    .filter(function (t) { return !isNaN(t); });
  drawMenuRows(document.getElementById('toolsRoot'), toolsMenuModel({
    call: lastCfg.call,
    hearsStatus: PskrLive.status(),
    stations: state ? PskrCore.hourFacts(state, now, pskrDistKm).stations : 0,
    wxLoaded: wxLoaded, sfi: spaceWx.sfi, kp: spaceWx.kp,
    wxAgo: times.length ? fmtAgo(Math.min.apply(null, times)) : '',
    sweep: yn(lastCfg.swr_sweep) === 'yes'
  }));
}

// ---- online-optional: space weather ----
// NOAA SWPC only -- hamqsl.com deliberately not used (no CORS header, no
// JSON endpoint; docs/architecture/webapp.md (Tools)). Operator-requested 2026-09-22: a richer set
// closer to what hamqsl.com/solar.html shows, sourced from NOAA's own small
// "summary" endpoints rather than the multi-hundred-KB history files the
// same data also lives in (measured 2026-09-22, all open CORS):
//   SFI          products/summary/10cm-flux.json          (47 B; replaces
//                the 23,218 B json/f107_cm_flux.json this card used before
//                -- same number, 500x smaller, still with its own time_tag)
//   A-index      free -- riding along on the k-index fetch below as
//                `a_running`, NOAA's own running estimate for the current
//                UTC day, not a second request
//   K-index      products/noaa-planetary-k-index.json      (4,864 B, as before)
//   X-ray class  json/goes/primary/xray-flares-latest.json (452 B) --
//                NOAA's own pre-formatted class string ("B3.8"), not a
//                flux-to-class conversion done here
//   Solar wind   products/summary/solar-wind-speed.json     (59 B) and
//                products/summary/solar-wind-mag-field.json (61 B)
//   NOAA scale   products/noaa-scales.json (1,100 B) -- the official R
//                (radio blackout) / S (solar radiation storm) / G
//                (geomagnetic storm) 0-5 scale, current conditions (key
//                "0"). Deliberately NOT attempting hamqsl's own per-band
//                Good/Fair/Poor <calculatedconditions> table: that is
//                N0NBH's own undocumented formula, and guessing at an
//                equivalent risks shipping a wrong verdict the operator
//                would make a real band decision on -- the NOAA
//                scale above is the closest *authoritative* substitute.
// Sunspot number has no comparably small current-value endpoint (the
// smallest NOAA source for it is a multi-hundred-KB history file) and is
// left out rather than paying that cost for one number.
// ovation_aurora_latest.json is 922,577 B and must never be fetched here
// (docs/architecture/webapp.md, Tools). Every value renders with its own age from the API's own
// time_tag, not fetch time -- so a value from an earlier successful fetch,
// still on screen after a later fetch fails, is never mistaken for current
// (docs/architecture/webapp.md (Tools): "never show a stale value as a current one").
var NOAA_KINDEX_URL = 'https://services.swpc.noaa.gov/products/noaa-planetary-k-index.json';
var NOAA_SFI_URL = 'https://services.swpc.noaa.gov/products/summary/10cm-flux.json';
var NOAA_XRAY_URL = 'https://services.swpc.noaa.gov/json/goes/primary/xray-flares-latest.json';
var NOAA_WIND_SPEED_URL = 'https://services.swpc.noaa.gov/products/summary/solar-wind-speed.json';
var NOAA_WIND_MAG_URL = 'https://services.swpc.noaa.gov/products/summary/solar-wind-mag-field.json';
var NOAA_SCALES_URL = 'https://services.swpc.noaa.gov/products/noaa-scales.json';
var SPACE_WX_REFRESH_MS = 15 * 60 * 1000;
var wxLoaded = false; // NOAA has been asked once and its replies, or their absence, are in
var spaceWx = {
  kp: null, kpTime: null, aIndex: null, sfi: null, sfiTime: null,
  xrayClass: null, xrayTime: null, windSpeed: null, windSpeedTime: null,
  windBz: null, windBt: null, windMagTime: null, scaleR: null, scaleS: null,
  scaleG: null, scaleTime: null
};

async function fetchSpaceWx() {
  try {
    var kr = await fetch(NOAA_KINDEX_URL, { cache: 'no-store' });
    var kj = await kr.json();
    var last = kj[kj.length - 1]; // oldest-first; newest is the last element
    if (last) {
      spaceWx.kp = last.Kp;
      spaceWx.kpTime = last.time_tag;
      spaceWx.aIndex = last.a_running;
    }
  } catch (e) { /* leave last-known value, if any, in place */ }
  try {
    var fr = await fetch(NOAA_SFI_URL, { cache: 'no-store' });
    var fj = await fr.json();
    var first = fj[0];
    if (first) { spaceWx.sfi = first.flux; spaceWx.sfiTime = first.time_tag; }
  } catch (e) { /* leave last-known value, if any, in place */ }
  try {
    var xr = await fetch(NOAA_XRAY_URL, { cache: 'no-store' });
    var xj = await xr.json();
    var xf = xj[0];
    if (xf) { spaceWx.xrayClass = xf.current_class; spaceWx.xrayTime = xf.time_tag; }
  } catch (e) { /* leave last-known value, if any, in place */ }
  try {
    var wr = await fetch(NOAA_WIND_SPEED_URL, { cache: 'no-store' });
    var wj = await wr.json();
    var wf = wj[0];
    if (wf) { spaceWx.windSpeed = wf.proton_speed; spaceWx.windSpeedTime = wf.time_tag; }
  } catch (e) { /* leave last-known value, if any, in place */ }
  try {
    var mr = await fetch(NOAA_WIND_MAG_URL, { cache: 'no-store' });
    var mj = await mr.json();
    var mf = mj[0];
    if (mf) { spaceWx.windBz = mf.bz_gsm; spaceWx.windBt = mf.bt; spaceWx.windMagTime = mf.time_tag; }
  } catch (e) { /* leave last-known value, if any, in place */ }
  try {
    var sr = await fetch(NOAA_SCALES_URL, { cache: 'no-store' });
    var sj = await sr.json();
    var cur = sj['0'];
    if (cur) {
      spaceWx.scaleR = cur.R && cur.R.Scale;
      spaceWx.scaleS = cur.S && cur.S.Scale;
      spaceWx.scaleG = cur.G && cur.G.Scale;
      spaceWx.scaleTime = cur.DateStamp + 'T' + cur.TimeStamp;
    }
  } catch (e) { /* leave last-known value, if any, in place */ }
  wxLoaded = true;
  renderSpaceWx();
  renderToolsMenu();
}
function swRow(label, value, ts) {
  var tsMs = parseUtcIso(ts);
  return '<div class=swrow><span>' + esc(label) + '</span><span class=v>' + esc(value) +
    ' <span class=toolsnote data-ts="' + tsMs + '">' + fmtAgo(tsMs) + '</span></span></div>';
}
function renderSpaceWx() {
  var row = document.getElementById('spaceWxRow');
  var note = document.getElementById('spaceWxNote');
  var haveAny = spaceWx.kp != null || spaceWx.sfi != null || spaceWx.xrayClass != null ||
    spaceWx.windSpeed != null || spaceWx.scaleR != null;
  if (!haveAny) {
    row.innerHTML = '';
    note.textContent = 'unreachable';
    return;
  }
  note.textContent = '';
  var parts = [];
  if (spaceWx.sfi != null) {
    parts.push(swRow('SFI (10.7cm flux)', Math.round(spaceWx.sfi), spaceWx.sfiTime));
  }
  if (spaceWx.aIndex != null) {
    parts.push(swRow('A-index (running)', spaceWx.aIndex, spaceWx.kpTime));
  }
  if (spaceWx.kp != null) {
    parts.push(swRow('Planetary K-index', spaceWx.kp.toFixed(1), spaceWx.kpTime));
  }
  if (spaceWx.xrayClass != null) {
    parts.push(swRow('X-ray flux', spaceWx.xrayClass, spaceWx.xrayTime));
  }
  if (spaceWx.windSpeed != null) {
    parts.push(swRow('Solar wind speed', Math.round(spaceWx.windSpeed) + ' km/s', spaceWx.windSpeedTime));
  }
  if (spaceWx.windBz != null) {
    parts.push(swRow('Solar wind Bz', spaceWx.windBz + ' nT', spaceWx.windMagTime));
  }
  if (spaceWx.scaleR != null) {
    parts.push(swRow('NOAA scale (R/S/G)',
      'R' + spaceWx.scaleR + ' S' + spaceWx.scaleS + ' G' + spaceWx.scaleG, spaceWx.scaleTime));
  }
  row.innerHTML = parts.join('');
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

// Each time Tools is shown (page.js, showView()): the first time, space weather is read, then every 15 min.
function toolsShown() {
  if (!toolsLoadedOnce) {
    toolsLoadedOnce = true;
    fetchSpaceWx();
    setInterval(fetchSpaceWx, SPACE_WX_REFRESH_MS);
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
  toolsShown: toolsShown, showToolsPage: showToolsPage, toolsMenuModel: toolsMenuModel,
  renderToolsMenu: renderToolsMenu, init: init
};
})();
