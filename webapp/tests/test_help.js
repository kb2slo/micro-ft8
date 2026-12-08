#!/usr/bin/env node
// Settings › Help & about (docs/architecture/webapp.md): runs settings_ui.js's own helpEmail(), settingsReport(), settingsFileName(), emailSettings(),
// radioReportText() and reflowLicence(), and updates_ui.js's installedText(), each file loaded whole. The email carries the versions under the
// bug-report form's own questions; and licences.json, which tools/licences.py writes, holds a text for
// every item.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const root = path.join(__dirname, '..', '..');

const box = { FwUpdates: { versionText: (v) => (v ? 'v(' + v + ')' : '') }, APP_NAME: 'micro-FT8' };
vm.createContext(box);
// fmtRadioFirmware() is the radio state's: op_radio.js, loaded whole.
vm.runInContext(fs.readFileSync(path.join(root, 'webapp', 'app', 'op_radio.js'), 'utf8'), box);
['settings_ui.js', 'updates_ui.js'].forEach((f) => vm.runInContext(fs.readFileSync(path.join(root, 'webapp', 'app', f), 'utf8'), box));
const { versionLines, helpEmail, radioReportText, reflowLicence, shareMethod } = box.SettingsUi;
const { installedText } = box.UpdatesUi;

let failed = 0;
function check(name, fn) {
  try { fn(); console.log('PASS  ' + name); } catch (e) { failed++; console.log('FAIL  ' + name + '\n      ' + e.message); }
}

const versions = [['Sidekick and app', 'b1464 (33631f7)'], ['Main board firmware', 'b1464 (33631f7)'], ['App, pushed from the bench', '']];

check('the email carries the same versions and the radio', () => {
  const m = helpEmail(versions, 'HL2 gateware 74.2');
  assert(m.startsWith('mailto:micro-ft8@kalikstein.com?'), m);
  const p = new URLSearchParams(m.split('?')[1]);
  assert.strictEqual(p.get('subject'), 'micro-FT8: ');
  assert(p.get('body').includes('Installed versions:\nSidekick and app: b1464 (33631f7)\nMain board firmware: b1464 (33631f7)\n'), p.get('body'));
  assert(p.get('body').includes('Radio and its firmware: HL2 gateware 74.2'), p.get('body'));
  const form = fs.readFileSync(path.join(root, '.github', 'ISSUE_TEMPLATE', 'bug_report.yml'), 'utf8');
  ['What happened', 'When, and how often', 'Installed versions', 'Radio and its firmware'].forEach((q) =>
    assert(form.includes('label: ' + q), 'the bug-report form no longer asks: ' + q));
});

check('the versions as copied: a line each, the ones not known left out', () => {
  assert.strictEqual(versionLines(versions.concat([['Radio and its firmware', 'QMX 1_04_010']])),
    'Sidekick and app: b1464 (33631f7)\nMain board firmware: b1464 (33631f7)\nRadio and its firmware: QMX 1_04_010');
});

check('a version not known is left out of the email', () => {
  const p = new URLSearchParams(helpEmail([['Sidekick and app', '']], '').split('?')[1]);
  assert(p.get('body').includes('Installed versions:\n(not known)'), p.get('body'));
});

check('the radio as a report names it', () => {
  // A QMX's VN; answer names its model (1_04_010QMX, read on the bench 2026-11-25): not "QMX 1_04_010QMX".
  assert.strictEqual(radioReportText('QMX', { radio: 1, radio_fw: '1_04_010QMX' }), '1.04.010 (QMX)');
  assert.strictEqual(radioReportText('QMX', { radio: 1, radio_fw: '1_04_010' }), 'QMX 1.04.010');
  assert.strictEqual(radioReportText('HL2', { radio: 6, hl2_gw: '74.2' }), 'HL2 gateware 74.2');
  assert.strictEqual(radioReportText('QMX', { radio: 1 }), 'QMX');
});

check('Software update\'s one Installed line: the station\'s version, or each board\'s while they differ', () => {
  assert.strictEqual(installedText({ sk_fw_version: 'a', host_fw_version: 'a' }), 'v(a)');
  assert.strictEqual(installedText({ sk_fw_version: 'a', host_fw_version: 'b' }), 'Sidekick v(a) · Main board v(b)');
  assert.strictEqual(installedText({ sk_fw_version: 'a' }), 'v(a)');
  assert.strictEqual(installedText({}), '—');
});

check('a licence text is rewrapped, its paragraphs and list items kept', () => {
  assert.strictEqual(reflowLicence('Permission is\ngranted.\n\n1. One\nline.\n2. Two\n   indented'),
    'Permission is granted.\n\n1. One line.\n2. Two\n   indented');
});

check('Share: the phone\'s share sheet only where the page may open it, else a copy', () => {
  const share = { share: () => Promise.resolve() };
  assert.strictEqual(shareMethod(share, true), 'sheet');
  assert.strictEqual(shareMethod(share, false), 'copy', 'plain HTTP, as the sidekick serves the app');
  assert.strictEqual(shareMethod({}, true), 'copy', 'a browser with no share sheet');
  assert.strictEqual(shareMethod(Object.assign({ canShare: () => false }, share), true), 'copy');
  assert.strictEqual(box.SettingsUi.SHARE.url, 'https://micro-ft8.kalikstein.com/', 'the site, never the station');
});

check('licences.json: every item has its text, and Mini-FT8 comes first', () => {
  const d = JSON.parse(fs.readFileSync(path.join(root, 'webapp', 'app', 'licences.json'), 'utf8'));
  assert.strictEqual(d.items[0].name, 'Mini-FT8');
  d.items.forEach((it) => {
    assert(d.texts[it.text] && d.texts[it.text].length > 200, 'no text for ' + it.name);
    assert(it.where.length, 'nowhere for ' + it.name);
  });
  assert.deepStrictEqual(Object.keys(d.texts).filter((k) => !d.items.some((it) => it.text === k)), [], 'a text no item uses');
});

// The station's settings file, as the main board sends it: two radios, the QRZ key already masked.
const file = {
  app: 'micro-FT8', format: 1, written_by: 'b1545 (eff1bb6)',
  station: { call: 'PJ4/KB2SLO', grid: 'EM10cg', radio: 'qmx', qrz_key: 'xxxxxxxxxxxxxxx98BF' },
  radios: {
    qmx: { band_sel: '20m', active_bands: '40 20', bands: { '20m': [{ mode: 'FT8', dial_khz: 14074, listen: true }] } },
    hl2: { band_sel: '10m', active_bands: '10', bands: {} },
  },
};
const { settingsReport, settingsFileName, emailSettings, HELP_MAIL_MAX } = box.SettingsUi;
const when = new Date(Date.UTC(2026, 11, 7, 3, 4, 5, 678));

check('the download is the station\'s file with the versions and the time added after the app', () => {
  const r = settingsReport(file, versions, 'QMX 1.04.010', when);
  assert.deepStrictEqual(Object.keys(r), ['app', 'report', 'format', 'written_by', 'station', 'radios']);
  assert.deepStrictEqual(JSON.parse(JSON.stringify(r.report)), {
    generated: '2026-12-07T03:04:05Z',
    versions: { 'Sidekick and app': 'b1464 (33631f7)', 'Main board firmware': 'b1464 (33631f7)' },
    radio: 'QMX 1.04.010',
  });
  assert.strictEqual(r.radios, file.radios, 'every radio\'s section');
  assert.strictEqual(r.station.qrz_key, 'xxxxxxxxxxxxxxx98BF', 'the key as the station masked it');
  assert.strictEqual(file.report, undefined, 'the file read is not changed');
});

check('the download is named for the call and the UTC day', () => {
  assert.strictEqual(settingsFileName(file, when), 'micro-ft8-pj4-kb2slo-20261207.json');
  assert.strictEqual(settingsFileName({ station: {} }, when), 'micro-ft8-20261207.json');
});

check('the email carries the shared settings and the section of the radio in use, not the others', () => {
  const e = JSON.parse(JSON.stringify(emailSettings(file)));
  assert.deepStrictEqual(Object.keys(e.radios), ['qmx']);
  assert.deepStrictEqual(e.station, file.station);
  assert.strictEqual(e.app, 'micro-FT8');
  // Once a radio has said who it is, the file names it.
  const named = Object.assign({}, file, { last_radio: { qmx: 'qmx:0123-ABCD', hl2: 'hl2' } });
  named.radios = Object.assign({ 'qmx:0123-ABCD': { band_sel: '40m' } }, file.radios);
  assert.deepStrictEqual(Object.keys(emailSettings(named).radios), ['qmx:0123-ABCD']);
  const body = new URLSearchParams(helpEmail(versions, 'QMX', file).split('?')[1]).get('body');
  const at = body.indexOf('Station settings:\n');
  assert(at > 0, body);
  assert.deepStrictEqual(JSON.parse(body.slice(at + 'Station settings:\n'.length)), e);
  assert(!body.includes('"hl2"'), 'the other radio is left out');
});

check('with no file read, or one too long for a link, the email asks for the download instead', () => {
  const ask = 'attach the file from Settings › Help & about › Download station settings';
  [undefined, null, {}, { ok: false, why: 'no reply from host' }, 'text'].forEach((f) => {
    const body = new URLSearchParams(helpEmail(versions, 'QMX', f).split('?')[1]).get('body');
    assert(body.includes('Station settings:\n(not read from the station: ' + ask + ')'), body);
  });
  const big = JSON.parse(JSON.stringify(file));
  big.station.comment1 = 'x'.repeat(HELP_MAIL_MAX);
  const link = helpEmail(versions, 'QMX', big);
  assert(link.length <= HELP_MAIL_MAX, 'the link stays under the limit: ' + link.length);
  assert(new URLSearchParams(link.split('?')[1]).get('body').includes('Station settings:\n(too long for an email: ' + ask + ')'));
  assert(helpEmail(versions, 'QMX', file).length <= HELP_MAIL_MAX);
});

if (failed) { console.log(failed + ' failed'); process.exit(1); }
console.log('all passed');
