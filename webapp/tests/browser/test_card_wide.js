#!/usr/bin/env node
// The callsign card on a wide screen (docs/architecture/webapp.md, The callsign card), in one browser on a
// simulated station: a dialog in the middle of the window with what the station heard in a column of its own on
// the right, scrolling in itself and never taller than the window; and on a phone the sheet at the foot of the
// screen as before, one column.
'use strict';
const { run, check, until } = require('./harness');

const PARTNER = 'N6HAN';

run(async (st) => {
  const heard = async () => (await (await fetch(st.origin + '/api/heard?take=1&call=' + PARTNER)).json()).total;
  check('the simulator decodes its partner', await until(async () => (await heard()) >= 1, 60000), await heard());

  const A = await st.browser('A');
  const open = async (w, h) => {
    await A.evaluate(() => CallInfo.hide());
    await A.setViewportSize({ width: w, height: h });
    await A.evaluate((c) => showCallInfo(c), PARTNER);
    await until(async () => /Heard \(\d+\)/.test(await A.textContent('#ciHeard')), 10000);
  };
  const boxes = () => A.evaluate(() => {
    const b = (id) => { const r = document.getElementById(id).getBoundingClientRect(); return { l: r.left, r: r.right, t: r.top, b: r.bottom }; };
    return { card: b('callInfoCard'), heard: b('ciHeard'), grid: b('ciGrid'), qrz: b('callInfoQrz'), w: innerWidth, h: innerHeight };
  });

  // ---- a wide screen ----
  await open(1500, 900);
  let x = await boxes();
  check('wide, the card is a dialog in the middle of the window, not at its foot',
        Math.abs((x.card.l + x.card.r) / 2 - x.w / 2) < 2 && x.card.t > 20 && x.h - x.card.b > 20 &&
        Math.abs(x.card.t - (x.h - x.card.b)) < 2, x.card);
  check('what the station heard is a column to the right of the facts, starting level with them',
        x.heard.l >= x.grid.r && x.heard.t < x.grid.b && x.heard.r <= x.card.r, x);
  check('the QRZ link sits under the facts', x.qrz.r <= x.heard.l && x.qrz.t >= x.heard.b - 1, x);

  // A long list: forty more rows, as a station heard all evening would have.
  await A.evaluate(() => {
    const rows = document.getElementById('ciHeardRows') || document.getElementById('ciHeard');
    for (let i = 0; i < 40; i++) {
      const d = document.createElement('div');
      d.className = 'ci-hrow';
      d.innerHTML = '<span>' + i + 'm</span><span>-10</span><span>CQ N6HAN CM87</span>';
      rows.appendChild(d);
    }
  });
  x = await boxes();
  check('a long list scrolls in its own column: the card is no taller than the window and the facts stay put',
        x.card.t >= 0 && x.card.b <= x.h && await A.evaluate(() => {
          const el = document.getElementById('ciHeard'), card = document.getElementById('callInfoCard');
          return el.scrollHeight > el.clientHeight + 50 && card.scrollHeight <= card.clientHeight + 1;
        }), x.card);

  // ---- a window wide but short keeps the sheet: two columns need the height ----
  await open(1500, 400);
  x = await boxes();
  check('a short window keeps the sheet at its foot', Math.abs(x.card.b - x.h) < 2 && x.heard.t >= x.grid.b - 1, x);

  // ---- a phone ----
  await open(390, 800);
  x = await boxes();
  check('a phone keeps the sheet at the foot of the screen, full width', Math.abs(x.card.b - x.h) < 2 && x.card.l < 2 && x.w - x.card.r < 2, x.card);
  check('in one column, what was heard below the facts', x.heard.t >= x.grid.b - 1 && Math.abs(x.heard.l - x.grid.l) < 2, x);
  check('and the QRZ link across the sheet', x.qrz.r - x.qrz.l > x.w * 0.8, x.qrz);
});
