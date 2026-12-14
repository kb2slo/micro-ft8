#!/usr/bin/env node
// Settings › Software update › Release notes (docs/architecture/webapp.md), on a simulated station: the page
// lists every release the stable manifest carries, newest first, each closed and saying the day it was
// released, a tap opens one in place, the release the main board runs is marked, Back returns to Software update, and with no internet
// the page says the notes cannot be read. node webapp/tests/test_updates.js holds the list's rules; this
// holds the wiring.
'use strict';
const { run, check, until } = require('./harness');

const STABLE = {
  channel: 'stable', version: '0.3.0+abc1234', commit: 'abc1234', build: 1400,
  notes: [
    { version: '0.3.0', date: '20261206', new: ['FT4 CQ.'], changed: [], removed: ['Field Day.'] },
    { version: '0.2.0', new: [], changed: ['Tries count per message.'], removed: [] },
  ],
};

run(async (st) => {
  const A = await st.browser('A', {
    route: (ctx) => ctx.route('https://micro-ft8.kalikstein.com/download/manifest-stable.json',
      (r) => r.fulfill({ contentType: 'application/json', body: JSON.stringify(STABLE) })),
  });
  await A.settings('update');
  await A.click('#setp-update button.navrow[data-page=notes]');
  const rows = await until(async () => {
    const v = await A.evaluate(() => Array.from(document.querySelectorAll('#relList .relitem summary b')).map((b) => b.textContent));
    return v.length ? v : null;
  }, 10000);
  check('Release notes lists every release, newest first', JSON.stringify(rows) === '["0.3.0","0.2.0"]', rows);
  const open = () => A.evaluate(() => Array.from(document.querySelectorAll('#relList .relitem')).map((d) => d.open));
  check('every release starts closed', JSON.stringify(await open()) === '[false,false]', await open());
  const heads = await A.evaluate(() => Array.from(document.querySelectorAll('#relList .relitem summary')).map((s) => s.innerText.trim()));
  check('a row says the day its release was cut, and one with no day only its number',
    JSON.stringify(heads) === JSON.stringify(['0.3.0\n6 Dec 2026', '0.2.0']), heads);
  await A.click('#relList .relitem:nth-child(1) summary');
  check('a tap opens a release in place', JSON.stringify(await open()) === '[true,false]', await open());
  const first = await A.evaluate(() => document.querySelector('#relList .relitem').innerText);
  check('with its lines under New and Removed, and no empty Changed',
    /New\s+FT4 CQ\.\s+Removed\s+Field Day\./i.test(first) && !/Changed/i.test(first), first);
  check('no message when there are notes', (await A.textContent('#relMsg')) === '');

  await A.click('#relList .relitem:nth-child(2) summary');
  check('and another beside it', JSON.stringify(await open()) === '[true,true]', await open());
  check('and its line shows', await A.evaluate(() => {
    const li = document.querySelector('#relList .relitem:nth-child(2) li');
    return !!li && li.textContent === 'Tries count per message.' && li.getBoundingClientRect().height > 0;
  }));

  // The release the main board runs is marked, from the version the station reports.
  await A.click('#setp-notes .setback');
  check('Back from Release notes returns to Software update', await A.evaluate(() => !document.getElementById('setp-update').hidden
    && document.getElementById('setp-notes').hidden));
  await A.click('#setp-update button.navrow[data-page=notes]');
  // In one turn of the page, so the station's next config reply cannot put its own version back between.
  const marks = await A.evaluate(async () => {
    UpdatesUi.noteFirmware(['0.2.0+abc1234', '0.2.0+abc1234', 1, 1]);
    await UpdatesUi.loadNotes();
    return Array.from(document.querySelectorAll('#relList .relitem summary')).map((s) => s.textContent);
  });
  check('the release the station runs says so', JSON.stringify(marks) === '["0.3.06 Dec 2026","0.2.0This station runs it"]', marks);

  // No internet: the harness answers the site with 404s, so no manifest is read.
  const B = await st.browser('B');
  await B.settings('notes');
  const msg = await until(async () => {
    const t = await B.textContent('#relMsg');
    return t && t !== 'Loading…' ? t : null;
  }, 10000);
  check('with no internet the page says the notes cannot be read',
    msg === 'Release notes cannot be read from here: this phone has no internet on this network.', msg);
  check('and lists nothing', (await B.evaluate(() => document.querySelectorAll('#relList .relitem').length)) === 0);
});
