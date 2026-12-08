#!/usr/bin/env node
// Settings › Help & about (docs/architecture/webapp.md), in one browser on a simulated station: Versions
// shows what the station says it runs, the email carries those same lines and the station's settings, the settings download as a file with the QRZ key masked in both, a note says the links need
// internet when the update check found none, Share copies the site's address and a tap on Versions copies them, Licences is read from the
// app as it ships (licences.json) and a row opens its text, and Back from Licences returns to Help & about.
// node webapp/tests/test_help.js holds the link's rules; this holds the wiring.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const A = await st.browser('A');
  await A.settings('about');
  const cfg = await st.station();

  const shown = await until(async () => {
    const v = await A.textContent('#netVersion');
    return v && v !== '—' ? v : null;
  }, 10000);
  check('Versions shows the sidekick\'s version', !!shown && shown.includes(String(cfg.sk_fw_version || '').split('+').pop().slice(0, 7)),
    [shown, cfg.sk_fw_version]);

  check('one GitHub link, to its choice of a report or a feature',
    (await A.getAttribute('#helpGithub', 'href')) === 'https://github.com/kb2slo/micro-ft8/issues/new/choose');
  const mail = await A.getAttribute('#helpEmail', 'href');
  check('Email is to the project\'s address, with the versions in the body',
    mail.startsWith('mailto:micro-ft8@kalikstein.com?') && decodeURIComponent(mail).includes('Sidekick and app: ' + shown), mail);

  // The harness answers the site with 404s, so the update check finds no internet, as on the sidekick's own network.
  check('with no internet, a note says the links need it', !!(await until(() => A.evaluate(() => !document.getElementById('helpOffline').hidden), 5000)));

  // Share, as on plain HTTP: no share sheet, so the link is copied and a toast says so. The harness serves
  // the app on 127.0.0.1, which a browser counts as secure, so the sheet is taken away to stand in for HTTP.
  await A.context().grantPermissions(['clipboard-read', 'clipboard-write']);
  await A.evaluate(() => { delete Navigator.prototype.share; });
  await A.click('#helpShare');
  const copied = await A.evaluate(() => navigator.clipboard.readText());
  check('Share copies the site\'s address', copied === 'https://micro-ft8.kalikstein.com/', copied);
  check('and a toast says so', (await A.textContent('#opToastText')) === 'Link copied: https://micro-ft8.kalikstein.com/',
    await A.textContent('#opToastText'));

  await A.click('#helpVersions');
  const versionsCopied = await A.evaluate(() => navigator.clipboard.readText());
  check('a tap on Versions copies them', versionsCopied.startsWith('Sidekick and app: ' + shown), versionsCopied);
  check('and a toast says so', (await A.textContent('#opToastText')) === 'Versions copied');

  // The station's settings: the download and the email both carry the file the station sends, and neither
  // carries the QRZ key, which the station masks before it leaves the main board.
  const KEY = 'ABCD-1234-EF56-7890';
  await st.put('qrz_key=' + KEY + '\ncomment1=bench\n');
  const open = await (await fetch(st.origin + '/api/station.json')).text();
  check('the open read of the settings file does not carry the key', !open.includes(KEY) && open.includes('xxxxxxxxxxxxxxx7890'), open.slice(0, 200));
  const [download] = await Promise.all([A.waitForEvent('download'), A.click('#helpSettings')]);
  const saved = require('fs').readFileSync(await download.path(), 'utf8');
  const report = JSON.parse(saved);
  check('the download is named for the call and the day', /^micro-ft8-[a-z0-9-]+-\d{8}\.json$/.test(download.suggestedFilename()), download.suggestedFilename());
  check('it is the station\'s file', report.app === 'micro-FT8' && report.station.call === cfg.call && report.station.comment1 === 'bench'
    && !!report.radios.qmx, saved.slice(0, 300));
  check('with the versions as the page shows them', report.report.versions['Sidekick and app'] === shown, report.report);
  check('and without the key', !saved.includes(KEY) && report.station.qrz_key === 'xxxxxxxxxxxxxxx7890', report.station.qrz_key);
  const mail2 = decodeURIComponent(await until(async () => {
    const m = await A.getAttribute('#helpEmail', 'href');
    return decodeURIComponent(m).includes('"comment1":"bench"') ? m : null;
  }, 5000) || '');
  check('the email carries the settings', mail2.includes('Station settings:\n{"app":"micro-FT8"') && mail2.includes('"call":"' + cfg.call + '"'), mail2.slice(-400));
  check('and not the key', !mail2.includes(KEY) && mail2.includes('xxxxxxxxxxxxxxx7890'));

  await A.click('#setp-about button.navrow[data-page=licences]');
  const rows = await until(async () => {
    const n = await A.evaluate(() => document.querySelectorAll('#licList .licitem').length);
    return n > 5 ? n : null;
  }, 10000);
  check('Licences lists the projects from licences.json', !!rows, rows);
  check('Mini-FT8 is first', (await A.textContent('#licList .licitem summary b')) === 'Mini-FT8');
  await A.click('#licList .licitem summary');
  // The text goes in on the details' toggle event, which fires after the tap.
  const text = await until(() => A.evaluate(() => (document.querySelector('#licList .licitem pre') || {}).textContent || ''), 3000) || '';
  check('a tap opens its text', /Permission is hereby granted/.test(text), text.slice(0, 80));

  await A.click('#setp-licences .setback');
  check('Back from Licences returns to Help & about', await A.evaluate(() => !document.getElementById('setp-about').hidden
    && document.getElementById('setp-licences').hidden));
  await A.click('#setp-about .setback');
  check('and Back again to the menu', await A.evaluate(() => !document.getElementById('setRoot').hidden));
});
