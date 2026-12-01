// The Settings tab's pages (docs/architecture/webapp.md, Settings), moving here page by page from app.html's
// script (ROADMAP row k3qe): so far the menu and its pages' navigation, Settings › Help & about, the link test,
// and Network: what the sidekick says of itself, the actions, the sidekick's own network, the pairing token and
// factory reset.
//
// How this file sits beside app.html (docs/architecture/webapp.md, Build: The script by area): it needs
// app_name.js (SHARE reads APP_NAME as the file loads), updates.js and bands.js, and uses app.html's own
// globals (lastCfg, showView(), fmtRadioFirmware(), showToast(), failMsg() and others) when called, never
// while loading. Loading it only defines, so webapp/tests/test_help.js and test_settings_menu.js run its
// functions under node with no page. app.html calls init() once, where its script held the menu's handlers
// and timer, and Help's; and initNetwork() once, where it held the network pages' handlers, which ran later.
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
    msg.textContent = 'Press the pairing button first.';
    MicroFT8Pairing.needsReauth();
    return;
  }
  try {
    var r = await MicroFT8Pairing.authFetch('/api/link-test', { method: 'POST', body: body });
    if (r.status == 401) {
      MicroFT8Pairing.needsReauth();
      msg.textContent = 'Press the pairing button';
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
    document.getElementById('netMsg').textContent = 'Press the pairing button first.';
    MicroFT8Pairing.needsReauth();
    return;
  }
  document.getElementById('netMsg').textContent = busyMsg;
  try {
    var r = await MicroFT8Pairing.authFetch(path, { method: 'POST' });
    if (r.status == 401) {
      MicroFT8Pairing.needsReauth();
      document.getElementById('netMsg').textContent = 'Press the pairing button';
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
    msg.textContent = 'Press the pairing button first.';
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
      msg.textContent = 'Press the pairing button';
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
      msg.textContent = 'Press the pairing button first.';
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
        msg.textContent = 'Press the pairing button';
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

return {
  openSettings: openSettings, showSetPage: showSetPage, renderSettingsMenu: renderSettingsMenu,
  openStationPage: openStationPage, renderHelp: renderHelp, loadLicences: loadLicences,
  // For webapp/tests/test_help.js and test_settings_menu.js.
  settingsMenuModel: settingsMenuModel,
  versionLines: versionLines, helpEmail: helpEmail, radioReportText: radioReportText, reflowLicence: reflowLicence,
  shareMethod: shareMethod, SHARE: SHARE,
  waitForSetupPage: waitForSetupPage, updateNetInfo: updateNetInfo, apDefaultName: function () { return apDefaultName; },
  init: init, initNetwork: initNetwork
};
})();
