// The Settings tab's pages (docs/architecture/webapp.md, Settings), moving here page by page from app.html's
// script (ROADMAP row k3qe): so far the menu and its pages' navigation, and Settings › Help & about.
//
// How this file sits beside app.html (docs/architecture/webapp.md, Build: The script by area): it needs
// app_name.js (SHARE reads APP_NAME as the file loads), updates.js and bands.js, and uses app.html's own
// globals (lastCfg, showView(), fmtRadioFirmware(), showToast(), failMsg() and others) when called, never
// while loading. Loading it only defines, so webapp/tests/test_help.js and test_settings_menu.js run its
// functions under node with no page; app.html calls init() once, where its script held the menu's handlers
// and timer, the first of the pages' handlers.
//
// Plain global, like callinfo.js: no module system. Not strict, as app.html's script is not.
var SettingsUi = (function () {

// ---- Settings (the fourth tab) ----
function openSettings() { ToolsUi.closePskrList(); showView('settings'); }

// Settings is a menu and one page per group (webapp.md, Settings): one of them shows at a time.
// A page opened from the menu comes in from the right; the menu comes back from the left. Focus
// goes to the page's title, and on the way back to the row that opened it, so a keyboard or
// VoiceOver is not left on a control that is gone.
var setPage = 'root';
var setBackTo = ''; // 'operate' while the Station page was opened from Operate
function showSetPage(name, backTo) {
  var from = setPage;
  setBackTo = name === 'station' && backTo === 'operate' ? 'operate' : '';
  document.querySelector('#setp-station .setback').textContent = setBackTo ? '\u2039 Operate' : '\u2039 Settings';
  if (!document.querySelector('#view-settings .setpage[data-page="' + name + '"]')) name = 'root';
  setPage = name;
  document.querySelectorAll('#view-settings .setpage').forEach(function (p) {
    p.hidden = p.getAttribute('data-page') !== name;
  });
  var root = document.getElementById('setRoot');
  root.classList.toggle('back', name === 'root' && from !== 'root');
  renderSettingsMenu();
  if (name === from) return;
  var page = document.getElementById('setp-' + name);
  // Back to the page that holds the row it came from (the menu, or Help & about for Licences).
  var back = name === 'root' ? root : page.getAttribute('data-page') === parentPage(from) ? page : null;
  if (back) {
    var row = back.querySelector('.navrow[data-page="' + from + '"]');
    if (row) { row.focus({ preventScroll: true }); return; }
    if (name === 'root') return;
  }
  if (name === 'licences') SettingsUi.loadLicences();
  page.querySelector('.setbody').scrollTop = 0;
  page.querySelector('h2').focus({ preventScroll: true });
}
// A page under another names it (data-parent), and its Back returns there.
function parentPage(name) {
  var p = document.getElementById('setp-' + name);
  return (p && p.getAttribute('data-parent')) || 'root';
}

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
                       : row('Not paired · press the sidekick\'s button', 'amber', '!');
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
  Object.keys(m).forEach(function (page) {
    var rowEl = document.querySelector('#setRoot .navrow[data-page="' + page + '"]');
    if (!rowEl) return;
    var cls = 'navrow' + (m[page].tone ? ' t-' + m[page].tone : '');
    if (rowEl.className !== cls) rowEl.className = cls;
    var text = rowEl.querySelector('.navtext'), glyph = rowEl.querySelector('.glyph');
    if (text.textContent !== m[page].text) text.textContent = m[page].text;
    if (glyph.textContent !== m[page].glyph) glyph.textContent = m[page].glyph;
  });
  // Help & about: the phone's internet, as the update check found it. The links need it, the versions do not.
  document.getElementById('helpOffline').hidden = !UpdatesUi.fwManifestErr();
  var ps = document.getElementById('pairState');
  var pt = paired() ? 'Paired' : 'Not paired · press the sidekick\'s button';
  if (ps.textContent !== pt) ps.textContent = pt;
}

// ---- Settings › Station, from Operate ----
// The CQ row's gear and text and the radio drawer's Station > open Settings on its Station page
// (webapp.md, Settings › Station). Its Back then reads Operate and returns there.
function openStationPage() { ToolsUi.closePskrList(); showView('settings'); showSetPage('station', 'operate'); }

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
function helpEmail(versions, radio) {
  var lines = versionLines(versions);
  var body = 'What happened:\n\n\nWhen, and how often:\n\n\nInstalled versions:\n' + (lines || '(not known)') +
    '\n\nRadio and its firmware: ' + (radio || '(not known)') + '\n';
  return 'mailto:' + HELP_EMAIL + '?subject=' + encodeURIComponent(APP_NAME + ': ') + '&body=' + encodeURIComponent(body);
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
  var mail = helpEmail(versions, radio);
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
  document.getElementById('helpVersions').onclick = copyVersions;
  document.getElementById('helpVersions').onkeydown = function (ev) {
    if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); copyVersions(); }
  };
}

return {
  openSettings: openSettings, showSetPage: showSetPage, renderSettingsMenu: renderSettingsMenu,
  openStationPage: openStationPage, renderHelp: renderHelp, loadLicences: loadLicences,
  // For webapp/tests/test_help.js and test_settings_menu.js.
  settingsMenuModel: settingsMenuModel,
  versionLines: versionLines, helpEmail: helpEmail, radioReportText: radioReportText, reflowLicence: reflowLicence,
  shareMethod: shareMethod, SHARE: SHARE,
  init: init
};
})();
