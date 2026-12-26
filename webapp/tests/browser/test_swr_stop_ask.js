#!/usr/bin/env node
// The tap that starts the station again after a high-SWR stop is asked for (docs/architecture/webapp.md, The radio
// bar), in one browser on a simulated station. The simulator's radio never trips, so the stop is put into the
// page's own count of trips, as two tripped transmissions leave it, and held there: the bar then reads Stopped; a tap on a
// replyable decode asks, and No sends nothing to the station; Yes sends the reply; and Call CQ asks the same way.
'use strict';
const { run, check, until, CYCLE_MS } = require('./harness');

run(async (st) => {
  const A = await st.browser('A');
  await A.evaluate(() => showView('operate'));
  const asked = [];
  let answer = false;
  A.on('dialog', async (d) => { asked.push(d.message()); if (answer) await d.accept(); else await d.dismiss(); });
  const sent = [];
  A.on('request', (r) => { const m = /\/api\/(queue\/reply|cq)$/.exec(r.url()); if (m && r.method() === 'POST') sent.push(m[1]); });

  // The scenario's own transmissions go out whole, and one that does ends the count (noteTxHud()), as it should: the
  // page's counting is stopped for this test, so the stop put in stands while the scenario's QSO runs.
  await A.evaluate(() => { noteTxHud = function () {}; });
  const stop = () => A.evaluate(() => { swrTrack.count = 2; swrTrack.latched = true; swrTrack.acked = false; renderRadioBar(); });
  // A tap on the newest row that replies: its signal report, not a callsign link.
  const tapRow = () => A.evaluate(() => {
    renderDecodesNow();
    const row = document.querySelector('#opDecodeRows .drow.tap');
    if (!row) return '';
    row.querySelector('.dsnr').click();
    return row.dataset.id;
  });

  await until(() => A.evaluate(() => !!document.querySelector('#opDecodeRows .drow.tap')), CYCLE_MS);
  await stop();
  const barMain = () => A.evaluate(() => document.getElementById('rbMain').textContent);
  check('the bar reads Stopped', !!(await until(async () => /^Stopped: high SWR/.test(await barMain()), CYCLE_MS)), await barMain());

  // No: nothing is sent.
  const first = await until(tapRow, CYCLE_MS);
  check('a row that replies was tapped', !!first);
  await until(() => asked.length >= 1, 3000);
  check('the tap is asked for', asked.length === 1 && /stopped on high SWR/.test(asked[0] || ''), asked);
  await A.waitForTimeout(600);
  check('No sends nothing to the station', sent.length === 0, sent);

  // Yes: the reply goes, and the next tap is not asked.
  answer = true;
  const second = await until(tapRow, CYCLE_MS);
  check('tapped again', !!second);
  await until(() => sent.indexOf('queue/reply') >= 0, 5000);
  check('Yes sends the reply', asked.length === 2 && sent.indexOf('queue/reply') >= 0, [asked.length, sent]);

  // Call CQ after a new stop: asked, and No calls nothing.
  await stop();
  answer = false;
  const before = sent.length;
  const cq = await A.evaluate(() => {
    const b = ['cqCallFt8', 'cqCallFt4', 'cqCallBtn'].map((id) => document.getElementById(id)).filter((e) => e && !e.hidden && !e.disabled)[0];
    if (!b || b.id === 'cqCallBtn') return b ? b.id : '';
    b.click();
    return b.id;
  });
  check('a Call CQ button is offered', cq === 'cqCallFt8' || cq === 'cqCallFt4', cq);
  await until(() => asked.length >= 3, 3000);
  await A.waitForTimeout(600);
  check('Call CQ is asked for, and No calls nothing', asked.length === 3 && sent.length === before, [asked.length, sent]);
});
