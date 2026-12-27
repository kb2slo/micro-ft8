#!/usr/bin/env node
// The callsign card's two lists read on as they are scrolled (docs/architecture/webapp.md, the callsign card),
// in one browser on a simulated station whose answers for one call are stood in for: 35 decodes heard and 25
// QSOs. Each list shows a page of ten in a box of its own with no button, reads the next page when its end is
// scrolled into sight and so on to its last row; the rest of the card stays in reach; a page that does not come
// says so on the line and a tap asks again; and on a wide screen the heard column is what scrolls.
'use strict';
const { run, check, until, sleep } = require('./harness');

const CALL = 'K9ZZZ';

run(async (st) => {
  const HEARD = 35, QSOS = 25, SI = Math.floor(Date.now() / 15000) - 4;
  const heardRows = [];
  for (let k = 0; k < HEARD; k++) heardRows.push({ s: 5000 - k, d: 1, x: 'CQ ' + CALL + ' EM12', snr: -5 - (k % 9), hz: 1500, dt: 0.1, cq: 1, wk: 0, si: SI - 2 * k, sl: 150, fq: 14074000 });
  const qsoRows = [];
  for (let k = 0; k < QSOS; k++) qsoRows.push({ id: 900 - k, date: '202612' + String(27 - k).padStart(2, '0'), time: '14:0' + (k % 10), band: '20m', call: CALL, rst_sent: -8, rst_rcvd: -3, grid: 'EM12', freq: '14.074', my_grid: 'EM10', mode: 'FT8' });
  const asked = { heard: [], qsos: [] };
  let failHeard = false;
  const json = (route, body) => route.fulfill({ status: 200, contentType: 'application/json', body: JSON.stringify(body) });
  const A = await st.browser('A', {
    route: async (ctx) => {
      await ctx.route(/\/api\/heard\?/, (route) => {
        const q = new URL(route.request().url()).searchParams;
        if (q.get('call') !== CALL) return route.continue();
        asked.heard.push(q.get('before') || '');
        if (failHeard) { failHeard = false; return json(route, { ok: false, why: 'busy' }); }
        const from = q.get('before') ? heardRows.findIndex((r) => r.s < +q.get('before')) : 0;
        const page = heardRows.slice(from, from + +q.get('take'));
        return json(route, { ok: true, decodes: page, total: HEARD, since: SI * 15 - 3600, more: from + page.length < HEARD ? 1 : 0,
          groups: [{ band: '20m', sl: 150, n: HEARD, first: SI * 15 - 1200, last: SI * 15, now: -5, median: -8, best: -5, hourly: [null, -8] }] });
      });
      await ctx.route(/\/api\/log\/entries\?/, (route) => {
        const q = new URL(route.request().url()).searchParams;
        if (q.get('call') !== CALL) return route.continue();
        asked.qsos.push(q.get('before') || '');
        const from = q.get('before') ? qsoRows.findIndex((r) => r.id === +q.get('before').split('.')[2]) + 1 : 0;
        return json(route, { ok: true, entries: qsoRows.slice(from, from + +q.get('take')), total: QSOS,
          summary: { first: '20261203', last: '20261227', days: 25, pairs_total: 1, pairs: [{ band: '20M', mode: 'FT8', n: QSOS }] } });
      });
    },
  });
  await A.setViewportSize({ width: 390, height: 844 });
  const n = (sel) => A.evaluate((s) => document.querySelectorAll(s).length, sel);
  const heard = () => n('#ciHeardRows .ci-hrow'), qsos = () => n('#ciQsoRows .ci-heard');
  const toEnd = (id) => A.evaluate((x) => { const l = document.getElementById(x); l.scrollTop = l.scrollHeight; }, id);
  const open = async () => {
    await A.evaluate(() => CallInfo.hide());
    asked.heard.length = asked.qsos.length = 0;
    await A.evaluate((c) => showCallInfo(c), CALL);
    await until(async () => (await heard()) >= 10 && (await qsos()) >= 10, 10000);
  };

  // ---- a phone ----
  await open();
  await sleep(800);
  check('each list opens on a page of ten and asks for no more by itself', (await heard()) === 10 && (await qsos()) === 10 &&
        asked.heard.length === 1 && asked.qsos.length === 1, { heard: await heard(), qsos: await qsos(), asked });
  check('there is no Show more button', await A.evaluate(() => !/Show more/.test(document.getElementById('callInfoBody').textContent)));
  check('each list scrolls in a box of its own', await A.evaluate(() => ['ciHeardRows', 'ciQsoRows'].every((id) => {
    const l = document.getElementById(id); return l.scrollHeight > l.clientHeight + 4 && l.clientHeight < innerHeight / 3;
  })));
  check('and the rows after the lists are still on the card, a scroll away, not behind them', await A.evaluate(() => {
    const card = document.getElementById('callInfoCard'), pota = document.getElementById('ciPotaSota');
    card.scrollTop = card.scrollHeight;
    const r = pota.getBoundingClientRect();
    card.scrollTop = 0;
    return r.top < innerHeight && r.height > 0;
  }));

  await A.evaluate(() => document.getElementById('ciHeardRows').scrollIntoView({ block: 'center' }));
  await toEnd('ciHeardRows');
  check('scrolled to its end, the heard list reads the next page from the last row',
        (await until(async () => (await heard()) === 20, 10000)) && asked.heard[1] === String(5000 - 9), { rows: await heard(), asked: asked.heard });
  check('one page for one scroll', asked.heard.length === 2, asked.heard);

  failHeard = true;
  await toEnd('ciHeardRows');
  check('a page that does not come says so on the line', await until(async () => /No reply from the station/.test(await A.textContent('#ciHeardMore').catch(() => '')), 10000));
  check('and the rows read stay', (await heard()) === 20);
  await A.click('#ciHeardMore');
  check('a tap on the line asks again', await until(async () => (await heard()) === 30, 10000), await heard());
  await toEnd('ciHeardRows');
  check('at the last row the list ends and the line goes', (await until(async () => (await heard()) === HEARD && !(await A.$('#ciHeardMore')), 10000)), await heard());
  const askedAtEnd = asked.heard.length;
  await toEnd('ciHeardRows');
  await sleep(500);
  check('and nothing more is asked for', asked.heard.length === askedAtEnd, asked.heard);

  await A.evaluate(() => document.getElementById('ciQsoRows').scrollIntoView({ block: 'center' }));
  check('the QSOs list did not move while the heard list read on', (await qsos()) === 10 && asked.qsos.length === 1, asked.qsos);
  await toEnd('ciQsoRows');
  check('the QSOs list reads on the same way', await until(async () => (await qsos()) === 20, 10000), await qsos());
  check('to its last QSO', await until(async () => { await toEnd('ciQsoRows'); return (await qsos()) === QSOS && !(await A.$('#ciQsoMore')); }, 10000), await qsos());

  // ---- a wide screen: the heard column is the box that scrolls ----
  await A.setViewportSize({ width: 1500, height: 700 });
  await open();
  // The column is taller than a page of ten: it reads on until it is full, then waits to be scrolled.
  let last = -1;
  await until(async () => { const r = await heard(); const same = r === last; last = r; if (!same) await sleep(700); return same; }, 15000);
  const wide = await A.evaluate(() => {
    const col = document.getElementById('ciHeard'), l = document.getElementById('ciHeardRows');
    return { colScrolls: col.scrollHeight > col.clientHeight + 4, listOwn: l.scrollHeight > l.clientHeight + 4 };
  });
  check('wide, the heard column scrolls and the list in it has no box of its own', wide.colScrolls && !wide.listOwn, wide);
  check('it reads pages until the column is full, and then no more', last >= 10 && last < HEARD && last % 10 === 0, { rows: last, asked: asked.heard });
  check('scrolling the column to its end reads on to the last row', await until(async () => {
    await A.evaluate(() => { const c = document.getElementById('ciHeard'); c.scrollTop = c.scrollHeight; });
    return (await heard()) === HEARD;
  }, 10000), await heard());
});
