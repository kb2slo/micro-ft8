#!/usr/bin/env node
// The QSOs beside Operate's decodes (docs/architecture/webapp.md, Operate's panes), in one browser on a simulated
// station whose log holds a QSO. The plus offers QSOs; the pane holds the QSOs tab's own list, to the right of the
// column, without its toolbar or QRZ row; opened while the log does not answer it says so, and the list comes by
// the page's own timer with Operate still showing; a call in it opens its card; the QSOs tab has the list while it
// shows and the pane has it back; it is one column wide, and with a map too the two sit in the order they were
// added, the map with the rest; the menu opens under the plus tapped; Close QSOs ends it; a screen too narrow folds it away and brings it back; a reload forgets it.
'use strict';
const { run, check, until } = require('./harness');

const state = (p) => p.evaluate(() => {
  const vis = (id) => { const e = document.getElementById(id); return !!e && !e.hidden && e.getClientRects().length > 0; };
  const box = (id) => { const r = document.getElementById(id).getBoundingClientRect(); return [Math.round(r.left), Math.round(r.right)]; };
  const body = document.getElementById('logBody');
  return {
    add: vis('paneAdd'), addQso: vis('paneAddQso'), addMap: vis('paneAddMap'), qso: vis('opQsoPane'), map: vis('opMapPane'),
    listIn: body.closest('#opQsoPane') ? 'pane' : body.closest('#view-log') ? 'tab' : '?',
    lastInTab: document.getElementById('view-log').lastElementChild === body,
    rows: document.querySelectorAll('#logList .frow').length,
    text: document.getElementById('logList').textContent.slice(0, 60),
    decodes: box('opDecodes'), qsoBox: box('opQsoPane'), mapBox: box('opMapPane'), width: innerWidth,
    rem: parseFloat(getComputedStyle(document.documentElement).fontSize),
  };
});
const menu = (p) => p.evaluate(() => [...document.querySelectorAll('#panePop [data-pane-new]')].map((b) => b.querySelector('b').textContent).join());

run(async (st) => {
  const total = async () => (await (await fetch(st.origin + '/api/log/entries?take=1')).json()).total;
  check('the simulator logs its QSO', await until(async () => (await total()) >= 1, 60000), await total());

  let away = true;   // the station's log does not answer
  const A = await st.browser('A', {
    clock: true,
    route: (ctx) => ctx.route(st.origin + '/api/log/entries**', (r) => (away ? r.abort() : r.fallback())),
  });
  const is = async (name, want, ms) => {
    let s;
    const ok = await until(async () => { s = await state(A); return want(s); }, ms || 8000);
    check(name, ok, s);
  };
  await A.setViewportSize({ width: 1500, height: 800 });
  await A.evaluate(() => showView('operate'));
  await is('a wide screen: a plus, and the list in its tab', (s) => s.add && !s.qso && s.listIn === 'tab');

  // ---- the pane ----
  await A.click('#paneAdd');
  const popAt = () => A.evaluate(() => { const r = document.getElementById('panePop').getBoundingClientRect(); return [Math.round(r.left), Math.round(r.top), Math.round(r.right)]; });
  const home = await popAt();
  check('the plus offers QSOs', (await menu(A)) === 'Decodes,QSOs,Map', await menu(A));
  await A.click('#panePop [data-pane-new=qsos]');
  await is('QSOs opens the list beside the column, with the plus in its strip',
    (s) => s.qso && s.listIn === 'pane' && !s.add && s.addQso && !s.map && s.qsoBox[0] >= s.decodes[1] - 1 && Math.abs((s.qsoBox[1] - s.qsoBox[0]) - 27 * s.rem) <= 2);
  check('the tab\u2019s toolbar and QRZ row stay on the tab', await A.evaluate(() =>
    ['logToolbar', 'qrzLine'].every((id) => !!document.getElementById(id).closest('#view-log') && !document.getElementById(id).closest('#opQsoPane'))));
  await is('opened with no reply, it says so', (s) => /no reply from sidekick/.test(s.text) && !s.rows, 10000);

  // ---- it follows the log by itself, on Operate ----
  away = false;
  await until(async () => !(await A.evaluate(() => LogUi.logLoading())), 10000);
  await A.clock.fastForward(9000);
  await is('the log answers: the list comes by itself, Operate still showing', (s) => s.rows >= 1 && s.listIn === 'pane', 10000);
  check('Operate never left', (await A.evaluate(() => currentView)) === 'operate');
  check('under its summary line', await until(async () => /^1 QSO \u00b7 /.test((await A.textContent('#logSummary')) || ''), 10000),
    await A.textContent('#logSummary'));
  check('the row is inside the pane, and seen', await A.evaluate(() => {
    const r = document.querySelector('#logList .frow').getBoundingClientRect(), p = document.getElementById('paneQsoBox').getBoundingClientRect();
    return r.width > 0 && r.left >= p.left && r.right <= p.right && r.top >= p.top && r.bottom <= p.bottom;
  }));

  // ---- a call in it opens its card ----
  const call = await A.textContent('#logList .frow .callink');
  await A.click('#logList .frow .callink');
  check('a call in the pane opens its card', await until(() => A.evaluate((c) => {
    const m = document.getElementById('callInfoModal');
    return !!m && !m.hidden && m.textContent.indexOf(c) >= 0;
  }, call), 8000), call);
  await A.evaluate(() => CallInfo.hide());

  // ---- one list: the tab has it while it shows ----
  await A.evaluate(() => showView('log'));
  await is('the QSOs tab has the list, under its toolbar and QRZ row', (s) => s.listIn === 'tab' && s.lastInTab && !s.qso && s.rows >= 1);
  await A.evaluate(() => showView('operate'));
  await is('and Operate has it back', (s) => s.listIn === 'pane' && s.qso && s.rows >= 1);

  // ---- with a map: the QSOs keep a column, the map has the rest ----
  await A.click('#paneAddQso');
  check('the menu opens under the plus that was tapped', await A.evaluate(() => {
    const p = document.getElementById('panePop').getBoundingClientRect(), b = document.getElementById('paneAddQso').getBoundingClientRect();
    return Math.abs(p.left - b.left) <= 1 && p.top >= b.bottom && p.top - b.bottom <= 10;
  }), await popAt());
  check('the plus now offers Decodes and Map', (await menu(A)) === 'Decodes,Map', await menu(A));
  await A.click('#panePop [data-pane-new=map]');
  await is('the map opens past the QSOs, which keep one column', (s) => s.map && s.qso &&
    Math.abs((s.qsoBox[1] - s.qsoBox[0]) - 27 * s.rem) <= 2 && Math.abs(s.mapBox[0] - s.qsoBox[1]) <= 2 && s.mapBox[1] === s.width - s.decodes[0]);
  await is('three panes on a screen that fits three: no plus', (s) => !s.add && !s.addQso && !s.addMap);

  // ---- Close QSOs ----
  await A.click('#paneQsoClose');
  await is('Close QSOs: the list is the tab\u2019s, and the map has the room', (s) => !s.qso && s.listIn === 'tab' && s.lastInTab && s.map &&
    Math.abs(s.mapBox[0] - s.decodes[1]) <= 20);
  // ---- the other order: the map next to the column, the QSOs at the right ----
  await A.click('#paneAddMap');
  check('under the map\u2019s plus too', await A.evaluate(() => {
    const p = document.getElementById('panePop').getBoundingClientRect(), b = document.getElementById('paneAddMap').getBoundingClientRect();
    return Math.abs(p.left - b.left) <= 1 && p.top >= b.bottom && p.top - b.bottom <= 10;
  }), await popAt());
  await A.click('#panePop [data-pane-new=qsos]');
  await is('added after the map, the QSOs are at the right and the map between', (s) => s.map && s.qso && s.listIn === 'pane' &&
    Math.abs(s.mapBox[0] - s.decodes[1]) <= 20 && Math.abs(s.mapBox[1] - s.qsoBox[0]) <= 2 &&
    Math.abs((s.qsoBox[1] - s.qsoBox[0]) - 27 * s.rem) <= 2 && s.qsoBox[1] === s.width - s.decodes[0]);
  await A.click('#paneQsoClose');
  await A.click('#paneMapClose');
  await is('both closed: one column and the plus', (s) => !s.map && !s.qso && s.add);
  await A.click('#paneAdd');
  check('the plus beside the column opens the menu in its own place', JSON.stringify(await popAt()) === JSON.stringify(home), [home, await popAt()]);
  await A.click('#panePop [data-pane-cancel]');

  // ---- narrowed and widened ----
  await A.click('#paneAdd');
  await A.click('#panePop [data-pane-new=qsos]');
  await is('opened again', (s) => s.qso && s.listIn === 'pane' && s.rows >= 1);
  await A.setViewportSize({ width: 390, height: 780 });
  await is('a phone\u2019s width: no pane, and the list in its tab', (s) => !s.qso && s.listIn === 'tab' && !s.add);
  await A.setViewportSize({ width: 1500, height: 800 });
  await is('widened: the pane is back', (s) => s.qso && s.listIn === 'pane' && s.rows >= 1);

  // ---- nothing is saved ----
  await A.reload();
  await A.evaluate(() => showView('operate'));
  await is('a reload forgets it', (s) => s.add && !s.qso && s.listIn === 'tab');
});
