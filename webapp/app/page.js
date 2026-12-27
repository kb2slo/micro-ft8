// The page's core (docs/architecture/webapp.md, Build: The script by area): what app.html's script and every
// other file share. Toasts and failMsg(), yn(), the app sheet, the tabs and showView(), the Map tab's loader, the config every part
// reads (lastCfg), Operate's pinned regions' layout, the clock sync, radioPost() and the write gate, the display
// settings and theme, holdRepeat(), and the callsign card's entry points. viewTrack's element is looked up in
// pageInitTabs(), not as the file loads. APP_BUILD stays in app.html: the build stamps the build id there, in the
// page that is never cached.
//
// Plain globals, as Operate's files and helpers.js are: the other files read these by name in some 240 places.
// Loading it only defines. Its load-time statements ran at three places, with Software update's and Settings'
// inits between them: pageInit() (toasts, the Home Screen hint, the app sheet), pageInitTabs() and
// pageInitLayout(); app.html calls each where it ran.

// No screen has a status line (webapp.md, Every action reports where the operator is looking):
// progress and "ok" are not reported, since what changed shows where it changed (a field, a row,
// the radio bar), and a failure's reason is a toast wherever the operator is.
function failMsg(t) { showToast(t, '', null, FAIL_TOAST_MS, true); }

// One toast at a time (#opToast): text, an optional action, gone after ms.
var FAIL_TOAST_MS = 6000;
var toastState = null; // {timer, onAction}
function showToast(text, actionLabel, onAction, ms, isError) {
  if (toastState) clearTimeout(toastState.timer);
  toastState = { timer: setTimeout(hideToast, ms), onAction: onAction };
  var el = document.getElementById('opToast');
  el.classList.toggle('err', !!isError);
  document.getElementById('opToastText').textContent = text;
  var btn = document.getElementById('opToastAction');
  btn.hidden = !actionLabel;
  btn.textContent = actionLabel || '';
  el.hidden = false;
}
function hideToast() {
  if (toastState) clearTimeout(toastState.timer);
  toastState = null;
  document.getElementById('opToast').hidden = true;
}
// A one-time hint on an iPhone that did not open the app from the Home Screen (webapp.md, Home Screen): no page
// can add itself there on iOS, so it says how. navigator.standalone is iOS Safari's own, false only in a tab;
// Got it keeps it from coming back on this phone, and any failure to store that just shows it again.
var HOME_HINT_KEY = 'microft8_home_hint_done';
function homeScreenHintDue(standalone, done) { return standalone === false && !done; }

// "Changing band…" -> "Changing band", for "<action> ok." / "<action> failed: …".
function actionName(busyMsg) { return busyMsg.replace(/(\.\.\.|…)$/, ''); }

function yn(v) {
  return (v === '1' || v === 1 || v === true || v === 'true') ? 'yes' : 'no';
}


// Whether this page is still the app the sidekick serves. The sidekick says which app that is on
// every config reply (sk_app: its own version, the app being part of its image, or a bench push's
// build id), and this page was stamped with the same string when it was built, so the config poll
// answers it with no fetch of app.html (FwUpdates.appStale()). They differ after an update, a
// roll back or a bench push under an open page: another phone ran it, or this one was closed
// through it. Read afresh from each reply (updateNetInfo()), so it clears by itself. It compares
// build ids, so two builds of one changed tree, which both report "<sha>-dirty", are not told
// apart; a bench push carries the time it was built, so each push is.
//
// A page that is not the served app says so on a sheet over every tab, with one button, Reload
// (maintainer, 2026-11-15, at the bench: a notice in Settings alone went unseen, and a page from
// before an update talking to the firmware after it is the mismatch the app's place in the image
// removes). There is nothing to decide, so nothing to dismiss it with. It is a tap all the same,
// never a reload by itself, which could take a half-typed setting with it.
//
// One guard, so a setup that is broken cannot shut the operator out: the page remembers the app it
// last reloaded for (this tab, sessionStorage), and when a fresh page still is not that app (a
// cached copy handed back, or two sidekicks answering to one name) the sheet does not come back
// for it. Settings' Software update page goes on saying it, with Reload.
var appIsStale = false;
var appServed = '';         // the app the sidekick says it serves, from the last reply
var APP_RELOADED_FOR = 'appReloadedFor';
function appReloadedFor() {
  try { return sessionStorage.getItem(APP_RELOADED_FOR) || ''; } catch (e) { return ''; }
}
function reloadForApp() {
  try { sessionStorage.setItem(APP_RELOADED_FOR, appServed); } catch (e) { /* no guard without storage */ }
  location.reload();
}
function noteServedApp(cfg) {
  appServed = typeof cfg.sk_app === 'string' ? cfg.sk_app : '';
  appIsStale = FwUpdates.appStale(cfg.sk_app, APP_BUILD);
  document.getElementById('appStale').hidden = !appIsStale;
  // One version says the sidekick and its app. Only an app pushed from the bench has a line of its own.
  var pushed = FwUpdates.pushedApp(cfg.sk_app, cfg.sk_fw_version);
  document.getElementById('appPushedRow').hidden = !pushed;
  document.getElementById('appPushed').textContent = pushed || '—';
  syncAppSheet();
}
// Shown while the page is stale, unless a reload for this very app has already been tried, and
// never over the update's own sheet, whose Close reloads (UpdatesUi.fwCloseReloads()).
function syncAppSheet() {
  var sheet = document.getElementById('appSheet');
  var show = appIsStale && !UpdatesUi.fwSheetMode() && appReloadedFor() !== appServed;
  if (show && sheet.hidden) {
    sheet.hidden = false;
    document.getElementById('appSheetReload').focus();
  } else if (!show) {
    sheet.hidden = true;
  }
}

// ===================== tabs (the track behind the tab bar) =====================
// One panel per tab, side by side in #viewTrack (each one viewport-width);
// #viewport clips to one panel at a time. A
// percent transform is relative to the transformed element's own box, so
// -idx*(100/VIEWS.length)% always lands on panel idx regardless of actual
// pixel width -- no resize listener needed to keep it correct. Only the tab
// bar moves it: there is no swipe between tabs (operator decision 2026-10-25),
// and the switch is instant (docs/architecture/webapp.md (Screens)).

var VIEWS = ['operate', 'log', 'map', 'tools', 'settings'];
var currentView = 'operate';
var viewIndex = 0;
var viewTrack;

// One #view-<name> section per VIEWS entry is already load-bearing for the
// track (each panel's position comes from its index in VIEWS) -- this
// just makes that pairing explicit and checked once, instead of every
// consumer re-deriving '#view-' + name and finding out only when a query
// silently matches nothing. A VIEWS entry with no matching section is
// already a broken build (the track would be missing a panel), so
// failing here is not a new failure mode, just an earlier, clearer one.
var VIEW_CONTAINERS = {};

function trackPercentFor(idx) { return -idx * (100 / VIEWS.length); }

function setTrackTransform(percent) {
  viewTrack.style.transform = 'translateX(' + percent + '%)';
}

function showView(name) {
  currentView = name;
  document.body.classList.toggle('on-operate', name === 'operate');
  document.body.classList.toggle('on-map', name === 'map');   // the map takes the screen's width (app.html)
  viewIndex = VIEWS.indexOf(name);
  document.querySelectorAll('#tabbar button').forEach(function (b) {
    b.classList.toggle('on', b.getAttribute('data-view') === name);
  });
  setTrackTransform(trackPercentFor(viewIndex));
  paneChrome();   // Operate's map pane has the map while Operate shows, the Map tab otherwise (op_clock.js)
  if (name === 'log') LogUi.logShown();
  if (name === 'log') QrzUi.qrzRun(false, false);
  if (name === 'tools') ToolsUi.toolsShown();
  if (name === 'tools') PskrLive.tick();
  if (name === 'map') mapShown();
  if (name === 'settings') SettingsUi.renderSettingsMenu();
}

// ===================== the Map tab =====================
// The map's code is map_ui.js (MapUi), which the page does not load until the tab is first opened
// (docs/architecture/webapp.md, The map): app.html names the file (MAP_SCRIPT), where the build writes its tag.
// A link that opens the map (a grid link, Show on map, the return from geo.html: app.html's hash route) says
// what it opens with, which waits here while the code loads.
var mapOpenWith = null;  // {layer, grid, at}: what the next showing applies
var mapLoading = false;
function openMap(opts) {
  mapOpenWith = opts || null;
  CallInfo.hide();
  showView('map');
}
// Whether the map is on the screen: its tab, or Operate with a map pane open (op_clock.js, Operate's panes).
function mapOnScreen() {
  return currentView === 'map' || (currentView === 'operate' && !document.getElementById('opMapPane').hidden);
}
function mapShown() {
  if (window.MapUi) {
    var opts = mapOpenWith;
    mapOpenWith = null;
    window.MapUi.shown(opts);
    return;
  }
  if (mapLoading) return;
  mapLoading = true;
  var note = document.getElementById('mapNote');
  note.textContent = 'loading the map…';
  var s = document.createElement('script');
  s.src = MAP_SCRIPT;
  s.onload = function () {
    mapLoading = false;
    window.MapUi.init();
    if (mapOnScreen()) mapShown();
  };
  // Tapping the tab again tries again.
  s.onerror = function () {
    mapLoading = false;
    s.remove();
    note.textContent = 'The map could not be loaded.';
  };
  document.head.appendChild(s);
}
// For the page's PSKReporter listener (tools_ui.js): whether the map's layer wants it, and a spot for it.
function mapPskWanted() { return !!window.MapUi && window.MapUi.pskWanted(); }
function mapPskChanged() { if (window.MapUi) window.MapUi.pskChanged(); }
// A station was heard (op_cues.js, noteHeardRows()): the map's Decodes layer draws from it.
function mapDecodesChanged() { if (window.MapUi) window.MapUi.decodesChanged(); }
// Operate's queue was drawn again (op_queue.js, renderQueue()): the map's Queue layer draws from it.
function mapQueueChanged() { if (window.MapUi) window.MapUi.queueChanged(); }
// The station's grid changed (config_ui.js): the map draws from it.
function mapRedraw() { if (window.MapUi) window.MapUi.render(); }
// A menu and its pages inside one tab (webapp.md, Settings; Tools): one .setpage of the tab shows at a
// time, the menu being data-page=root. A page opened from the menu comes in from the right; the menu comes
// back from the left. Focus goes to the page's title, and on the way back to the row that opened it, so a
// keyboard or VoiceOver is not left on a control that is gone. True when a page was newly opened.
function menuPageParent(view, name) {
  var p = view.querySelector('.setpage[data-page="' + name + '"]');
  return (p && p.getAttribute('data-parent')) || 'root';
}
function showMenuPage(view, name, from) {
  var root = view.querySelector('.setpage[data-page=root]');
  view.querySelectorAll('.setpage').forEach(function (p) {
    p.hidden = p.getAttribute('data-page') !== name;
  });
  root.classList.toggle('back', name === 'root' && from !== 'root');
  if (name === from) return false;
  var page = view.querySelector('.setpage[data-page="' + name + '"]');
  // Back to the page that holds the row it came from (the menu, or a page with pages under it).
  var back = name === 'root' ? root : name === menuPageParent(view, from) ? page : null;
  if (back) {
    var row = back.querySelector('.navrow[data-page="' + from + '"]');
    if (row) { row.focus({ preventScroll: true }); return false; }
    if (name === 'root') return false;
  }
  page.querySelector('.setbody').scrollTop = 0;
  page.querySelector('h2').focus({ preventScroll: true });
  return true;
}
// Draws a menu's rows from its model, {page: {text, tone, glyph}}: the line under each name, and its tone.
function drawMenuRows(root, m) {
  Object.keys(m).forEach(function (page) {
    var rowEl = root.querySelector('.navrow[data-page="' + page + '"]');
    if (!rowEl) return;
    var cls = 'navrow' + (m[page].tone ? ' t-' + m[page].tone : '');
    if (rowEl.className !== cls) rowEl.className = cls;
    var text = rowEl.querySelector('.navtext'), glyph = rowEl.querySelector('.glyph');
    if (text.textContent !== m[page].text) text.textContent = m[page].text;
    if (glyph.textContent !== m[page].glyph) glyph.textContent = m[page].glyph;
  });
}

// A tab tapped while it shows: Settings and Tools go back to their menus, and QSOs scrolls its list to the top,
// since it loads as it scrolls and runs long (webapp.md, QSOs), smoothly unless the phone asks for less motion.
function tabTap(name) {
  if (name === 'settings' && currentView === 'settings') SettingsUi.showSetPage('root');
  if (name === 'tools' && currentView === 'tools') ToolsUi.showToolsPage('root');
  if (name === 'log' && currentView === 'log') {
    var still = window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    document.getElementById('view-log').scrollTo({ top: 0, behavior: still ? 'auto' : 'smooth' });
  }
  showView(name);
}

// The top row, on every tab: a tap on the ring goes to Operate, where Stop is, and on Operate's bars brings
// the decode list back to its newest slot (webapp.md, Operate's pinned regions).
function slotRowTap() {
  if (currentView !== 'operate') { showView('operate'); return; }
  document.getElementById('view-operate').scrollTo({ top: 0, behavior: 'smooth' });
}

// ===================== config (shared: Operate live header + Settings form) =====================

var lastCfg = {};
var lastCfgAt = 0; // when the main board last answered; kept with the cache

// Operate's pinned regions (webapp.md): #opTop sits at the top of
// #viewport and #opDock is fixed above the tab bar (see their CSS).
// --tabbar-h shortens the page column; --optop-h and --dock-h place and
// shorten #view-operate. A hidden region reports 0; keep the last real height
// so leaving Operate does not resize that panel and clamp the decode list's
// scroll position. The heights change with the queue, the tries stepper, the
// drawer, a second band row and the activation line.
function layoutDock() {
  var root = document.documentElement.style;
  root.setProperty('--tabbar-h', document.getElementById('tabbar').offsetHeight + 'px');
  var dockH = document.getElementById('opDock').offsetHeight;
  if (dockH) root.setProperty('--dock-h', dockH + 'px');
  // On Operate with the slot bars off the top is no height at all, or the activation line's alone.
  var topH = document.getElementById('opTop').offsetHeight;
  if (topH || document.body.classList.contains('nobars')) root.setProperty('--optop-h', topH + 'px');
  var barH = document.getElementById('dvBar').offsetHeight;
  if (barH) root.setProperty('--dvbar-h', barH + 'px');
}

// Clock sync is fully automatic and silent -- no dot, no tap-to-sync
// (operator-requested removal: decode-ago already gives a version of "is
// this stale" without a dedicated clock readout). porta_host_set_clock() on
// the main board already only acts when the clock is actually off by more than
// ~2s, so calling this on a cheap timer costs nothing when the clock is
// already right -- same "always sync, only act when wrong" reasoning
// viewer.html's own sync() uses. Piggybacks on pollLiveStatus()'s existing
// 5s tick rather than a separate interval, so this adds no new steady-state
// WiFi traffic (see that function's own note on why extra polling matters
// here).
var clockSyncInFlight = false;
var clockNextSyncAfter = 0;
var CLOCK_AUTO_SYNC_MS = 180000; // re-check every 3 min: crystal drift, not urgency

async function autoSyncClock() {
  if (!MicroFT8Pairing.getToken()) return;
  if (clockSyncInFlight || Date.now() < clockNextSyncAfter) return;
  clockSyncInFlight = true;
  // Round-trip halving, the same reasoning NTP uses: set the host to the
  // time at the midpoint of the exchange, not when we started asking.
  var t0 = Date.now();
  try {
    var r = await MicroFT8Pairing.authFetch('/api/time', {
      method: 'POST',
      body: String(t0 + Math.round((Date.now() - t0) / 2))
    });
    if (r.status == 401) {
      MicroFT8Pairing.needsReauth();
      return;
    }
    var j = await r.json().catch(function () { return {}; });
    // Host still coming up, or PORTA not ready -- short backoff rather than
    // waiting a full CLOCK_AUTO_SYNC_MS to try again.
    clockNextSyncAfter = Date.now() + (j.ok ? CLOCK_AUTO_SYNC_MS : 3000);
  } catch (e) {
    clockNextSyncAfter = Date.now() + 3000;
  } finally {
    clockSyncInFlight = false;
  }
}

// The main board says its clock is unset: SLOT_STATE, sent each second, carries t 0 (time.md).
// It restarted, or a set has not landed, so set it now rather than at the next 3-minute sync.
// At most every CLOCK_UNSET_RETRY_MS: a set the main board refuses must not repeat every second.
var clockUnsetSyncAt = 0;
var CLOCK_UNSET_RETRY_MS = 10000;
function clockUnsetSeen() {
  if (Date.now() - clockUnsetSyncAt < CLOCK_UNSET_RETRY_MS) return;
  clockUnsetSyncAt = Date.now();
  clockNextSyncAfter = 0;
  autoSyncClock();
}

// Resolves true/false so a caller can chain a follow-up action on success
// only (rbStop's onclick, below) -- every existing caller before that one
// just .catch()es the promise and ignores what it resolves to, so this is
// safe to add without touching them.
async function radioPost(path, body, busyMsg) {
  if (mainBoardAway()) {
    failMsg(noMainText());
    return false;
  }
  if (!MicroFT8Pairing.getToken()) {
    failMsg('Press the button on the sidekick first.');
    MicroFT8Pairing.needsReauth();
    return false;
  }
  var opts = { method: 'POST' };
  if (body !== undefined) opts.body = body;
  var r = await MicroFT8Pairing.authFetch(path, opts);
  if (r.status == 401) {
    MicroFT8Pairing.needsReauth();
    failMsg('Press the button on the sidekick');
    return false;
  }
  var j = await r.json().catch(function () { return {}; });
  if (!r.ok || j.ok === false) {
    failMsg(actionName(busyMsg) + ' failed: ' + (j.why || r.status));
    return false;
  }
  await ConfigUi.loadConfig();
  return true;
}

var writesEnabled = false;
function enableWrites(on) {
  writesEnabled = on;
  document.getElementById('opRadioRetune').disabled = !on;
  document.getElementById('opTune').disabled = !on;
  document.getElementById('rbStop').disabled = !on;
  ['cqCallFt8', 'cqCallFt4', 'cqCallBtn', 'cqParityBtn', 'cqTriesBtn', 'cqCancelBtn',
   'triesDown', 'triesUp', 'triesDefault', 'triesEnd'].forEach(function (id) {
    document.getElementById(id).disabled = !on;
  });
  FREQ_MODES.forEach(function (mode) {
    ['set', 'down', 'up'].forEach(function (k) { document.getElementById(FREQ_ROWS[mode][k]).disabled = !on; });
  });
  document.querySelectorAll('#opBandGrid .bandbtn').forEach(function (b) { b.disabled = !on; });
  renderChannels(lastCfg);  // the drawer's chips and channel controls, built with writesEnabled
  document.getElementById('netForget').disabled = !on;
  document.getElementById('netModeSwitch').disabled = !on;
  document.getElementById('netFactory').disabled = !on;
  document.getElementById('apSave').disabled = !on;
  document.getElementById('apReset').disabled = !on;
}

// The station's display settings, kept on the main board so every browser shows the same
// (webapp.md, Settings that live on the station): which unit fmtDistBearing() below shows
// everywhere it is used, whether a decode row shows the bearing (off: the station's card has it),
// and whether decodes about a queued station are marked, never filtered, sorted next and echoed on
// the queue row (queueInvolvement()). Read from every config reply (applyStationPrefs()).
var distUnit = 'km'; // 'km' or 'mi'
var showBearing = false;
var showQueueMarks = true;
// Whether decode rows carry the worked marks (workedMark()), and with them the Decodes filter on them; and whether they
// say when PSKReporter last had the sender hearing us (heardMarkText()).
var showWorkedMarks = true;
var showHeardMarks = true;
// Whether the decode list shows our transmissions (webapp.md, What we sent); Not sent shows either way (sentKept()).
var showSent = true;
// The Rows panel's options, as the station keys them, and each one's default: the pill is filled while any differs.
var DV_ROW_PREFS = { show_bearing: false, queue_marks: true, worked_marks: true, heard_marks: true, show_sent: true, slot_bars: true };
// Whether the slot bars show while there is nothing for them to say (slotBarsShown(), op_clock.js). This browser's
// own, not the station's (maintainer, 2026-12-20): a phone wants the room for decodes where a desk's screen does not.
var SLOT_BARS_KEY = 'microft8_slot_bars_v1';
var showSlotBars = true;
try { showSlotBars = localStorage.getItem(SLOT_BARS_KEY) !== '0'; } catch (e) { /* no storage: they show */ }
function rowPrefs() {
  return { show_bearing: showBearing, queue_marks: showQueueMarks, worked_marks: showWorkedMarks,
           heard_marks: showHeardMarks, show_sent: showSent, slot_bars: showSlotBars };
}
// How many of `prefs` differ from DV_ROW_PREFS.
function decodeRowsChanged(prefs) {
  return Object.keys(DV_ROW_PREFS).filter(function (k) { return !!prefs[k] !== DV_ROW_PREFS[k]; }).length;
}
// Takes the settings from a config reply, and redraws what they change; at boot (`quiet`), before
// anything is drawn, it only takes them.
function applyStationPrefs(cfg, quiet) {
  var unit = cfg.dist_unit === 'mi' ? 'mi' : 'km';
  var bearing = cfg.show_bearing === '1';
  var marks = cfg.queue_marks !== '0';
  var worked = cfg.worked_marks !== '0';
  var heard = cfg.heard_marks !== '0';
  var sent = cfg.show_sent !== '0';
  var changed = unit !== distUnit || bearing !== showBearing || marks !== showQueueMarks ||
    worked !== showWorkedMarks || heard !== showHeardMarks || sent !== showSent;
  distUnit = unit;
  showBearing = bearing;
  showQueueMarks = marks;
  showWorkedMarks = worked;
  showHeardMarks = heard;
  showSent = sent;
  CallInfo.setDistUnit(distUnit);
  document.getElementById('dist_unit').value = distUnit;
  if (dvOpen && dvOpen.panel === DV_PANELS.dvRows) dvOpen.panel.fill(dvRows(dvOpen.sheet));
  document.getElementById('pskr_report').value = cfg.pskr_report === '1' ? '1' : '0';
  if (changed && !quiet) {
    // Cheap, already-in-memory data; Log rows already on screen don't retroactively update.
    renderDecodeControls();
    renderDecodes();
    renderQueue();
  }
}
// Each shows at once, and is then written to the station. A write that does not land (refused, not
// paired, no main board) puts back what the station last said, with the toast saying why.
function putStationPref(line, busyMsg) {
  ConfigUi.putConfigLine(line, busyMsg, false)
    .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); return false; })
    .then(function (ok) {
      if (ok) return;
      applyStationPrefs(lastCfg);
      renderCqRow();
    });
}
// A Rows switch (DV_ROW_PREFS's key): shown at once, then written to the station.
function setRowPref(key, on) {
  on = !!on;
  if (key === 'slot_bars') {
    showSlotBars = on;
    try { localStorage.setItem(SLOT_BARS_KEY, on ? '1' : '0'); } catch (e) { /* holds for this page only */ }
    renderDecodeControls();
    renderCountdown();
    return;
  }
  if (key === 'show_bearing') showBearing = on;
  else if (key === 'queue_marks') showQueueMarks = on;
  else if (key === 'worked_marks') showWorkedMarks = on;
  else if (key === 'heard_marks') showHeardMarks = on;
  else if (key === 'show_sent') showSent = on;
  else return;
  renderDecodeControls();
  if (key === 'queue_marks') renderQueue();
  renderDecodes(false, ROWS_SETTLE_MS);
  putStationPref(key + '=' + (on ? '1' : '0'), 'Setting decode rows…');
}
// Taps on Rows come in bursts: the list is redrawn once, this long after the last (renderDecodes()).
var ROWS_SETTLE_MS = 300;
function setDistUnit(v) {
  if (v !== 'km' && v !== 'mi') return;
  distUnit = v;
  CallInfo.setDistUnit(distUnit);
  renderDecodeControls();
  renderDecodes();
  putStationPref('dist_unit=' + v, 'Setting units…');
}

// 'system' (default) tracks the phone's own prefers-color-scheme via CSS
// alone -- no attribute set, so the @media block in <style> does the work.
// 'light'/'dark' sets data-theme, which both suppresses that @media block
// (:not([data-theme="light"])) and repeats the same dark values
// unconditionally for 'dark' -- see the CSS custom-property comment at the
// top of <style> for why the values live in two places on purpose.
var THEME_KEY = 'microft8_theme_v1';
var themePref = 'system'; // 'system' | 'light' | 'dark'
function loadTheme() {
  try {
    var v = localStorage.getItem(THEME_KEY);
    if (v === 'light' || v === 'dark') themePref = v;
  } catch (e) { /* default stands */ }
  applyTheme();
}
function setTheme(v) {
  if (v !== 'system' && v !== 'light' && v !== 'dark') return;
  themePref = v;
  try { localStorage.setItem(THEME_KEY, v); } catch (e) { /* applies live even if not persisted */ }
  applyTheme();
}
function applyTheme() {
  if (themePref === 'system') {
    document.documentElement.removeAttribute('data-theme');
  } else {
    document.documentElement.setAttribute('data-theme', themePref);
  }
}

// "1,234 km 047°" or "723 mi 047°", per the operator's chosen distUnit --
// shared by fmtDistBearing (two grids) below and Tools' spot rows (docs/architecture/webapp.md (Tools)), which have a raw lat/lon from SOTA rather than a grid string on one
// side and would otherwise have to fake one just to reuse the grid-to-grid
// path.
function fmtKm(km) {
  var value = distUnit === 'mi' ? km * 0.621371 : km;
  return Math.round(value).toLocaleString() + ' ' + distUnit;
}
function fmtKmBearing(km, bearingDeg) {
  var bearing = String(Math.round(bearingDeg)).padStart(3, '0') + '°';
  return fmtKm(km) + ' ' + bearing;
}
// '' if either grid is missing/malformed, never a half-computed badge.
function fmtDistBearing(myGrid, theirGrid) {
  var a = gridToLatLon(myGrid), b = gridToLatLon(theirGrid);
  if (!a || !b) return '';
  var gc = greatCircle(a, b);
  return fmtKmBearing(gc.km, gc.bearing);
}

// ---- Callsign info modal (Operate + QSOs) ----
// Wraps every callsign token (from extractAllCallsigns -- sender and, when
// present, addressee) within a decode's own text in its own clickable span.
// On a decode row the whole row replies (decodeTapAction()), and a tap on one
// of these spans is the callsign's instead. Every other token is still
// individually escaped same as before, so this can't reopen the class of
// hole esc() exists to close.
// strong: calls drawn bold as well (a station in our queue).
function highlightCallInText(text, calls, strong) {
  if (!calls || !calls.length) return esc(text);
  return text.split(/(\s+)/).map(function (tok) {
    var bare = tok.replace(/^<|>$/g, '').toUpperCase();
    return calls.indexOf(bare) !== -1
      ? '<span class="callink' + (strong && strong.indexOf(bare) !== -1 ? ' qcall' : '') + '" data-call="' + esc(bare) + '">' + esc(tok) + '</span>'
      : esc(tok);
  }).join('');
}

// Card itself lives in callinfo.js (operator-requested 2026-09-22: "a
// common experience any time we select a callsign anywhere in the web
// app"), for every tab, the map's pins included. It reads the call's QSOs from the station's whole log (qsoLog) and what
// the station heard of it (heardLog) itself.
function showCallInfo(call) {
  if (!call) return;
  CallInfo.show(call.toUpperCase(), { myGrid: lastCfg.grid, qsoLog: true, heardLog: true,
                                      callStation: { mycall: String(lastCfg.call || '').toUpperCase(),
                                                     refusal: cardCallRefusal, send: cardCall },
                                      heardUs: function (c) { return PskrCore.heardBy(PskrLive.state(), c); } });
}

// A press on a stepper button steps once, then repeats while it is held
// (after 450 ms, every 100 ms). The pointer events do the stepping so a
// held press does not also click; a keyboard activation (click with no
// pointer, detail 0) steps once.
function holdRepeat(btn, fn) {
  var wait = null, rep = null;
  function stop() {
    if (wait) clearTimeout(wait);
    if (rep) clearInterval(rep);
    wait = rep = null;
  }
  btn.addEventListener('pointerdown', function (e) {
    if (btn.disabled) return;
    e.preventDefault();
    stop();
    fn();
    wait = setTimeout(function () { rep = setInterval(fn, 100); }, 450);
  });
  ['pointerup', 'pointercancel', 'pointerleave'].forEach(function (t) {
    btn.addEventListener(t, stop);
  });
  btn.addEventListener('click', function (e) { if (e.detail === 0 && !btn.disabled) fn(); });
  btn.addEventListener('contextmenu', function (e) { e.preventDefault(); });
}

// What ran as app.html's script loaded, run from there at the same place.
function pageInit() {
  document.getElementById('opToastAction').onclick = function () {
    var act = toastState && toastState.onAction;
    hideToast();
    if (act) act();
  };

  (function () {
    var done = false;
    try { done = localStorage.getItem(HOME_HINT_KEY) === '1'; } catch (e) { /* show it */ }
    if (!homeScreenHintDue(navigator.standalone, done)) return;
    showToast('Add to Home Screen: tap Share, then Add to Home Screen.', 'Got it', function () {
      try { localStorage.setItem(HOME_HINT_KEY, '1'); } catch (e) { /* shown again next time */ }
    }, 20000);
  })();

  // A back-forward-cache restore resumes whatever JS state the page had when
  // it was backgrounded, without a real navigation or a single fetch --
  // nothing else (the no-store header, the stale check below) can
  // see it happen, because no network request occurs at all. This is likely
  // what an operator-reported "settings looked blank, a reload fixed it,
  // couldn't reproduce" session actually was: not a bug in setForm(), a stale
  // resumed tab. event.persisted is true only on a bfcache restore, never a
  // fresh load, so this is a no-op almost always and a forced real reload the
  // one time it matters.
  window.addEventListener('pageshow', function (ev) {
    if (ev.persisted) location.reload();
  });

  document.getElementById('appReload').onclick = reloadForApp;

  document.getElementById('appSheetReload').onclick = reloadForApp;
}

// What ran as app.html's script loaded, run from there at the same place.
function pageInitTabs() {
  document.body.classList.add('on-operate');

  viewTrack = document.getElementById('viewTrack');

  VIEWS.forEach(function (name) {
    var el = document.getElementById('view-' + name);
    if (!el) throw new Error('VIEWS entry "' + name + '" has no #view-' + name + ' section');
    VIEW_CONTAINERS[name] = el;
  });

  document.querySelectorAll('#tabbar button').forEach(function (b) {
    b.onclick = function () { tabTap(b.getAttribute('data-view')); };
  });

  document.getElementById('opColHeads').addEventListener('click', slotRowTap);  // a column's bars are the slot row there

  ['opSlotRow', 'opRingRow'].forEach(function (id) {
    var row = document.getElementById(id);
    row.addEventListener('click', slotRowTap);
    row.addEventListener('keydown', function (ev) {
      if (ev.key !== 'Enter' && ev.key !== ' ') return;
      ev.preventDefault();
      slotRowTap();
    });
  });
}

// What ran as app.html's script loaded, run from there at the same place.
function pageInitLayout() {
  if (window.ResizeObserver) {
    var dockResize = new ResizeObserver(layoutDock);
    dockResize.observe(document.getElementById('opDock'));
    dockResize.observe(document.getElementById('opTop'));
    dockResize.observe(document.getElementById('tabbar'));
    dockResize.observe(document.getElementById('dvBar'));  // hidden at load; measured when it first shows
  }

  window.addEventListener('resize', layoutDock);

  layoutDock();
}
