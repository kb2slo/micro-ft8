#!/usr/bin/env node
// The callsign card's heard section reads the station's heard ring (row c5r3; docs/architecture/webapp.md, the
// callsign card), in a browser on one simulated station: once the simulator has decoded its partner, the card
// for that call lists those decodes newest first with a line and a trend for the band and mode, a page at a time;
// a page opened after the decodes went by still shows them; and a call never heard says none.
'use strict';
const { run, check, until, sleep } = require('./harness');

const PARTNER = 'N6HAN';  // host_mock/test_qso.json: the station the simulator decodes and works

run(async (st) => {
  const heard = async () => (await (await fetch(st.origin + '/api/heard?take=1&call=' + PARTNER)).json()).total;
  check('the simulator decodes its partner', await until(async () => (await heard()) >= 3, 60000), await heard());

  // Opened after the decodes went by: nothing of them is in this page's own decode list's past.
  const A = await st.browser('A');
  await A.setViewportSize({ width: 375, height: 812 });  // a phone, where a row used to wrap
  await A.evaluate((c) => showCallInfo(c), PARTNER);
  const read = await until(async () => /Heard \(\d+\) · since \d{2}:\d{2}z/.test(await A.textContent('#ciHeard')), 10000);
  const card = await A.textContent('#ciHeard');
  check('the card reads what the station heard of the call', read, card);
  check('with a line for the band and mode', /20m FT8 ×\d+ · [^·]+ · [-+]?\d+ dB now, median [-+]?\d+, best [-+]?\d+/.test(card), card);
  // The trend needs two hours with decodes, which a run of a few minutes never has (test_callinfo_heard.js draws it).
  check('no trend from one hour', !(await A.$('#ciHeard svg.ci-spark')));
  check('and the decodes themselves, under their band and mode', /20m FT8/.test(await A.textContent('#ciHeardRows .ci-hband')) &&
    /^\d+[smhd]( \d+[smh])?[-+]?\d+[A-Z<].*N6HAN/.test(await A.textContent('#ciHeardRows .ci-hrow')), card);
  // Each decode on one line at a phone's width (maintainer, 2026-11-28).
  const lines = await A.evaluate(() => Array.from(document.querySelectorAll('#ciHeardRows .ci-hrow')).map((el) => {
    const lh = parseFloat(getComputedStyle(el).fontSize) * 1.6;
    return el.getBoundingClientRect().height < lh * 1.5;
  }));
  check('each decode on one line', lines.length > 0 && lines.every(Boolean), lines);
  check('its UTC time and offset in the tooltip, not the row', await A.evaluate(() => {
    const r = document.querySelector('#ciHeardRows .ci-hrow');
    return r.children.length === 3 && / Hz · /.test(r.title) && /^\d{2}:\d{2}:\d{2}z · /.test(r.title);
  }));

  // The grid row above it: this page never saw the partner's grid arrive, and the station did.
  const sent = await A.evaluate(async (c) => {
    const j = await (await fetch('/api/heard?take=10&call=' + c)).json();
    return CallInfo.heardGrid(c, j.decodes);
  }, PARTNER);
  check('the partner sent its grid among the newest ten heard', /^[A-R]{2}\d{2}$/.test(sent), sent);
  await A.evaluate(() => CallInfo.hide());
  await A.evaluate(() => localStorage.removeItem('microft8_callsign_grids_v1'));
  await A.evaluate((c) => showCallInfo(c), PARTNER);
  const gridRow = await until(async () => (await A.textContent('#ciGrid')).includes(sent), 10000);
  check('the card takes the grid from what the station heard', gridRow, await A.textContent('#ciGrid'));
  check('and keeps it for the decode rows', (await A.evaluate((c) => CallInfo.cachedGrid(c), PARTNER)) === sent);
  check('the country row follows it', await until(async () => !/No grid square cached/.test(await A.textContent('#ciCountry')), 10000),
    await A.textContent('#ciCountry'));
  await until(async () => /Heard \(\d+\)/.test(await A.textContent('#ciHeard')), 10000);

  // The count the card itself drew, not the station's now: the script's QSO goes on, so the station can have heard one
  // more by the time it is asked (rows 3 of 4 in one run on a busy runner, 2026-12-21).
  const total = +(/Heard \((\d+)\)/.exec(await A.textContent('#ciHeard')) || [])[1];
  const rows = async () => A.evaluate(() => document.querySelectorAll('#ciHeardRows .ci-hrow').length);
  // The list reads on as it is scrolled, with no button: a page of ten in a box of its own, the next when its
  // end is scrolled into sight, and so on to the last row.
  if (total > 10) {
    await sleep(600);
    check('a page of ten, and no more until the list is scrolled', (await rows()) === 10, await rows());
    check('the list scrolls in a box of its own, the rest of the card under it in reach', await A.evaluate(() => {
      const l = document.getElementById('ciHeardRows'), c = document.getElementById('ciCountry');
      return l.scrollHeight > l.clientHeight + 4 && c.getBoundingClientRect().top < innerHeight;
    }));
    check('no Show more button', await A.evaluate(() => !/Show more/.test(document.getElementById('ciHeard').textContent)));
    const toEnd = () => A.evaluate(() => { const l = document.getElementById('ciHeardRows'); l.scrollTop = l.scrollHeight; });
    await toEnd();
    check('scrolled to its end, it reads the next page from the last row', await until(async () => (await rows()) === Math.min(total, 20), 10000), await rows());
    check('and on to the last row, where the line that says more is coming goes',
          await until(async () => { await toEnd(); return (await rows()) === total && !(await A.$('#ciHeardMore')); }, 20000), { rows: await rows(), total });
  } else {
    check('every decode on one page', (await rows()) === total, { rows: await rows(), total });
    check('no line saying more is coming', !(await A.$('#ciHeardMore')));
  }
  const ages = await A.evaluate(() => Array.from(document.querySelectorAll('#ciHeardRows .ci-hrow .hage')).map((e) => +e.getAttribute('data-ts')));
  check('newest first', ages.every((t, i) => i === 0 || ages[i - 1] >= t), ages);

  await A.evaluate(() => CallInfo.hide());
  await A.evaluate(() => showCallInfo('DL1AA'));
  const none = await until(async () => /No decodes from this callsign/.test(await A.textContent('#ciHeard')), 10000);
  check('a call never heard: none', none, await A.textContent('#ciHeard'));
});
