#!/usr/bin/env node
// Sheets close by a drag down from their header (docs/architecture/webapp.md, Sheets close by a drag), on a
// phone with a finger, against a simulated station: the callsign card and the radio drawer each show a grabber,
// follow the finger, close when let go past a third of their height or on a flick, and go back short of that; a
// drag that starts in the body, or on a button in the header, is not one; a tap on the card's grabber closes it;
// and the wide screen's dialog has no grabber.
'use strict';
const { run, check, until, sleep } = require('./harness');

const PARTNER = 'N6HAN';

run(async (st) => {
  const A = await st.browser('A', { context: { hasTouch: true, isMobile: true } });
  await A.setViewportSize({ width: 390, height: 844 });
  const cdp = await A.context().newCDPSession(A);
  // `t`, seconds, is the time the page reads on the event: given, a gesture's speed is the test's and not the machine's.
  const touch = (type, x, y, t) => cdp.send('Input.dispatchTouchEvent', Object.assign({ type, touchPoints: type === 'touchEnd' ? [] : [{ x, y }] }, t === undefined ? {} : { timestamp: t }));
  // A finger down at (x, y0), moved to y1 in `steps` moves `ms` apart, then lifted (or held, for a look mid-drag).
  const drag = async (x, y0, y1, o) => {
    o = Object.assign({ steps: 8, ms: 30, lift: true }, o);
    await touch('touchStart', x, y0);
    for (let i = 1; i <= o.steps; i++) { await sleep(o.ms); await touch('touchMove', x, y0 + (y1 - y0) * i / o.steps); }
    if (o.lift) await touch('touchEnd');
  };
  const at = (sel) => A.evaluate((s) => { const r = document.querySelector(s).getBoundingClientRect(); return { x: r.left + r.width / 2, y: r.top + r.height / 2, t: r.top, h: r.height }; }, sel);

  // ---------------- the callsign card ----------------
  const cardOpen = () => A.evaluate(() => !document.getElementById('callInfoModal').hidden);
  const openCard = async () => {
    await A.evaluate((c) => showCallInfo(c), PARTNER);
    await until(async () => /Heard|No decodes/.test(await A.textContent('#ciHeard')) && !/reading/.test(await A.textContent('#ciHeard')), 15000);
    // The card grows upward as its rows fill in: still for 300 ms before anything on it is aimed at.
    let was = -1;
    await until(async () => { const t = (await at('#callInfoCard')).t; const same = t === was; was = t; if (!same) await sleep(300); return same; }, 10000);
  };
  const rest = () => until(() => A.evaluate(() => { const c = document.getElementById('callInfoCard'); return !c.style.transform && !c.style.transition; }), 3000);
  await openCard();
  check('the card on a phone has a grabber at its top', await A.evaluate(() => {
    const g = document.getElementById('callInfoGrab'), c = document.getElementById('callInfoCard');
    const r = g.getBoundingClientRect();
    return getComputedStyle(g).display !== 'none' && r.height >= 20 && Math.abs(r.top - c.getBoundingClientRect().top) < 3;
  }));

  let head = await at('#callInfoCallName');
  const card0 = await at('#callInfoCard');
  await drag(head.x, head.y, head.y + 60, { lift: false, ms: 60 });
  const followed = await until(async () => Math.abs(((await at('#callInfoCard')).t - card0.t) - 60) < 4, 2000);
  check('the card follows the finger', followed, { was: card0.t, now: (await at('#callInfoCard')).t });
  check('and the backdrop clears as it goes', await A.evaluate(() => { const o = parseFloat(document.getElementById('callInfoBackdrop').style.opacity); return o > 0.5 && o < 1; }));
  await sleep(200);   // held still: let go with no speed
  await touch('touchEnd');
  check('let go short of a third of its height, it goes back', (await rest()) && (await cardOpen()) && Math.abs((await at('#callInfoCard')).t - card0.t) < 2);

  const row = await at('#ciGrid');
  await drag(row.x, row.y, row.y + 300);
  await sleep(300);
  check('a drag that starts in the body is not one: the card stays', (await cardOpen()) && !(await A.evaluate(() => document.getElementById('callInfoCard').style.transform)));

  const x = await at('#callInfoClose');
  await drag(x.x, x.y, x.y + 300);
  await sleep(300);
  check('nor one that starts on the close button', await cardOpen());

  head = await at('#callInfoCallName');
  await drag(head.x, head.y, head.y + Math.ceil(card0.h / 3) + 30, { ms: 60 });
  check('dragged past a third of its height and let go, the card closes', await until(async () => !(await cardOpen()), 3000));
  check('and is left as it was for the next opening', await rest());

  await openCard();
  head = await at('#callInfoCallName');
  // 70 px in 48 ms by the events' own times, however long this machine takes to send them.
  const t0 = Date.now() / 1000;
  await touch('touchStart', head.x, head.y, t0);
  for (let i = 1; i <= 4; i++) await touch('touchMove', head.x, head.y + 70 * i / 4, t0 + i * 0.012);
  await touch('touchEnd', 0, 0, t0 + 0.06);
  check('a flick down closes it', await until(async () => !(await cardOpen()), 3000));

  await openCard();
  const grab = await at('#callInfoGrab');
  await A.touchscreen.tap(grab.x, grab.y);
  check('a tap on the grabber closes it', await until(async () => !(await cardOpen()), 3000));

  await openCard();
  const g2 = await at('#callInfoGrab');
  await drag(g2.x, g2.y, g2.y + Math.ceil(card0.h / 3) + 30, { ms: 60 });
  check('a drag on the grabber closes it too', await until(async () => !(await cardOpen()), 3000));

  // ---------------- the radio drawer ----------------
  const drawerIs = () => A.evaluate(() => drawerOpen && document.getElementById('opDrawer').classList.contains('open'));
  const drawerH = () => A.evaluate(() => document.querySelector('#opDrawer .drawerclip').getBoundingClientRect().height);
  const openDrawer = async () => {
    if (!(await drawerIs())) await A.evaluate(() => setDrawerOpen(true));
    await until(async () => (await drawerH()) > 100 && Math.abs((await drawerH()) - await A.evaluate(() => document.querySelector('#opDrawer .drawerbody').offsetHeight)) < 2, 5000);
    // Opening asks the radio for its state, and the drawer's VFO line comes with the answer: waited for, and
    // the drawer then still for half a second, before it is measured.
    await until(() => A.evaluate(() => document.getElementById('opVfoLine').getBoundingClientRect().height > 0), 15000);
    let was = -1;
    await until(async () => { const h = await drawerH(); const same = h === was; was = h; if (!same) await sleep(500); return same; }, 10000);
  };
  await openDrawer();
  check('the open drawer\'s bar has a grabber', await A.evaluate(() => {
    const s = getComputedStyle(document.getElementById('opRadioBar'), '::before');
    return s.content !== 'none' && parseFloat(s.width) > 20;
  }));
  // What the drawer holds changes as the station does, so its height is read against its own body's each time:
  // how much of the body is hidden, in px.
  const hid = () => A.evaluate(() => document.querySelector('#opDrawer .drawerbody').offsetHeight -
    document.querySelector('#opDrawer .drawerclip').getBoundingClientRect().height);
  const full = await A.evaluate(() => document.querySelector('#opDrawer .drawerbody').offsetHeight);
  let bar = await at('#rbLines');
  await drag(bar.x, bar.y, bar.y + 80, { lift: false, ms: 60 });
  check('the drawer shrinks by as much as the finger has gone down', await until(async () => Math.abs((await hid()) - 80) < 6, 2000), await hid());
  await sleep(200);
  await touch('touchEnd');
  check('let go short of a third, it opens again, and the bar\'s tap is not taken for one',
        (await until(async () => Math.abs(await hid()) < 2, 3000)) && (await drawerIs()), await hid());

  // Stop keeps its own press: a drag that starts on it moves nothing. Stop shows only while the station
  // transmits, so it is shown here by hand, and the bar held from redrawing while it is dragged from.
  await A.evaluate(() => {
    window.__bar = renderRadioBar; renderRadioBar = () => {};
    const b = document.getElementById('rbStop'); b.hidden = false; b.disabled = false;
  });
  const stop = await at('#rbStop');
  await drag(stop.x, stop.y, stop.y + 200);
  await sleep(300);
  check('a drag that starts on Stop is not one', (await drawerIs()) && Math.abs(await hid()) < 2, await hid());
  await A.evaluate(() => { renderRadioBar = window.__bar; renderRadioBar(); });

  const chip = await at('#opBandGrid');
  await drag(chip.x, chip.y, chip.y + 200);
  await sleep(300);
  check('nor one that starts in the drawer\'s body', await drawerIs());

  bar = await at('#rbLines');
  await drag(bar.x, bar.y, bar.y + Math.ceil(full / 3) + 40, { ms: 60 });
  check('dragged past a third and let go, the drawer closes', await until(async () => !(await drawerIs()) && (await drawerH()) < 2, 3000), await drawerH());
  check('and leaves nothing set on it', await until(() => A.evaluate(() => { const d = document.getElementById('opDrawer'); return !d.style.gridTemplateRows && !d.style.transition; }), 3000));
  bar = await at('#rbLines');
  await drag(bar.x, bar.y, bar.y + 200);
  await sleep(300);
  check('a drag down on the closed bar does nothing', !(await drawerIs()));
  await A.touchscreen.tap(bar.x, bar.y);
  check('and a tap still opens it', await until(drawerIs, 3000));

  // ---------------- a wide screen: a dialog, not a sheet ----------------
  await A.evaluate(() => setDrawerOpen(false));
  await A.setViewportSize({ width: 1500, height: 900 });
  await openCard();
  check('the wide screen\'s dialog has no grabber', await A.evaluate(() => getComputedStyle(document.getElementById('callInfoGrab')).display === 'none'));
  head = await at('#callInfoCallName');
  await drag(head.x, head.y, head.y + 400, { ms: 40 });
  await sleep(300);
  check('and a drag on its header does not move or close it', (await cardOpen()) && !(await A.evaluate(() => document.getElementById('callInfoCard').style.transform)));
});
