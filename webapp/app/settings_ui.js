// The Settings tab's pages (docs/architecture/webapp.md, Settings): the menu and its pages' navigation; the form of Station, Radio & bands, Amplifier and QSOs, with the
// grid from GPS; Device's controls; Spotting and its reporter; Help & about; the link test; and Network: what the
// sidekick says of itself, the actions, the sidekick's own network, the pairing token and factory reset.
//
// How this file sits beside app.html (docs/architecture/webapp.md, Build: The script by area): it needs
// app_name.js (SHARE reads APP_NAME as the file loads), updates.js, bands.js and pskr_report_core.js, and uses
// the page's globals (lastCfg, showView(), holdRepeat(), fmtRadioFirmware(), showToast(), failMsg() and others,
// most of them page.js's) when called, never while loading. Loading it only defines, so webapp/tests/test_help.js,
// test_settings_menu.js and others run its functions under node with no page. Its load-time statements ran at
// five places, and app.html calls an init at each: init() (the menu and Help), initForm(), initNetwork(),
// initStation() (the grid from GPS and Device) and initSpotting() (its reporter made, and ticking).
//
// Plain global, like callinfo.js: no module system. Not strict, as app.html's script is not.
var SettingsUi = (function () {

// ---- Settings (the fourth tab) ----
function openSettings() { showView('settings'); }

// Settings is a menu and one page per group (webapp.md, Settings): one of them shows at a time
// (showMenuPage(), page.js, which Tools shares).
var setPage = 'root';
var setBackTo = ''; // 'operate' while the Station page was opened from Operate
function showSetPage(name, backTo) {
  var from = setPage, view = document.getElementById('view-settings');
  setBackTo = name === 'station' && backTo === 'operate' ? 'operate' : '';
  document.querySelector('#setp-station .setback').textContent = setBackTo ? '\u2039 Operate' : '\u2039 Settings';
  if (!view.querySelector('.setpage[data-page="' + name + '"]')) name = 'root';
  setPage = name;
  renderSettingsMenu();
  if (!showMenuPage(view, name, from)) return;
  if (name === 'licences') SettingsUi.loadLicences();
  if (name === 'notes') UpdatesUi.loadNotes();
  if (name === 'about') SettingsUi.loadHelpSettings();
}
// A page under another names it (data-parent), and its Back returns there.
function parentPage(name) { return menuPageParent(document.getElementById('view-settings'), name); }

// What each menu row says under its name, and its tone: what the page holds now, or what it
// wants. Pure, so webapp/tests/test_settings_menu.js runs it. s: call, grid, cq (the CQ's prefix, or 'Free text'), radio (its name), bands
// (names), amp (the amplifier switch), ampPtt (0 not checked, 1 grounded, 2 +5V), ampBad (the PTT check found a band
// wrong), txDelay, netMode ('station' | 'ap' | other), netName, netIp, paired, noMain (mainBoardAway()), updateAvailable
// (the station's one Update is offered), fwChecked (a manifest was read), fwNoNet (it could not be),
// appStale, units ('km' | 'mi'), theme, version (the sidekick's, as Help & about shows it).
function settingsMenuModel(s) {
  var m = {};
  var row = function (text, tone, glyph) { return { text: text, tone: tone || '', glyph: glyph || '' }; };
  // Pages whose every control is the main board's say so first, as the radio bar does.
  var noMain = s.noMain ? row('Main board not connected', 'amber', '!') : null;
  m.station = noMain ? noMain : s.call ? row([s.call, (s.grid || '').slice(0, 4).toUpperCase(), s.cq].filter(function (x) { return x; }).join(' · '))
                     : row('No call set', 'amber', '!');
  var bands = s.bands && s.bands.length ? s.bands.join(' ') : 'no bands';
  m.radio = noMain || row((s.radio ? s.radio + ' · ' : '') + bands);
  var keyed = s.ampPtt === 1 ? 'TX PTT grounded' : s.ampPtt === 2 ? 'TX PTT +5V' : '';
  if (noMain) m.amp = noMain;
  else if (!s.amp) m.amp = row('Off');
  else if (keyed && s.ampBad) m.amp = row('The radio will not key the amp as set', 'amber', '!');
  else m.amp = row((keyed ? 'Keyed by ' + keyed : 'Keying not checked') + (s.txDelay !== '' && s.txDelay != null ? ' · ' + s.txDelay + ' ms delay' : ''));
  var where = s.netMode === 'station' ? 'WiFi' : s.netMode === 'ap' ? 'Own network' : '';
  var net = [where, s.netName, s.netIp].filter(function (x) { return x; }).join(' · ');
  m.network = row(net || 'WiFi and the sidekick\'s own network');
  m.pairing = s.paired ? row('This browser is paired', '', '\u2713')
                       : row('Not paired · press the button on the sidekick', 'amber', '!');
  if (s.updateAvailable) m.update = row('Update available', 'amber', '!');
  else if (s.appStale) m.update = row('The app has been updated · reload', 'amber', '!');
  else if (s.fwChecked) m.update = row('No updates', '', '\u2713');
  else m.update = row(s.fwNoNet ? 'Cannot check without internet' : 'Not checked yet');
  var theme = s.theme === 'light' ? 'Light' : s.theme === 'dark' ? 'Dark' : 'Theme matches phone';
  m.device = row((s.units === 'mi' ? 'Miles' : 'Kilometers') + ' · ' + theme);
  m.about = row(s.version ? 'Version ' + s.version + ' · get help' : 'Get help, versions and licences');
  return m;
}

// Draws the menu's lines from what the pages already hold, and Pairing's status row. Called when
// Settings or its menu shows, and once a second while the tab is up, since what it reads (the
// config poll, pairing, the update check) changes without telling it.
function renderSettingsMenu() {
  var cfg = lastCfg || {};
  var active = parseActiveBands(cfg.active_bands);
  var amp = document.getElementById('ampPttCheck');
  var plan = UpdatesUi.fwPlan();
  var m = settingsMenuModel({
    call: document.getElementById('call').value.trim(),
    grid: cfg.grid || '',
    cq: cfg.cq_mod ? 'CQ ' + cfg.cq_mod : 'CQ',
    radio: (function (sel) { var o = sel.options[sel.selectedIndex]; return o ? o.textContent.replace(/\s*\(.*$/, '') : ''; })(document.getElementById('radio')),
    bands: BANDS.filter(function (b) { return active.any ? !!active.want[b.n] : true; }).map(function (b) { return b.name; }),
    amp: document.getElementById('amp').value === '1',
    ampPtt: parseInt(document.getElementById('amp_ptt').value, 10) || 0,
    ampBad: !amp.hidden && amp.classList.contains('warn'),
    txDelay: document.getElementById('tx_min_delay_ms').value,
    netMode: cfg.sk_wifi_mode,
    netName: cfg.sk_network_name || '',
    netIp: cfg.sk_ip || '',
    paired: paired(), noMain: mainBoardAway(),
    updateAvailable: plan.any && !plan.unavailable,
    fwChecked: !!UpdatesUi.fwManifests[plan.channel], fwNoNet: UpdatesUi.fwManifestErr(),
    appStale: appIsStale,
    units: distUnit, theme: themePref,
    version: FwUpdates.versionText(cfg.sk_fw_version)
  });
  drawMenuRows(document.getElementById('setRoot'), m);
  // Help & about: the phone's internet, as the update check found it. The links need it, the versions do not.
  document.getElementById('helpOffline').hidden = !UpdatesUi.fwManifestErr();
  var ps = document.getElementById('pairState');
  var pt = paired() ? 'Paired' : 'Not paired · press the button on the sidekick';
  if (ps.textContent !== pt) ps.textContent = pt;
}

// ---- Settings › Station, from Operate ----
// The CQ row's gear and text and the radio drawer's Station > open Settings on its Station page
// (webapp.md, Settings › Station). Its Back then reads Operate and returns there.
function openStationPage() { showView('settings'); showSetPage('station', 'operate'); }

// The activation's references in a sheet over Operate, from the links beside CQ POTA and CQ SOTA in the CQ row's
// chooser (webapp.md, The CQ row): Settings › Station's own list and Add (renderActRefs(), addActRef()), so
// a reference is added where the CQ is chosen. `program` picks the box's example. Done, Escape or a tap
// outside the card closes it; each add or remove has already been written.
function openRefsSheet(program) {
  var box = document.getElementById('refsSheetAdd');
  box.value = '';
  box.placeholder = program === 'SOTA' ? 'W7O/CC-001' : program === 'POTA' ? 'US-1234' : 'US-1234 or W7O/CC-001';
  renderActRefs(lastCfg);
  document.getElementById('refsSheet').hidden = false;
  box.focus();
}
function closeRefsSheet() {
  document.getElementById('refsSheet').hidden = true;
}
// Sets the CQ's modifier, '' for a plain CQ: Type's write, and the CQ row's chooser's.
function setCqMod(mod) {
  sheetCqOther = false;
  sheetPutLine('cq_mod=' + mod, 'Setting CQ…');
}

// The grid, written as the Grid field writes it: the CQ row's chooser has a box for it too (webapp.md, The
// CQ row), checked by gridFormatOk() there as here.
function setGrid(grid) {
  sheetPutLine('grid=' + grid, 'Setting grid…');
}
// Set from GPS, from the chooser: the same hand-off as the Grid field's button, but the phone comes back to
// Operate, where it was asked for (app.html's #operate route), and the progress and a refusal are toasts,
// the chooser having closed. handleGeoReturn() asks about the grid whichever page the phone comes back to.
var GEO_OFFLINE_TEXT = 'No internet right now, so GPS cannot be read. Type the grid instead.';
function locateGrid() {
  MicroFT8Geo.handoff(location.origin + location.pathname + '#operate',
    function (t) { if (t === GEO_OFFLINE_TEXT) failMsg(t); else showToast(t, '', null, 4000, false); },
    GEO_OFFLINE_TEXT);
}

// ---- Settings › Help & about (webapp.md) ----
// The radio and its firmware as a report names them, as Versions shows them: "1.04.010 (QMX)" (a QMX's
// answer names its model, so the radio's name is not put before it again), "HL2 gateware 74.2", the name
// alone before the firmware is read, or ''.
function radioReportText(name, cfg) {
  if (String(cfg.radio) === '6' && cfg.hl2_gw) return (name || 'HL2') + ' gateware ' + cfg.hl2_gw;
  if (!cfg.radio_fw) return name || '';
  var fw = fmtRadioFirmware(cfg.radio_fw);
  return /\(.+\)$/.test(fw) || !name ? fw : name + ' ' + fw;
}

// Settings › Radio & bands: which radio the bands and amplifier settings on these pages are kept for
// (webapp.md, Settings; main_board.md, The settings file). radio_id is the section in use: "qmx:<identity>"
// once the radio has said who it is, its kind alone before. An identity that is the radio's model is one
// the radio fell back to, and tells a QMX from a QMX+ but not two of one model apart. Pure, so
// webapp/tests/test_radio_kept.js runs it.
function radioKeptText(cfg) {
  var id = String(cfg.radio_id || ''), at = id.indexOf(':');
  if (!id) return '';
  if (at < 0) return 'Bands and amplifier settings are kept for each radio. This one has not said which it is yet.';
  var name = id.slice(at + 1), model = String(cfg.radio) === '6' ? 'HL2' : String(cfg.radio_model || '');
  if (model && name === model.replace(/[^0-9A-Za-z._+-]/g, '')) {
    return 'Bands and amplifier settings are kept for this model of radio: ' + model + '.';
  }
  return 'Bands and amplifier settings are kept for this radio: ' + (model ? model + ' \u00b7 ' : '') + name + '.';
}
// ---- Settings › Radio & bands: an HL2's transmit power (hl2.md, Transmit) ----
// The levels the station takes, in milliwatts: kStationHl2PowerMw (components/station/include/station.h), held to
// it by webapp/tests/test_hl2_power.js. The first is the bench level, under what the HL2's SWR protection reads.
var HL2_POWERS_MW = [2, 100, 500, 1000, 1500, 2000, 2500, 3000, 3500, 4000, 4500, 5000];
function hl2PowerLabel(mw) {
  return mw < 100 ? 'Bench level (about ' + mw + ' mW)' : (mw / 1000) + ' W';
}
// What Transmit power offers and shows, from the config reply: the levels up to the firmware's cap (hl2_tx_max_mw,
// which only firmware that transmits on an HL2 sends) and the one in force, the largest over neither the setting
// nor the cap, as the main board takes it (station_hl2_power_in_force()). null when the radio is not an HL2 or
// its firmware does not transmit: there is no control. Pure, so webapp/tests/test_hl2_power.js runs it.
function hl2PowerModel(cfg) {
  var cap = parseInt(cfg.hl2_tx_max_mw, 10) || 0;
  if (String(cfg.radio) !== '6' || cap <= 0) return null;
  var set = parseInt(cfg.hl2_power_mw, 10) || 0, levels = [], inForce = 0;
  HL2_POWERS_MW.forEach(function (mw) {
    if (mw > cap) return;
    levels.push({ mw: mw, label: hl2PowerLabel(mw) });
    if (mw <= set) inForce = mw;
  });
  return levels.length ? { levels: levels, inForce: inForce || levels[0].mw } : null;
}
// The HL2's output is under its setting, for the radio bar (hl2.md, Transmit): "reads 2.1 W, set 5 W" from what
// the last transmission on this band at this level read (hl2_tx_low_mw, 0 or absent when it read as it should),
// or '' when there is nothing to say. Under a watt the reading is given to two places: 0.47 W, and 0.00 W for a
// meter that read nothing.
function hl2PowerLowText(cfg) {
  var m = hl2PowerModel(cfg), low = parseInt(cfg.hl2_tx_low_mw, 10) || 0;
  if (!m || low <= 0) return '';
  return 'reads ' + (low / 1000).toFixed(low < 1000 ? 2 : 1) + ' W, set ' +
    (m.inForce < 100 ? m.inForce + ' mW' : (m.inForce / 1000) + ' W');
}
// The control, and the radio's name in the Radio menu: "receive only" unless this firmware transmits on one.
function renderHl2Power(cfg) {
  var m = hl2PowerModel(cfg), sel = document.getElementById('hl2_power_mw');
  var name = 'Hermes-Lite 2' + (parseInt(cfg.hl2_tx_max_mw, 10) > 0 ? '' : ' (receive only)');
  var opt = document.querySelector('#radio option[value="6"]');
  if (opt.textContent !== name) opt.textContent = name;
  document.getElementById('hl2Power').hidden = !m;
  if (!m) return;
  // Rebuilt only when the levels change (a firmware with another cap), so a re-read leaves an open menu alone.
  var levels = m.levels.map(function (l) { return l.mw; }).join(' ');
  var held = Array.prototype.map.call(sel.options, function (o) { return o.value; }).join(' ');
  if (held !== levels) {
    sel.innerHTML = m.levels.map(function (l) { return '<option value=' + l.mw + '>' + l.label + '</option>'; }).join('');
  }
  sel.value = String(m.inForce);
}

function renderRadioKept(cfg) {
  var el = document.getElementById('radioKept'), text = radioKeptText(cfg);
  if (el.textContent !== text) el.textContent = text;
  el.hidden = !text;
}

// The ways to get help (webapp.md, Settings › Help & about). GitHub is one link, to its choice of a bug
// report or a feature: the form's fields are not filled from the link, since the GitHub app on a phone
// drops them (maintainer, 2026-11-25), so the report's versions are copied from the page. The email carries
// them, under the form's own questions (.github/ISSUE_TEMPLATE/bug_report.yml). Pure, so
// webapp/tests/test_help.js runs it. versions: [[label, value]…] as Versions shows them; radio: radioReportText().
var HELP_GITHUB = 'https://github.com/kb2slo/micro-ft8/issues/new/choose';
var HELP_EMAIL = 'micro-ft8@kalikstein.com';
// The versions as a report gives them, one "label: value" line each, the ones not known left out.
function versionLines(versions) {
  return versions.filter(function (v) { return v[1]; }).map(function (v) { return v[0] + ': ' + v[1]; }).join('\n');
}
// The station's settings file, station.json, as GET /api/station.json gives it: every radio's section, the
// QRZ key masked by the main board (main_board.md, The settings file). The download is that file with a
// `report` member added: when it was made, and the versions and radio as Versions shows them. The email
// carries the settings every radio shares and the section of the radio in use, not the other radios', so
// its link stays short; a mail app cuts a link that is too long, so past HELP_MAIL_MAX the email asks for
// the downloaded file instead. Pure, so webapp/tests/test_help.js runs them.
// Not yet measured on a phone: the limit is a guess below what mail apps are said to take (TEST_PLAN, Pending).
var HELP_MAIL_MAX = 6000;
var HELP_ATTACH = 'attach the file from Settings \u203a Help & about \u203a Download station settings';
function isSettingsFile(file) {
  return !!file && typeof file === 'object' && typeof file.app === 'string' && !!file.station && typeof file.station === 'object';
}
function settingsReport(file, versions, radio, now) {
  var v = {};
  versions.forEach(function (x) { if (x[1]) v[x[0]] = x[1]; });
  var out = {};
  Object.keys(file).forEach(function (k) {
    out[k] = file[k];
    if (k === 'app') out.report = { generated: now.toISOString().replace(/\.\d+Z$/, 'Z'), versions: v, radio: radio || '' };
  });
  return out;
}
// "micro-ft8-kb2slo-20261207.json": the call in a file name's letters, the UTC day it was made.
function settingsFileName(file, now) {
  var call = String(file.station.call || '').toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-+|-+$/g, '');
  return 'micro-ft8-' + (call ? call + '-' : '') + now.toISOString().slice(0, 10).replace(/-/g, '') + '.json';
}
// The radio in use is the one the file names: the last radio of the kind chosen, or before one has said who it is, the kind.
function emailSettings(file) {
  var kind = file.station.radio, key = (file.last_radio && file.last_radio[kind]) || kind, radios = {};
  if (file.radios && file.radios[key]) radios[key] = file.radios[key];
  var out = {};
  Object.keys(file).forEach(function (k) { out[k] = k === 'radios' ? radios : file[k]; });
  return out;
}
function helpEmail(versions, radio, file) {
  var lines = versionLines(versions);
  var body = 'What happened:\n\n\nWhen, and how often:\n\n\nInstalled versions:\n' + (lines || '(not known)') +
    '\n\nRadio and its firmware: ' + (radio || '(not known)') + '\n\nStation settings:\n';
  function link(settings) {
    return 'mailto:' + HELP_EMAIL + '?subject=' + encodeURIComponent(APP_NAME + ': ') + '&body=' + encodeURIComponent(body + settings + '\n');
  }
  if (!isSettingsFile(file)) return link('(not read from the station: ' + HELP_ATTACH + ')');
  var full = link(JSON.stringify(emailSettings(file)));
  return full.length <= HELP_MAIL_MAX ? full : link('(too long for an email: ' + HELP_ATTACH + ')');
}

// Share micro-FT8 (webapp.md, Settings › Help & about): the site, never this station's address. The phone's
// share sheet where the page may open it; it may not on plain HTTP, which is how the sidekick serves the
// app, so there the link is copied, by the one way to copy that works without HTTPS, and a toast says so,
// since a copy shows nothing else. Pure, so webapp/tests/test_help.js runs it.
var SHARE = { title: APP_NAME, text: 'micro-FT8: FT8 and FT4 on a QMX, from your phone', url: 'https://micro-ft8.kalikstein.com/' };
function shareMethod(nav, secure) {
  return secure && nav && typeof nav.share === 'function' && (!nav.canShare || nav.canShare(SHARE)) ? 'sheet' : 'copy';
}
function copyText(text) {
  var ta = document.createElement('textarea');
  ta.value = text;
  ta.setAttribute('readonly', '');
  ta.style.position = 'fixed';
  ta.style.opacity = '0';
  document.body.appendChild(ta);
  ta.select();
  ta.setSelectionRange(0, text.length);
  var ok = false;
  try { ok = document.execCommand('copy'); } catch (e) { ok = false; }
  document.body.removeChild(ta);
  return ok;
}

// The settings file as last read, for the email; the versions and radio as last shown, for the download.
var helpSettingsFile = null, helpVersions = [], helpRadio = '';
// Reads the file from the station: when Help & about opens, so the email has it, and again for each download.
function loadHelpSettings() {
  return fetch('/api/station.json', { cache: 'no-store' }).then(function (r) {
    return r.ok ? r.json() : null;
  }).catch(function () { return null; }).then(function (file) {
    helpSettingsFile = isSettingsFile(file) ? file : null;
    renderHelp(lastCfg || {});
    return helpSettingsFile;
  });
}
function downloadSettings() {
  loadHelpSettings().then(function (file) {
    if (!file) { failMsg('Could not read the settings from the station.'); return; }
    var now = new Date();
    var blob = new Blob([JSON.stringify(settingsReport(file, helpVersions, helpRadio, now), null, 2) + '\n'], { type: 'application/json' });
    var url = URL.createObjectURL(blob);
    var a = document.createElement('a');
    a.href = url;
    a.download = settingsFileName(file, now);
    document.body.appendChild(a);
    a.click();
    a.remove();
    URL.revokeObjectURL(url);
  });
}

// Versions, tapped: the lines a report asks for, on the clipboard, and a toast to say so.
var helpCopyText = '';
function copyVersions() {
  if (!helpCopyText) { failMsg('No versions yet: the station has not answered.'); return; }
  if (copyText(helpCopyText)) showToast('Versions copied', '', null, 3000, false);
  else failMsg('Could not copy the versions.');
}

function renderHelp(cfg) {
  var hl2 = String(cfg.radio) === '6';
  var fw = hl2 ? (cfg.hl2_gw ? String(cfg.hl2_gw) : '') : (cfg.radio_fw ? fmtRadioFirmware(cfg.radio_fw) : '');
  document.getElementById('helpRadioLbl').textContent = hl2 ? 'HL2 gateware' : 'Radio firmware';
  document.getElementById('helpRadioFw').textContent = fw || '\u2014';
  var sel = document.getElementById('radio'), opt = sel.options[sel.selectedIndex];
  var name = opt ? opt.textContent.replace(/\s*\(.*$/, '') : '';
  var pushed = FwUpdates.pushedApp(cfg.sk_app, cfg.sk_fw_version);
  var versions = [
    ['Sidekick and app', FwUpdates.versionText(cfg.sk_fw_version)],
    ['Main board firmware', FwUpdates.versionText(cfg.host_fw_version)],
    ['App, pushed from the bench', pushed || '']
  ];
  var radio = radioReportText(name, cfg);
  helpCopyText = versionLines(versions.concat([['Radio and its firmware', radio]]));
  helpVersions = versions;
  helpRadio = radio;
  var mail = helpEmail(versions, radio, helpSettingsFile);
  var a = document.getElementById('helpEmail');
  if (a.getAttribute('href') !== mail) a.setAttribute('href', mail);
}

// A licence text as its file wraps it, rewrapped to the phone: a line break inside a paragraph becomes a
// space, unless the next line starts a list item or is indented, where the break is the text's own.
function reflowLicence(t) {
  return t.replace(/([^\n])\n(?![\n\s]|\d+[.)]|[-*(•])/g, '$1 ');
}

// Licences (webapp.md, Settings › Help & about): read once, when the page first opens, so the app's
// first load does not carry them; a text is put in the page when its row opens.
var licencesLoaded = false;
function loadLicences() {
  if (licencesLoaded) return;
  var list = document.getElementById('licList'), msg = document.getElementById('licMsg');
  msg.textContent = 'Loading\u2026';
  fetch('licences.json').then(function (r) {
    if (!r.ok) throw new Error('HTTP ' + r.status);
    return r.json();
  }).then(function (d) {
    licencesLoaded = true;
    msg.textContent = '';
    list.textContent = '';
    d.items.forEach(function (it) {
      var det = document.createElement('details');
      det.className = 'licitem';
      var sum = document.createElement('summary');
      var b = document.createElement('b');
      b.textContent = it.name;
      var by = document.createElement('span');
      by.textContent = it.by;
      var terms = document.createElement('span');
      terms.textContent = it.licence + ' \u00b7 ' + it.where.join(', ');
      sum.appendChild(b); sum.appendChild(by); sum.appendChild(terms);
      det.appendChild(sum);
      det.addEventListener('toggle', function () {
        if (!det.open || det.querySelector('pre')) return;
        var pre = document.createElement('pre');
        pre.textContent = reflowLicence(d.texts[it.text] || '');
        det.appendChild(pre);
      });
      list.appendChild(det);
    });
  }).catch(function (e) { msg.textContent = 'Could not load the licences (' + e.message + '). Go back and open this page again.'; });
}

// ---- Settings > link test ----
var linkTestTimer = null;

function linkTestLine(label, s) {
  if (!s) return label + ': —';
  return label + ': ' + s.baud + ' baud, tx ' + s.tx + ', ok ' + s.ok +
    ', drop ' + s.drop + ', dup ' + s.dup + ', bad ' + s.bad + ', crc ' + s.crc;
}

async function linkTestRefresh() {
  var msg = document.getElementById('linkTestMsg');
  try {
    var r = await fetch('/api/link-test');
    if (!r.ok) return;
    var s = await r.json();
    var text = linkTestLine('Sidekick', s);
    if (s.peer) text += ' | ' + linkTestLine('Main board', s.peer);
    if (s.passed) text += ' Passed.';
    else if (s.failed) text += ' Failed.';
    else if (!s.running) text += ' Idle.';
    msg.textContent = text;
    if (!s.running && linkTestTimer) {
      clearInterval(linkTestTimer);
      linkTestTimer = null;
    }
  } catch (e) {
    msg.textContent = 'Link test status unavailable.';
  }
}

async function linkTestPost(body) {
  var msg = document.getElementById('linkTestMsg');
  if (!MicroFT8Pairing.getToken()) {
    msg.textContent = 'Press the button on the sidekick first.';
    MicroFT8Pairing.needsReauth();
    return;
  }
  try {
    var r = await MicroFT8Pairing.authFetch('/api/link-test', { method: 'POST', body: body });
    if (r.status == 401) {
      MicroFT8Pairing.needsReauth();
      msg.textContent = 'Press the button on the sidekick';
      return;
    }
    var s = await r.json();
    if (s && s.ok === false) {
      msg.textContent = s.why || 'Refused';
      return;
    }
    if (body != 'stop' && !linkTestTimer) {
      linkTestTimer = setInterval(linkTestRefresh, 1000);
    }
    linkTestRefresh();
  } catch (e) {
    msg.textContent = 'Link test request failed.';
  }
}

// ---- Settings > Network actions ----
// Ported from status.html (now retired): same endpoints, same confirm/token/
// 401 handling, same "answer before the restart" backend behavior -- just
// reporting through netMsg instead of a whole second page's own #m.

async function netAction(path, busyMsg, onOk) {
  if (!MicroFT8Pairing.getToken()) {
    document.getElementById('netMsg').textContent = 'Press the button on the sidekick first.';
    MicroFT8Pairing.needsReauth();
    return;
  }
  document.getElementById('netMsg').textContent = busyMsg;
  try {
    var r = await MicroFT8Pairing.authFetch(path, { method: 'POST' });
    if (r.status == 401) {
      MicroFT8Pairing.needsReauth();
      document.getElementById('netMsg').textContent = 'Press the button on the sidekick';
      return;
    }
    onOk();
  } catch (e) {
    document.getElementById('netMsg').textContent = String(e && e.message ? e.message : e);
  }
}

// ---- Settings > Sidekick's own network ----
// Name and optional WPA2 password for the AP the sidekick raises (row rgg2). The
// password is never read back, so a blank field next to a set password asks
// before it opens the network.

// The same full-screen card Factory reset uses, asking first. Resolves true on the
// confirm button, false on Cancel.
function resetCardConfirm(title, text, okLabel) {
  return new Promise(function (resolve) {
    var box = document.getElementById('resetWait');
    var ok = document.getElementById('resetWaitOk');
    var cancel = document.getElementById('resetWaitCancel');
    function close(v) {
      box.hidden = true; ok.hidden = true; cancel.hidden = true; ok.textContent = 'OK';
      resolve(v);
    }
    box.classList.add('done');
    document.getElementById('resetWaitTitle').textContent = title;
    document.getElementById('resetWaitText').textContent = text;
    ok.textContent = okLabel; ok.hidden = false; cancel.hidden = false;
    // A tap that opened this card can still arrive as a click on the button under the finger:
    // ignore taps for the first half second.
    var openedAt = Date.now();
    ok.onclick = function () { if (Date.now() - openedAt > 500) close(true); };
    cancel.onclick = function () { if (Date.now() - openedAt > 500) close(false); };
    box.hidden = false;
  });
}

// Trimmed: a phone keyboard can append a space after a suggested word, and the confirm card shows
// the password that will be saved.
// The trim is written back into the box, so the operator sees what will be sent. It runs when the
// field loses focus (QuickType's space is already there by then) and again on Save.
function apTrimFields() {
  var a = document.getElementById('apSsid'), b = document.getElementById('apPass');
  a.value = a.value.trim();
  b.value = b.value.trim();
}
// With the phone keyboard open, the first tap on a button only dismisses the keyboard: the page
// re-lays out under the finger and the tap never becomes a click, so the operator had to tap again.
// These controls only open a confirm card, so they act on touch-down, before anything moves, and
// close the keyboard themselves. Every route in (touch-down, click, Enter, the keyboard toolbar's
// Done) goes through apFire(), which lets one gesture through once.
var apLastFire = 0, apDirty = false;
function apFire(fn) {
  if (Date.now() - apLastFire < 1000) return;
  apLastFire = Date.now();
  apDirty = false;
  var a = document.activeElement;
  if (a && a !== document.body && a.blur) a.blur();
  fn();
}
function onTapOnce(el, fn) {
  el.addEventListener('pointerdown', function (e) {
    if (e.pointerType === 'mouse' && e.button !== 0) return;
    apFire(fn);
  });
  el.addEventListener('click', function () { apFire(fn); });
}
function apSave() {
  apTrimFields();
  return apSubmit(document.getElementById('apSsid').value, document.getElementById('apPass').value);
}

async function apSubmit(ssid, pass) {
  var msg = document.getElementById('apMsg');
  if (!MicroFT8Pairing.getToken()) {
    msg.textContent = 'Press the button on the sidekick first.';
    MicroFT8Pairing.needsReauth();
    return;
  }
  if (new TextEncoder().encode(ssid).length > 32) {
    msg.textContent = 'The name can be at most 32 bytes.';
    return;
  }
  if (pass && (pass.length < 8 || pass.length > 63)) {
    msg.textContent = 'The password must be 8 to 63 characters, or empty for an open network.';
    return;
  }
  var name = ssid ? '\u201C' + ssid + '\u201D' : apDefaultQuoted();
  var stationMode = document.getElementById('netMode').textContent.indexOf('Station') === 0;
  var ask = stationMode
    ? 'This is only saved. The sidekick\u2019s own network uses it the next time it starts; nothing restarts now.'
    : 'The sidekick will restart now and its WiFi will drop. On your phone, open Settings \u203A WiFi and join ' +
      name + (pass ? ' with the password \u201C' + pass + '\u201D' : ' (it will be open, no password)') +
      '. This page then reconnects by itself. Your phone may keep the old network saved; forget it if it rejoins that one.' +
      (!pass && apSecured ? ' This removes the password.' : '');
  if (!(await resetCardConfirm(stationMode ? 'Save the network name?' : 'Restart the sidekick\u2019s WiFi?', ask,
                               stationMode ? 'Save' : 'Save and restart'))) return;
  msg.textContent = 'Saving\u2026';
  try {
    var r = await MicroFT8Pairing.authFetch('/ap-config', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: 'ssid=' + encodeURIComponent(ssid) + '&pass=' + encodeURIComponent(pass)
    });
    if (r.status == 401) {
      MicroFT8Pairing.needsReauth();
      msg.textContent = 'Press the button on the sidekick';
      return;
    }
    var j = null;
    try { j = await r.json(); } catch (e) { /* the restart can cut the body short */ }
    if (!r.ok || (j && j.ok === false)) {
      msg.textContent = (j && j.why) || 'The sidekick refused.';
      return;
    }
    apSecured = !!pass;
    document.getElementById('apPass').value = '';
    if (j && j.restart === false) {
      msg.textContent = 'Saved. The sidekick\u2019s network uses it the next time it starts.';
      return;
    }
  } catch (e) {
    // The restart can drop the connection before the reply is read: carry on to the wait.
  }
  msg.textContent = '';
  waitForSetupPage({
    title: 'Restarting the sidekick\u2019s WiFi',
    hint: 'The sidekick is restarting. On your phone, open Settings \u203A WiFi and join ' + name +
      (pass ? ' with the password \u201C' + pass + '\u201D' : '') + '. This page reopens by itself once you are connected.',
    // Reload in place, not a new address: the pairing token belongs to this origin and the rename
    // keeps it, so only this origin comes back paired.
    reload: true,
    giveUp: 'Join ' + name + ' in your phone\u2019s WiFi settings, then reload this page.'
  });
}

// Pairing token editor. Browser-side only: pastes a token copied from another
// address of the same sidekick. Reloads so pairing.js boots with it; a token
// the sidekick rejects is dropped by the usual 401 handling.
function tokSave() {
  var msg = document.getElementById('tokMsg');
  var tok = document.getElementById('tokInput').value.trim();
  if (!/^[0-9a-f]{32}$/.test(tok)) {
    msg.textContent = 'The token must be 32 characters, 0-9 and a-f.';
    return;
  }
  MicroFT8Pairing.setToken(tok);
  msg.textContent = 'Saved. Reloading\u2026';
  setTimeout(function () { location.reload(); }, 300);
}

// After a factory reset the sidekick restarts as a new unit on its own network at 192.168.4.1, the app
// still in it: this page goes to the app there, as getting-started.md's QR code does, not to the WiFi
// form at "/", which made the app look erased (bench, 2026-11-20).
// A phone already on that network (AP mode) reconnects by itself; one that was on the home WiFi
// has to join the sidekick's network first. Either way, poll that address and go there as soon
// as it answers, rather than leave the operator on a dead page. no-cors: only "something
// answered" matters, and the setup page is a different origin from this one.
// The request itself can take a few seconds (the sidekick asks the main board first), so the
// blocker goes up before it is sent, not after it succeeds.
function openResetWait(text) {
  var box = document.getElementById('resetWait');
  box.classList.remove('done');
  document.getElementById('resetWaitOk').hidden = true;
  document.getElementById('resetWaitTitle').textContent = 'Resetting the sidekick';
  document.getElementById('resetWaitText').textContent = text;
  box.hidden = false;
}

// The same card as the wait, with the reason and an OK that must be pressed: the operator has to
// see that nothing was reset before anything behind it can be used again.
function showResetError(why) {
  var box = document.getElementById('resetWait');
  var ok = document.getElementById('resetWaitOk');
  box.classList.add('done');
  document.getElementById('resetWaitTitle').textContent = 'Factory reset did not happen';
  document.getElementById('resetWaitText').textContent = why;
  ok.hidden = false;
  ok.onclick = function () { box.hidden = true; ok.hidden = true; };
  box.hidden = false;
  ok.focus();
}

function waitForSetupPage(opts) {
  opts = opts || {};
  var box = document.getElementById('resetWait');
  var text = document.getElementById('resetWaitText');
  var title = document.getElementById('resetWaitTitle');
  var SETUP = opts.reload ? location.origin + '/' : 'http://192.168.4.1/app.html';
  var startedAt = Date.now();
  var GIVE_UP_MS = 90000;
  document.getElementById('netMsg').textContent = '';
  document.getElementById('resetMsg').textContent = '';
  document.getElementById('resetWaitOk').hidden = true;
  box.classList.remove('done');
  title.textContent = opts.title || 'Resetting the sidekick';
  box.hidden = false;
  function tick() {
    var secs = Math.round((Date.now() - startedAt) / 1000);
    if (Date.now() - startedAt > GIVE_UP_MS) {
      box.classList.add('done');
      title.textContent = 'The sidekick did not come back on its own';
      text.textContent = opts.giveUp || 'Join its own network, then open http://192.168.4.1/app.html.';
      return;
    }
    var ctl = new AbortController();
    var t = setTimeout(function () { ctl.abort(); }, 1500);
    // The first few seconds are the old server still finishing its reply, which would answer too.
    var probe = secs >= 5 ? fetch(SETUP, { mode: 'no-cors', cache: 'no-store', signal: ctl.signal }) : Promise.reject();
    probe.then(function () {
      clearTimeout(t);
      title.textContent = 'Back up';
      text.textContent = opts.reload ? 'Reopening the app\u2026' : 'Opening the app\u2026';
      if (opts.reload) location.reload(); else location.href = SETUP;
    }, function () {
      clearTimeout(t);
      text.textContent = opts.hint || ('Waiting for the sidekick to restart (' + secs + ' s). ' +
        'If your phone is on your home WiFi, join the sidekick\u2019s own network; ' +
        'this page opens the app once it can reach it.');
      setTimeout(tick, 2000);
    });
  }
  tick();
}

// ---- Settings › Station, Radio & bands, Amplifier and QSOs: the form ----
// BANDS and BAND_EDGES_KHZ live in bands.js (shared with swr.html).
// The fields that autosave one key each on change, by the loop below. cq_mod, grid,
// offset, offset_src, tries and act_refs have handlers of their own (webapp.md, Settings ›
// Station): a format check, a stepper, a list.
var FIELDS = [
  'call','comment1',
  'radio','skiptx1','amp','tx_min_delay_ms','amp_ptt','amp_swr_guard',
  'amp_prime_on_band_change'
];
// The CQ's modifier (autoseq.md, The CQ's modifier): the word between CQ and the call, '' for a
// plain CQ. These are the ones Type offers by name; Other takes any that cqModOk() accepts.
var CQ_MOD_PRESETS = ['DX', 'POTA', 'SOTA', 'QRP'];
// What a standard message can carry there: one to four letters, or three digits. Held to
// station_cq_mod_ok() (components/station/station.cpp) by the same vectors (tests/test_cq_mod.js).
function cqModOk(mod) {
  return /^([A-Z]{1,4}|[0-9]{3})?$/.test(mod);
}
// Which Type option shows for a modifier: its own when it is offered by name, else Other ('*').
// `other` is the operator having picked Other and not yet typed one, which keeps it showing.
function cqModChoice(mod, other) {
  if (!other && (mod === '' || CQ_MOD_PRESETS.indexOf(mod) !== -1)) return mod;
  return '*';
}
var sheetCqOther = false;

function setForm(cfg) {
  // Rebuilding while the operator has a control open would yank it out from
  // under them -- same reason loadConfig() only ever runs at boot or right
  // after an explicit action, never on the periodic poll (see
  // pollLiveStatus()/applyOperateLive() below). Same reasoning covers
  // rebuilding the band checkboxes and the drawer's band grid.
  buildBandRows(cfg);
  buildDockBandGrid(cfg);
  renderChannels(cfg);
  setStationForm(cfg);
  FIELDS.forEach(function (k) {
    var el = document.getElementById(k);
    if (!el) return;
    if (cfg[k] === undefined || cfg[k] === null) return;
    el.value = String(cfg[k]);
  });
  syncAmpDetail();
  renderHl2Power(cfg);
  showCommentChoice();  // both after the loop: they read the comment's field the loop just filled
  updateCommentHint(cfg);
}

// Settings › Amplifier shows its detail only while the switch is On, and of it what the radio chosen has: the
// PTT outputs and the SWR-protection lock are a QMX's, and an HL2 keys an amplifier with nothing to set.
function syncAmpDetail() {
  var hl2 = document.getElementById('radio').value === '6';
  document.getElementById('ampDetail').hidden = document.getElementById('amp').value !== '1';
  document.getElementById('ampQmxKeying').hidden = hl2;
  document.getElementById('ampHl2Keying').hidden = !hl2;
  document.getElementById('ampQmxSwrGuard').hidden = hl2;
}

// A Maidenhead locator exactly as components/station/station.cpp's
// normalize_grid_maidenhead() accepts one (verified against that function,
// station.cpp:39-91, shared by both boards): 4, 6 or 8 characters -- field
// A-R, square 0-9, and (6 or 8 characters) subsquare A-X, extension 0-9.
// station_parse() silently keeps the *old* grid on a bad write rather than
// refusing it, so this check runs before the PUT: without it, a typo here
// would look accepted (nothing says otherwise) while the grid never
// actually changed.
function gridFormatOk(g) {
  return /^[A-Ra-r]{2}[0-9]{2}([A-Xa-x]{2}([0-9]{2})?)?$/.test(g);
}

// Same location text as a decode/QSO row's compact badge (callinfo.js,
// CallInfo.shortLocation() -- "TX·US"), reused here rather than a second
// grid->place implementation: the operator gets the same "is this where I
// think it is" check on their own grid that they already get on someone
// else's. Empty when callinfo.js's geo fetch hasn't landed yet or the grid
// doesn't resolve (open ocean) -- same as everywhere else that badge shows,
// this quietly shows nothing rather than a stale or wrong placeholder.
function updateGridHint() {
  var v = document.getElementById('grid').value.trim();
  var hint = document.getElementById('gridHint');
  if (!v || gridFormatOk(v)) {
    var loc = v ? CallInfo.shortLocation(v) : '';
    hint.textContent = 'The CQ carries the first four characters.' + (loc ? ' ' + loc : '');
    hint.classList.remove('dlink-danger');
  } else {
    hint.textContent = 'Not a valid grid -- 4, 6 or 8 characters, e.g. FN20 or FN20aa.';
    hint.classList.add('dlink-danger');
  }
}

// What a QSO's comment will read: /Radio and /Grid filled in as the main board fills them when it
// logs (expand_comment_macros(), components/qso_log/adif_logger.cpp). /Radio is the first word of
// a QMX's band version, "QMX" before it is read, and "HL2" on an HL2 (adif_radio_name()). Pure, so
// webapp/tests/test_comment_hint.js runs it. '' when the comment has no macro to fill.
function commentPreview(comment, hl2, model, grid) {
  var c = String(comment || '');
  if (c.indexOf('/Radio') < 0 && c.indexOf('/Grid') < 0) return '';
  var radio = hl2 ? 'HL2' : String(model || '').split(' ')[0] || 'QMX';
  return c.split('/Radio').join(radio).split('/Grid').join(String(grid || ''));
}
// The comment the main board starts a station with (defaults, poe_p4/main/porta_host.cpp), so it follows the radio:
// what Standard stores. Any other is Custom. No setting says which: the comment itself does.
var COMMENT_STANDARD = APP_NAME + ' / /Radio';
// Which Comment option shows: '' Standard, '*' Custom. `custom` is the operator having picked Custom and not yet
// changed the text, which keeps it showing, as Type's Other does (cqModChoice()).
function commentChoice(comment, custom) {
  return !custom && comment === COMMENT_STANDARD ? '' : '*';
}
var commentCustom = false;
function showCommentChoice() {
  var choice = commentChoice(document.getElementById('comment1').value, commentCustom);
  document.getElementById('comment_sel').value = choice;
  document.getElementById('commentRow').hidden = choice !== '*';
}
function updateCommentHint(cfg) {
  var c = cfg && cfg.grid !== undefined ? cfg : lastCfg;
  var shown = commentPreview(document.getElementById('comment1').value, String(c.radio) === '6', c.radio_model, c.grid);
  var hint = document.getElementById('commentHint');
  hint.hidden = !shown;
  hint.textContent = shown ? 'Logged as: ' + shown : '';
}

// The Station page's fields with handlers of their own (webapp.md, Settings › Station): cq_mod,
// grid, tries, offset and offset_src are not in the
// FIELDS loop above, so they need their own population here,
// called from setForm() alongside it -- same call sites (boot from cache,
// loadConfig()), same reasoning against rebuilding mid-edit. The two
// free-typing fields (grid, cq_mod) skip their own reload while focused,
// so a write triggered by some *other* control (which reloads the
// whole config) can't clobber an edit still in progress here.
function setStationForm(cfg) {
  var mod = String(cfg.cq_mod || '').toUpperCase();
  var choice = cqModChoice(mod, sheetCqOther);
  document.getElementById('cq_mod_sel').value = choice;
  document.getElementById('cqModRow').hidden = choice !== '*';
  var modEl = document.getElementById('cq_mod');
  if (document.activeElement !== modEl) modEl.value = choice === '*' && cqModChoice(mod, false) === '*' ? mod : '';
  var gridEl = document.getElementById('grid');
  if (document.activeElement !== gridEl) gridEl.value = cfg.grid || '';
  updateGridHint();
  ['tries', 'cq_tries'].forEach(function (k) {
    document.getElementById(k).textContent = (cfg[k] !== undefined && cfg[k] !== null) ? cfg[k] : '';
  });
  var offsetEl = document.getElementById('offset');
  offsetEl.value = (cfg.offset !== undefined && cfg.offset !== null) ? cfg.offset : '';
  document.getElementById('offset_src').value =
    (cfg.offset_src !== undefined && cfg.offset_src !== null) ? String(cfg.offset_src) : '0';
  document.getElementById('sheetSendsText').textContent = cqSendsText();
  renderActRefs(cfg);
}

// act_refs ("POTA:US-1234,SOTA:W7O/CC-001", architecture/webapp.md,
// "Activation"). Parsed only for display here -- the firmware
// (components/station/station.cpp,
// normalize_act_refs()) is what actually validates and stores it; this just
// splits what it already accepted.
function parseActRefs(cfg) {
  var raw = (cfg.act_refs || '').trim();
  if (!raw) return [];
  return raw.split(',').map(function (token) {
    var colon = token.indexOf(':');
    return colon > 0
      ? { program: token.slice(0, colon), ref: token.slice(colon + 1), token: token }
      : null;
  }).filter(Boolean);
}

// A reference's row, in Settings › Station's list and the references sheet alike.
function actRefRowsHtml(refs) {
  return refs.map(function (r) {
    return '<div class="setrow refrow" style="display:flex;justify-content:space-between;align-items:center;gap:.5rem">' +
      '<span>' + esc(r.program) + ' ' + esc(r.ref) + '</span>' +
      '<button type=button class=qcancel data-ref="' + esc(r.token) + '" aria-label="Remove ' + esc(r.ref) + '">&times;</button>' +
      '</div>';
  }).join('');
}
function renderActRefs(cfg) {
  var refs = parseActRefs(cfg);
  ['actRefRows', 'refsSheetRows'].forEach(function (id) {
    var rows = document.getElementById(id);
    rows.innerHTML = actRefRowsHtml(refs);
    rows.querySelectorAll('.qcancel').forEach(function (b) {
      b.onclick = function () {
        var keep = parseActRefs(lastCfg).filter(function (r) { return r.token !== b.getAttribute('data-ref'); });
        sheetPutLine('act_refs=' + keep.map(function (r) { return r.token; }).join(','), 'Removing reference…');
      };
    });
  });
  document.getElementById('refsNote').textContent = refs.length
    ? 'The parks and summits you are activating.'
    : 'No park or summit yet. Adding the first makes the CQ a CQ POTA or CQ SOTA.';
}
// What an Add box holds becomes a reference of the activation: POTA, or SOTA when it has a "/". "," and ":"
// are act_refs' own list/token delimiters (station.cpp's normalize_act_refs()), so a reference containing
// either can never round-trip and is refused here before it ever reaches the station.
function addActRef(input) {
  var ref = input.value.trim().toUpperCase();
  if (!ref) return;
  if (ref.indexOf(',') >= 0 || ref.indexOf(':') >= 0) {
    failMsg('A reference can\'t contain "," or ":".');
    return;
  }
  var program = ref.indexOf('/') >= 0 ? 'SOTA' : 'POTA';
  var token = program + ':' + ref;
  var existing = parseActRefs(lastCfg).map(function (r) { return r.token; });
  if (existing.indexOf(token) < 0) existing.push(token);
  sheetPutLine('act_refs=' + existing.join(','), 'Adding reference…');
  input.value = '';
}

// Each control below writes its own key the moment it changes (webapp.md,
// Settings › Station) -- no Save button. putConfigLine()
// reloads the whole station on success or failure either way, which is what
// brings every field here (and the CQ row's Sends text, and the radio bar)
// back in sync with what the station actually holds.
function sheetPutLine(line, busyMsg) {
  ConfigUi.putConfigLine(line, busyMsg, false).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
}
// Settings › Station's Tries (each QSO message) and CQs (a whole CQ): the same
// control as a queue row's count (holdRepeat()). A step changes the number at
// once; the write goes out once the steps settle, and a refusal reloads the
// number. The key is also the element's id.
var SHEET_TRIES_MAX = { tries: 20, cq_tries: 99 }; // autoseq.h AUTOSEQ_TRIES_MAX_QSO, _CQ
var sheetTriesTimer = {};
function sheetTriesCommit(key, n) {
  document.getElementById(key).textContent = String(n);
  if (sheetTriesTimer[key]) clearTimeout(sheetTriesTimer[key]);
  sheetTriesTimer[key] = setTimeout(function () {
    sheetTriesTimer[key] = null;
    if (String(n) !== String(lastCfg[key])) sheetPutLine(key + '=' + n, 'Setting tries…');
  }, 800);
}
function sheetTriesStep(key, delta) {
  var cur = parseInt(document.getElementById(key).textContent, 10) || 1;
  sheetTriesCommit(key, Math.max(1, Math.min(SHEET_TRIES_MAX[key], cur + delta)));
}

// ---- Settings › Station: the grid from GPS; Settings › Device ----
// ---- geolocation handoff (operator-requested 2026-09-23) ----

// Called after loadConfig() resolves, near the bottom of this script --
// needs a real lastCfg.grid to compare against, which applyHashRoute()'s
// own #station branch (run at boot, before loadConfig()) doesn't have
// yet. A no-op on every ordinary page load, which never carries these params.
function handleGeoReturn() {
  var params = new URLSearchParams(location.search);
  var latStr = params.get('lat'), lonStr = params.get('lon');
  if (latStr == null || lonStr == null) return;
  history.replaceState(null, '', location.pathname + location.hash);
  var lat = parseFloat(latStr), lon = parseFloat(lonStr);
  if (!isFinite(lat) || !isFinite(lon)) return;

  // Compared at whatever precision the operator's own configured grid
  // already has -- a 4-character lastCfg.grid shouldn't provoke an
  // "update?" prompt every time just because GPS is naturally more precise
  // than 4 characters; only a real disagreement (or nothing configured at
  // all) should ask.
  var newGrid = latLonToGrid(lat, lon);
  var current = (lastCfg.grid || '').toUpperCase();
  var comparable = current.length === 4 ? newGrid.slice(0, 4).toUpperCase() : newGrid.toUpperCase();
  if (comparable === current) return;
  var prompt = current
    ? 'Your GPS location is grid ' + newGrid + ', but your station is set to ' + current + '. Update it?'
    : 'Set your station grid to ' + newGrid + ' (from GPS)?';
  if (confirm(prompt)) sheetPutLine('grid=' + newGrid, 'Setting grid from GPS…');
}

// ---- Settings › Spotting ----
// ===================== Spotting =====================
// docs/architecture/webapp.md (Spotting): what this page decodes goes to PSKReporter through the site's
// /pskr/report route while the station's switch is on (Station's pskr_report). Every page open on the
// station posts; the route makes them one report. pskr_report_core.js holds the spots and the timing.
var PSKR_POST_TIMEOUT_MS = 15000;
var pskrReporter;
function pskrStation() {
  return { on: lastCfg.pskr_report === '1', call: lastCfg.call || '', grid: lastCfg.grid || '', app: appServed };
}
function pskrTick() {
  var station = pskrStation();
  var post = pskrReporter.tick(station);
  renderPskrReportLine(station);
  if (post) post.then(function () { renderPskrReportLine(pskrStation()); });
}
function renderPskrReportLine(station) {
  var el = document.getElementById('pskrReportLine');
  var text = PskrReport.statusLine(station, pskrReporter.last(), pskrReporter.held(), Date.now());
  el.textContent = text;
  el.hidden = !text;
}

function init() {
  document.getElementById('view-settings').addEventListener('click', function (ev) {
    var row = ev.target.closest('button.navrow[data-page]');
    if (row) showSetPage(row.getAttribute('data-page'));
  });
  document.querySelectorAll('#view-settings .setback').forEach(function (b) {
    b.onclick = function () {
      var toOperate = setBackTo === 'operate';
      showSetPage(parentPage(setPage));
      if (toOperate) showView('operate');
    };
  });
  setInterval(function () { if (currentView === 'settings') renderSettingsMenu(); }, 1000);
  document.getElementById('helpShare').onclick = function () {
    if (shareMethod(navigator, window.isSecureContext) === 'sheet') {
      // A share the operator cancels rejects too; it needs no word.
      navigator.share(SHARE).catch(function () {});
      return;
    }
    if (copyText(SHARE.url)) showToast('Link copied: ' + SHARE.url, '', null, 4000, false);
    else failMsg('Could not copy. The link is ' + SHARE.url);
  };
  document.getElementById('helpSettings').onclick = downloadSettings;
  document.getElementById('helpVersions').onclick = copyVersions;
  document.getElementById('helpVersions').onkeydown = function (ev) {
    if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); copyVersions(); }
  };
}

// ---- Settings › Network: what the sidekick says of itself, from every config reply ----
// Settings > Network -- retired from status.html, same sk_* keys host_link.c
// now injects alongside the link-diagnostics counters above. Forget WiFi /
// Switch to AP only exist as backend routes in station mode (there is
// nothing to "forget" or "switch to" while the AP is already the thing
// that's up), so they're hidden rather than shown-and-erroring in AP mode --
// same reasoning covers netModeSwitch/netModeLink, one shown per mode.
function updateNetInfo(cfg) {
  var mode = cfg.sk_wifi_mode;
  document.getElementById('netMode').textContent =
    mode === 'ap' ? 'AP (offline)' : (mode === 'station' ? 'Station (joined)' : '—');
  document.getElementById('netName').textContent = cfg.sk_network_name || '—';
  document.getElementById('netIp').textContent = cfg.sk_ip || '—';
  document.getElementById('netVersion').textContent = FwUpdates.versionText(cfg.sk_fw_version) || '—';
  document.getElementById('netUptime').textContent = cfg.sk_uptime || '—';
  var fwNow = [cfg.sk_fw_version || '', cfg.host_fw_version || '', cfg.sk_proto | 0, cfg.host_proto | 0];
  UpdatesUi.noteFirmware(fwNow);
  document.getElementById('netHostVersion').textContent = FwUpdates.versionText(cfg.host_fw_version) || '—';
  document.getElementById('updInstalled').textContent = UpdatesUi.installedText(cfg);
  renderHelp(cfg);
  renderRadioKept(cfg);
  var isStation = mode === 'station';
  document.getElementById('netForget').hidden = !isStation;
  document.getElementById('netModeSwitch').hidden = !isStation;
  document.getElementById('netModeLink').hidden = isStation || !mode;
  updateApInfo(cfg);
  // Here, because this is what every reply reaches: one the main board answered goes through
  // applyOperateLive(), one it did not through applySidekickFacts(), and both end up here.
  noteServedApp(cfg);
}

// The AP's saved name fills the field once, so a poll never overwrites what the
// operator is typing. The password is never sent back; whether one is set is.
// The default name ends in this unit's MAC suffix (sk_ap_default), so it is the sidekick's to say,
// and the field's placeholder and the cards that say which network to join quote it from there.
var apSecured = false, apLoaded = false, apDefaultName = '';
function updateApInfo(cfg) {
  if (cfg.sk_ap_ssid === undefined) return;
  apSecured = cfg.sk_ap_secured === '1';
  if (cfg.sk_ap_default && cfg.sk_ap_default !== apDefaultName) {
    apDefaultName = cfg.sk_ap_default;
    document.getElementById('apSsid').placeholder = apDefaultName;
  }
  var pass = document.getElementById('apPass');
  pass.placeholder = apSecured ? 'set (hidden)' : 'empty = open';
  if (!apLoaded) {
    apLoaded = true;
    document.getElementById('apSsid').value = cfg.sk_ap_ssid;
  }
}

// The link test's and the network pages' handlers, and the token box filled from the stored token.
function initNetwork() {
  document.getElementById('linkTestRun').onclick = function () {
    var bytes = document.getElementById('linkTestBytes').value;
    var baud = document.getElementById('linkTestBaud').value;
    linkTestPost('rx ' + bytes + ' ' + baud);
  };

  document.getElementById('linkTestStop').onclick = function () { linkTestPost('stop'); };

  document.getElementById('netForget').onclick = function () {
    if (!confirm('Forget this network and restart into setup?')) return;
    netAction('/forget', 'Forgetting…', function () {
      document.getElementById('netMsg').textContent =
        'Forgotten. Restarting into setup — join the sidekick\u2019s own network.';
    });
  };

  document.getElementById('netModeSwitch').onclick = function () {
    if (!confirm("Switch to AP mode? Your phone will need to join the sidekick's own network afterward.")) return;
    netAction('/ap-mode', 'Switching…', function () {
      document.getElementById('netMsg').textContent =
        'Switching to AP mode — join the sidekick\u2019s own network.';
    });
  };

  onTapOnce(document.getElementById('apSave'), apSave);

  // An empty name and password are the defaults, so Reset sends exactly that.
  onTapOnce(document.getElementById('apReset'), function () {
    document.getElementById('apSsid').value = '';
    document.getElementById('apPass').value = '';
    return apSubmit('', '');
  });

  ['apSsid', 'apPass'].forEach(function (id) {
    var el = document.getElementById(id);
    el.addEventListener('input', function () { apDirty = true; });
    // The keyboard's check mark (Enter) saves too.
    el.addEventListener('keydown', function (e) {
      if (e.key !== 'Enter') return;
      e.preventDefault();
      apFire(apSave);
    });
    // The toolbar above the iOS keyboard (arrows and Done) sends no key: Done only blurs the field.
    // Once the dust settles, focus on the other field means the arrows; focus on nothing, after an
    // edit, means Done. Leaving for another control is left alone.
    el.addEventListener('blur', function () {
      apTrimFields();
      setTimeout(function () {
        if (!apDirty) return;
        var a = document.activeElement;
        if (a && a !== document.body) return;
        apFire(apSave);
      }, 80);
    });
  });

  onTapOnce(document.getElementById('tokSave'), tokSave);

  document.getElementById('tokInput').value = MicroFT8Pairing.getToken();

  // Factory reset: native confirm()s, as Forget, AP mode and the retune prompt use. It resets the
  // main board's settings and this sidekick's saved WiFi and pairing, and keeps the app, which the
  // sidekick's image carries (a bench push goes; docs/architecture/sidekick.md, Factory reset); the QSO logs on the main
  // board go only when the second prompt says so, since they cannot be recreated. The sidekick
  // asks the main board first and answers {ok:false, why} if it refuses (not linked, transmitting),
  // leaving both units as they were. On success it answers and then restarts, so a failed fetch
  // right after the 200 is the reset happening, not an error.
  document.getElementById('netFactory').onclick = async function () {
    var msg = document.getElementById('resetMsg');
    if (!MicroFT8Pairing.getToken()) {
      msg.textContent = 'Press the button on the sidekick first.';
      MicroFT8Pairing.needsReauth();
      return;
    }
    if (!confirm('Factory reset? This erases the saved WiFi and the pairing from the sidekick, which keeps ' +
                 'the app, and resets the main board\u2019s station settings (callsign, grid, bands) to defaults.')) return;
    var logs = confirm('Also delete all QSO logs on the main board? OK deletes them for good; ' +
                       'Cancel keeps them.');
    openResetWait('Resetting the main board and the sidekick\u2026');
    try {
      var r = await MicroFT8Pairing.authFetch('/factory-reset' + (logs ? '?logs=1' : ''), { method: 'POST' });
      if (r.status == 401) {
        document.getElementById('resetWait').hidden = true;
        MicroFT8Pairing.needsReauth();
        msg.textContent = 'Press the button on the sidekick';
        return;
      }
      if (!r.ok) {
        showResetError('The sidekick answered: ' + (await r.text()));
        return;
      }
      var j = null;
      try { j = await r.json(); } catch (e) { /* the reset can cut the body short */ }
      if (j && j.ok === false) {
        showResetError('Nothing was reset. ' + (j.why || 'The sidekick refused.'));
        return;
      }
      waitForSetupPage();
    } catch (e) {
      waitForSetupPage();
    }
  };
}

// The form's handlers, wired where the script held them, after the band chips'.
function initForm() {
  document.getElementById('grid').addEventListener('input', updateGridHint);

  document.getElementById('comment1').addEventListener('input', function () { updateCommentHint(); });
  document.getElementById('comment1').addEventListener('change', function () { commentCustom = false; });
  // Custom writes nothing by itself: it shows the text, the comment as it is, and the comment changes when that does.
  document.getElementById('comment_sel').onchange = function () {
    commentCustom = this.value === '*';
    if (commentCustom) {
      showCommentChoice();
      document.getElementById('comment1').focus();
      return;
    }
    sheetPutLine('comment1=' + COMMENT_STANDARD, 'Setting comment\u2026');
  };

  document.getElementById('actRefAddBtn').onclick = function () { addActRef(document.getElementById('actRefAdd')); };
  document.getElementById('refsSheetAddBtn').onclick = function () { addActRef(document.getElementById('refsSheetAdd')); };
  document.getElementById('refsSheetAdd').addEventListener('keydown', function (ev) {
    if (ev.key === 'Enter') { ev.preventDefault(); addActRef(this); }
  });
  document.getElementById('refsDone').onclick = closeRefsSheet;
  document.getElementById('refsSheet').addEventListener('click', function (ev) { if (ev.target === this) closeRefsSheet(); });
  document.addEventListener('keydown', function (ev) {
    if (ev.key === 'Escape' && !document.getElementById('refsSheet').hidden) closeRefsSheet();
  });

  // Other writes nothing by itself: it shows the field, and the CQ changes when a modifier is entered.
  document.getElementById('cq_mod_sel').onchange = function () {
    sheetCqOther = this.value === '*';
    if (sheetCqOther) {
      document.getElementById('cqModRow').hidden = false;
      document.getElementById('cq_mod').focus();
      return;
    }
    setCqMod(this.value);
  };

  // Refused here, in a toast, and by the main board (porta_host_config_set()): anything else is
  // not a message a CQ can carry.
  document.getElementById('cq_mod').onchange = function () {
    var v = this.value.trim().toUpperCase();
    if (!cqModOk(v)) {
      failMsg('Not a CQ modifier: "' + v + '". Use 1 to 4 letters, or 3 digits, e.g. HI or 123.');
      return;
    }
    setCqMod(v);
  };

  // Malformed input is refused client-side, in a toast -- station_parse() would otherwise
  // just silently keep the old grid (StationKey::Grid in
  // components/station/station.cpp) and report the write as ok anyway.
  document.getElementById('grid').onchange = function () {
    var v = this.value.trim();
    if (v && !gridFormatOk(v)) {
      failMsg('Not a valid grid: "' + v + '". A grid is 4, 6 or 8 characters, e.g. FN20 or FN20aa.');
      return;
    }
    setGrid(v);
  };

  holdRepeat(document.getElementById('sheetTriesDown'), function () { sheetTriesStep('tries', -1); });

  holdRepeat(document.getElementById('sheetTriesUp'), function () { sheetTriesStep('tries', 1); });

  holdRepeat(document.getElementById('sheetCqTriesDown'), function () { sheetTriesStep('cq_tries', -1); });

  holdRepeat(document.getElementById('sheetCqTriesUp'), function () { sheetTriesStep('cq_tries', 1); });

  document.getElementById('offset').onchange = function () {
    var v = this.value.trim();
    if (!/^\d+$/.test(v)) {  // a text field (Fields): only whole Hz are sent
      failMsg('Offset: whole Hz, such as 1500');
      this.value = String(lastCfg.offset || '');
      return;
    }
    sheetPutLine('offset=' + v, 'Setting TX offset…');
  };

  document.getElementById('offset_src').onchange = function () {
    sheetPutLine('offset_src=' + this.value, 'Setting offset source…');
  };

  // Settings has no Save button: each field writes its own key the moment it
  // changes (blur or Enter for text, a pick for a menu, a tick for a band), one
  // putConfigLine() PUT. A refusal shows its reason in
  // a toast and reloads the field to what the station still holds.
  // The sidekick's own network keeps its Save (its write restarts the AP).
  FIELDS.forEach(function (k) {
    document.getElementById(k).onchange = function () {
      var v = this.value;
      if (this.tagName === 'INPUT') v = v.trim();
      ConfigUi.putConfigLine(k + '=' + v, 'Setting ' + k.replace(/_/g, ' ') + '…', false)
        .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
    };
  });

  document.getElementById('amp').addEventListener('change', syncAmpDetail);
  // A refusal (a level over the firmware's cap, a radio that is no longer the HL2) reloads the control.
  document.getElementById('hl2_power_mw').onchange = function () {
    sheetPutLine('hl2_power_mw=' + this.value, 'Setting transmit power\u2026');
  };

  document.getElementById('bandList').addEventListener('change', function (e) {
    if (!e.target.classList.contains('bandactive')) return;
    var active = [];
    document.querySelectorAll('#bandList .bandactive').forEach(function (cb) {
      if (cb.checked) active.push(cb.getAttribute('data-n'));
    });
    ConfigUi.putConfigLine('active_bands=' + active.join(' '), 'Setting bands…', false)
      .catch(function (e2) { failMsg(String(e2 && e2.message ? e2.message : e2)); });
  });
}

// The grid-from-GPS button and Device's handlers, wired where the script held them, after the drawer's.
function initStation() {
  // geo_handoff.js leaves for geo.html only once the host answers, and returns
  // to #station with ?lat=&lon=, which handleGeoReturn() below reads.
  document.getElementById('gridLocateBtn').onclick = function () {
    // Its progress and its refusal go under the Grid field, beside the button that was tapped.
    MicroFT8Geo.handoff(location.origin + location.pathname + '#station',
      function (t) { document.getElementById('gridHint').textContent = t; },
      GEO_OFFLINE_TEXT);
  };

  document.getElementById('dist_unit').onchange = function () { setDistUnit(this.value); };

  // The station's, like the display switches: a write that does not land puts back what it holds.
  document.getElementById('pskr_report').onchange = function () {
    putStationPref('pskr_report=' + (this.value === '1' ? '1' : '0'), 'Setting PSKReporter…');
  };

  document.getElementById('theme_pref').onchange = function () { setTheme(this.value); };
}

// Spotting's reporter, made and ticking from where the script made it, after QRZ sync's init.
function initSpotting() {
  pskrReporter = PskrReport.create({
    now: Date.now,
    random: Math.random,
    online: function () { return navigator.onLine !== false; },
    post: async function (body) {
      var ac = new AbortController();
      var timer = setTimeout(function () { ac.abort(); }, PSKR_POST_TIMEOUT_MS);
      try {
        var r = await fetch(QrzUi.QRZ_RELAY + '/pskr/report', { method: 'POST', body: JSON.stringify(body), cache: 'no-store', signal: ac.signal });
        return await r.json();
      } finally {
        clearTimeout(timer);
      }
    }
  });

  setInterval(pskrTick, 10000);
}

return {
  openSettings: openSettings, showSetPage: showSetPage, renderSettingsMenu: renderSettingsMenu,
  openStationPage: openStationPage, openRefsSheet: openRefsSheet, actRefRowsHtml: actRefRowsHtml, setCqMod: setCqMod, setGrid: setGrid, locateGrid: locateGrid, gridFormatOk: gridFormatOk, renderHelp: renderHelp, loadLicences: loadLicences,
  // For webapp/tests/test_help.js and test_settings_menu.js.
  settingsMenuModel: settingsMenuModel, commentPreview: commentPreview, commentChoice: commentChoice, COMMENT_STANDARD: COMMENT_STANDARD, cqModOk: cqModOk, cqModChoice: cqModChoice,
  CQ_MOD_PRESETS: CQ_MOD_PRESETS,
  radioKeptText: radioKeptText, hl2PowerModel: hl2PowerModel, hl2PowerLowText: hl2PowerLowText, HL2_POWERS_MW: HL2_POWERS_MW, versionLines: versionLines, helpEmail: helpEmail, loadHelpSettings: loadHelpSettings, settingsReport: settingsReport,
  settingsFileName: settingsFileName, emailSettings: emailSettings, HELP_MAIL_MAX: HELP_MAIL_MAX, radioReportText: radioReportText, reflowLicence: reflowLicence,
  shareMethod: shareMethod, SHARE: SHARE,
  waitForSetupPage: waitForSetupPage, updateNetInfo: updateNetInfo, apDefaultName: function () { return apDefaultName; },
  setForm: setForm, parseActRefs: parseActRefs, handleGeoReturn: handleGeoReturn,
  pskrReporter: function () { return pskrReporter; },
  init: init, initNetwork: initNetwork, initForm: initForm, initStation: initStation, initSpotting: initSpotting
};
})();
