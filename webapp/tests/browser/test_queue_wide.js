#!/usr/bin/env node
// The queue's use of the window's width (docs/architecture/webapp.md, Operate's pinned regions), in one browser
// on a simulated station: with a pane open beside the decodes the queue's rows lie in columns across the whole
// window, in order left to right then down, the CQ row and the radio bar staying under the decodes; rows past
// two lines are counted in "+N more"; and with no pane, and on a phone, the queue is one column as before.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const A = await st.browser('A');
  // The simulated station's own queue is kept off the page, so the queue below is the only one.
  await A.evaluate(() => {
    const apply = applyEvent;
    applyEvent = (e) => { if (e.d !== 2) apply(e); };
    rebuildQueueOrderFromEvents = () => {};
  });
  const fill = (n) => A.evaluate((count) => {
    queue = {}; queueOrder = [];
    for (let i = 0; i < count; i++) {
      queue[9001 + i] = { dxcall: 'K' + i + 'AAA', state: i % 5, tries_sent: 1, try_limit: 4, lastSeenMs: Date.now() + 1e12 };
      queueOrder.push(String(9001 + i));
    }
    renderQueue();
  }, n);
  const rows = () => A.evaluate(() => {
    const b = (el) => { const r = el.getBoundingClientRect(); return { l: Math.round(r.left), r: Math.round(r.right), t: Math.round(r.top), b: Math.round(r.bottom) }; };
    const box = b(document.getElementById('opQueueRows'));
    const all = [...document.querySelectorAll('#opQueueRows .qrow')].map((el) => Object.assign(b(el), { call: el.querySelector('.call').textContent }));
    const tops = [...new Set(all.map((r) => r.t))].sort((x, y) => x - y);
    return { w: innerWidth, box, all, perLine: all.filter((r) => r.t === tops[0]).length, lines: tops.length,
             inView: all.filter((r) => (r.t + r.b) / 2 < box.b).length,
             cq: b(document.getElementById('opCqRow')), bar: b(document.getElementById('opRadioBar')),
             more: document.getElementById('opQueueBelow').hidden ? '' : document.getElementById('opQueueBelow').textContent };
  });

  // ---- a wide window, the map beside the decodes ----
  await A.setViewportSize({ width: 1700, height: 800 });
  await A.click('#paneAdd');
  await A.click('#panePop [data-pane-new=map]');
  await until(() => A.evaluate(() => document.body.classList.contains('pside')), 5000);
  await fill(5);
  let q = await rows();
  check('beside a pane the queue takes the window\'s width', q.box.r - q.box.l > q.w - 60, q.box);
  check('its rows lie several to a line, in order left to right then down',
        q.perLine >= 3 && q.all.slice(0, q.perLine).every((r, i, a) => r.t === a[0].t && (!i || r.l > a[i - 1].r)) &&
        q.all[q.perLine].t > q.all[0].t && q.all[q.perLine].l === q.all[0].l &&
        q.all.map((r) => r.call).join() === 'K0AAA,K1AAA,K2AAA,K3AAA,K4AAA', q.all);
  check('five stations all show, where one column showed two', q.inView === 5 && q.more === '', q);
  check('the CQ row and the radio bar stay under the decodes', q.cq.r < q.w / 2 && q.bar.r < q.w / 2 && q.cq.l === q.all[0].l, { cq: q.cq, bar: q.bar });
  check('a row\'s cancel is inside its own column', await A.evaluate(() => [...document.querySelectorAll('#opQueueRows .qrow')].every((el) => {
    const r = el.getBoundingClientRect(), c = el.querySelector('.qcancel').getBoundingClientRect();
    return c.right <= r.right + 1 && c.left >= r.left;
  })));

  await fill(2 * q.perLine + 3);
  await until(async () => (await rows()).more !== '', 5000);
  q = await rows();
  check('rows past two lines scroll, and are counted', q.inView === 2 * q.perLine && /^\+3 more/.test(q.more), { inView: q.inView, more: q.more, perLine: q.perLine });

  // ---- no pane: the dock is as wide as the decodes, and the queue with it ----
  await fill(3);
  await A.click('#paneMapClose');
  await until(() => A.evaluate(() => !document.body.classList.contains('pside')), 5000);
  q = await rows();
  check('with no pane the queue is no wider than the dock\'s other rows', Math.abs(q.box.r - q.cq.r) < 2 && Math.abs(q.box.l - q.cq.l) < 2, { box: q.box, cq: q.cq });

  // ---- a phone ----
  await A.setViewportSize({ width: 390, height: 800 });
  await fill(3);
  await until(async () => (await rows()).more !== '', 5000);
  q = await rows();
  check('a phone keeps one column: two rows show and the third is counted',
        q.perLine === 1 && q.inView === 2 && /^\+1 more/.test(q.more) && q.all[0].r - q.all[0].l > q.w * 0.8, q);
});
