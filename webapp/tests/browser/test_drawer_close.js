#!/usr/bin/env node
// The open drawer's bar while the station transmits (docs/architecture/webapp.md, The drawer), in one browser
// 320 px wide on a simulated station running its scenario's QSO: open, the bar shows no label, so nothing that
// closes it sits where Stop will; once Stop shows, the chevron is where it was along the bar and Stop is clear of
// it; and a tap on the chevron while keyed closes the drawer and stops nothing. Along the bar, since the bar
// itself rides up and down with the dock's height.
//
// At real time (--scale 1): a transmission lasts its 12.6 s, so it is on the air to be looked at and tapped during.
'use strict';
const { run, check, until, CYCLE_MS } = require('./harness');

const bar = (p) => p.evaluate(() => {
  const box = (e) => { const r = e.getBoundingClientRect(); return { x: r.left, y: r.top, w: r.width, h: r.height }; };
  const label = document.getElementById('rbLabel'), stop = document.getElementById('rbStop');
  const sub = document.getElementById('rbSub');
  return { open: document.getElementById('opRadioBar').classList.contains('open'),
           labelShown: !label.hidden && box(label).w > 0, labelText: label.textContent,
           stopShown: !stop.hidden, stop: box(stop), chevron: box(document.getElementById('rbChevron')),
           subFits: sub.scrollWidth <= sub.clientWidth };
});
const same = (a, b) => Math.abs(a.x - b.x) < 0.5 && Math.abs(a.w - b.w) < 0.5;

run(async (st) => {
  const A = await st.browser('A');
  await A.setViewportSize({ width: 320, height: 640 });
  await A.evaluate(() => showView('operate'));

  // Closed and idle, the bar has its label; open, none.
  const shut = await until(async () => { const b = await bar(A); return !b.open && !b.stopShown && b.labelShown ? b : null; }, CYCLE_MS * 2);
  check('closed and idle, the bar shows its label', !!shut, await bar(A));
  const idle = await until(async () => {
    const b = await bar(A);
    if (b.stopShown) return null;
    if (!b.open) { await A.evaluate(() => { if (document.getElementById('rbStop').hidden) { setDrawerOpen(true); renderRadioBar(); } }); return null; }
    return b;
  }, CYCLE_MS * 2);
  check('the drawer opens with nothing on the air', !!idle, await bar(A));
  if (!idle) return;
  check('open, the bar shows no label: nothing reads Close', !idle.labelShown && idle.labelText !== 'Close', idle);
  check('and its second line has all its room', idle.subFits, idle);

  // The scenario transmits: Stop shows, and the chevron has not moved along the bar.
  const keyed = await until(async () => { const b = await bar(A); return b.stopShown ? b : null; }, 75000);
  check('the station transmits and Stop shows', !!keyed, await bar(A));
  if (!keyed) return;
  check('still no label', keyed.open && !keyed.labelShown, keyed);
  check('the chevron is where it was along the bar', same(keyed.chevron, idle.chevron), [idle.chevron, keyed.chevron]);
  check('and Stop is clear of it', keyed.stop.w >= 44 && keyed.stop.x >= keyed.chevron.x + keyed.chevron.w, keyed);

  // A tap on the chevron while keyed: the drawer closes and nothing is asked to stop.
  let cancels = 0;
  A.on('request', (r) => { if (/\/api\/(tx|queue)\/cancel/.test(r.url())) cancels++; });
  const tapped = await until(async () => {
    const b = await bar(A);
    if (!b.stopShown || !b.open) return null;  // between transmissions: wait for the next
    await A.mouse.click(b.chevron.x + b.chevron.w / 2, b.chevron.y + b.chevron.h / 2);
    return b;
  }, CYCLE_MS * 2);
  check('the chevron was tapped while a transmission was on the air', !!tapped);
  const closed = await until(async () => { const b = await bar(A); return !b.open ? b : null; }, 5000);
  check('the tap closes the drawer', !!closed, await bar(A));
  check('and stops nothing', cancels === 0, cancels);
}, { scale: 1 });
