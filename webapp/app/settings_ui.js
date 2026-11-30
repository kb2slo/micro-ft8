// The Settings tab's pages (docs/architecture/webapp.md, Settings), moving here page by page from app.html's
// script (ROADMAP row k3qe): so far Settings › Help & about.
//
// How this file sits beside app.html (docs/architecture/webapp.md, Build: The script by area): it needs
// updates.js, and uses app.html's own globals (APP_NAME, fmtRadioFirmware(), showToast(), failMsg()) when
// called, never while loading. Loading it only defines, so webapp/tests/test_help.js runs its functions under
// node with no page; app.html calls init() once, where its script held these handlers.
//
// Plain global, like callinfo.js: no module system. Not strict, as app.html's script is not.
var SettingsUi = (function () {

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
  renderHelp: renderHelp, loadLicences: loadLicences,
  // For webapp/tests/test_help.js.
  versionLines: versionLines, helpEmail: helpEmail, radioReportText: radioReportText, reflowLicence: reflowLicence,
  shareMethod: shareMethod, SHARE: SHARE,
  init: init
};
})();
