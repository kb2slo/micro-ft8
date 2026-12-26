#!/usr/bin/env node
// Operate's panes (docs/architecture/webapp.md, Operate's panes), in one browser on a simulated station listening to
// 40 m, 20 m (FT8 and FT4) and 15 m. A phone's width has no plus. Where two of the page's columns fit, the list
// starts as one column with a plus beside it; the plus offers Decodes, QSOs and Map (test_qso_pane.js has the QSOs); a new column takes the channels
// ticked for it, its slots and its bars, and the first keeps the rest; Channels moves a channel; Close gives a
// column's channels back to the first, and the next new column starts with them ticked. On a wider screen Map opens
// the map beside the columns, in the room they leave, drawn; the Map tab still has the map, and Operate has it back;
// Close map ends it. The screen narrowed, the columns that no longer fit fold into the first, and come back with
// the width. None of it outlasts a reload. node webapp/tests/test_band_columns.js holds the model.
'use strict';
const { run, check, until } = require('./harness');

const state = (p) => p.evaluate(() => {
  const vis = (id) => { const e = document.getElementById(id); return !!e && !e.hidden && e.getClientRects().length > 0; };
  const canvas = document.getElementById('mapCanvas'), r = canvas ? canvas.getBoundingClientRect() : null;
  return {
    add: vis('paneAdd'), addMap: vis('paneAddMap'), pop: vis('panePop'), map: vis('opMapPane'),
    cols: [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) => c.dataset.band),
    slots: [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) =>
      [...new Set([...c.querySelectorAll('.day > span:first-child')].map((d) => d.textContent.split(' \u00b7 ')[0]))].sort().join(',')),
    heads: [...document.querySelectorAll('#opColHeads .colgroup')].map((g) =>
      [...g.querySelectorAll('.colhead')].map((h) => h.dataset.band + [...h.querySelectorAll('.colbar')].length).join(' ') + ' [' +
      [...g.querySelectorAll('.colctl button')].map((b) => b.textContent).join(' ') + ']'),
    mapIn: canvas ? (canvas.closest('#opMapPane') ? 'pane' : canvas.closest('#view-map') ? 'tab' : '?') : '',
    mapBox: r ? [Math.round(r.left), Math.round(r.width), Math.round(r.height)] : null,
  };
});
const ticked = (p) => p.evaluate(() => [...document.querySelectorAll('#panePop input')].map((i) => i.value + (i.checked ? '*' : '')).join(' '));
// Whether the map's canvas holds a drawing: some pixel that is not the background's.
const drawn = (p) => p.evaluate(() => {
  const c = document.getElementById('mapCanvas');
  if (!c || !c.width || !c.height) return false;
  const d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data;
  const seen = new Set();
  for (let i = 0; i < d.length; i += 4 * 97) seen.add(d[i] + ',' + d[i + 1] + ',' + d[i + 2] + ',' + d[i + 3]);
  return seen.size > 1;
});
const K = { a: 'FT8@7074000', b: 'FT8@14074000', c: 'FT4@14080000', d: 'FT8@21074000' };

run(async (st) => {
  await st.put('tries=20\ncq_tries=99\nradio=6\nchannels=FT8@7074 FT8@14074 FT4@14080 FT8@21074\nactive_bands=40 20 15 10\n');
  await st.put('hl2=streaming\n');
  const A = await st.browser('A');
  const is = async (name, want, ms) => {
    let s;
    const ok = await until(async () => { s = await state(A); return want(s); }, ms || 8000);
    check(name, ok, s);
  };

  // ---- a phone: nothing to add ----
  await A.setViewportSize({ width: 390, height: 780 });
  await A.evaluate(() => showView('operate'));
  await until(() => A.evaluate(() => document.querySelectorAll('#opDecodeRows .drow').length > 0), 60000);
  await is('a phone upright: one column, no plus', (s) => !s.add && !s.addMap && !s.cols.length && !s.map);

  // ---- room for two: one column and a plus ----
  await A.setViewportSize({ width: 1100, height: 800 });
  await is('three bands, room for two: one column, and a plus beside it', (s) => s.add && !s.cols.length);
  check('the plus is clear of the list', await A.evaluate(() => {
    const a = document.getElementById('paneAdd').getBoundingClientRect(), l = document.getElementById('opDecodes').getBoundingClientRect();
    return a.left >= l.right - 1 && a.right <= innerWidth && a.height >= 44 && a.width >= 44;
  }));
  await A.click('#paneAdd');
  check('the plus offers Decodes, QSOs and Map', (await A.evaluate(() =>
    [...document.querySelectorAll('#panePop [data-pane-new]')].map((b) => b.querySelector('b').textContent).join())) === 'Decodes,QSOs,Map');
  await A.click('#panePop [data-pane-cancel]');
  await is('Cancel closes the menu and changes nothing', (s) => !s.pop && s.add && !s.cols.length);

  // ---- a column of chosen channels ----
  await A.click('#paneAdd');
  await A.click('#panePop [data-pane-new=decodes]');
  check('Decodes lists every channel listened to, none ticked', (await ticked(A)) === [K.a, K.b, K.c, K.d].join(' '), await ticked(A));
  await A.check('#panePop input[value="' + K.d + '"]');
  await A.click('#panePop [data-pane-done]');
  await is('15 m in a column of its own at the right, the rest in the first',
    (s) => s.cols.join('|') === '40m 20m|15m' && !s.pop);
  await is('each column under its own bars, a Channels button on each and Close on the one added',
    (s) => s.heads.join(' | ') === '40m1 20m2 [Channels] | 15m1 [Channels Close]');
  await is("each column holds its own channels' slots, and only those",
    (s) => /^(20m FT4,)?20m FT8,40m FT8$|^20m FT8,40m FT8$/.test(s.slots[0] || '') && s.slots[1] === '15m FT8', 60000);
  await is('two columns where two fit: no plus', (s) => !s.add && !s.addMap);
  check('the columns are side by side, inside the screen', await A.evaluate(() => {
    const r = [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) => c.getBoundingClientRect());
    return r.length === 2 && r[0].right <= r[1].left + 1 && r[1].right <= innerWidth && r[0].width > 300;
  }));

  // ---- Channels: move one ----
  await A.click('#opColHeads [data-pane-chan="1"]');
  check("Channels shows the column's own ticked", (await ticked(A)) === [K.a, K.b, K.c, K.d + '*'].join(' '), await ticked(A));
  await A.check('#panePop input[value="' + K.c + '"]');
  await A.click('#panePop [data-pane-done]');
  await is("20 m's FT4 moved over, 20 m's FT8 where it was",
    (s) => s.cols.join('|') === '40m 20m|20m 15m' && s.heads.join(' | ') === '40m1 20m1 [Channels] | 20m1 15m1 [Channels Close]');

  // ---- narrower, then wide again ----
  await A.setViewportSize({ width: 700, height: 800 });
  await is('the screen narrowed: one column again, no plus', (s) => !s.cols.length && !s.add);
  await A.setViewportSize({ width: 1100, height: 800 });
  await is('and wide again: the columns as they were arranged', (s) => s.cols.join('|') === '40m 20m|20m 15m');

  // ---- Close ----
  await A.click('#opColHeads [data-pane-close="1"]');
  await is('Close: one column holding every channel, and the plus back', (s) => !s.cols.length && s.add);
  await A.click('#paneAdd');
  await A.click('#panePop [data-pane-new=decodes]');
  check('a new column starts with the closed one\'s channels ticked', (await ticked(A)) === [K.a, K.b, K.c + '*', K.d + '*'].join(' '), await ticked(A));
  await A.click('#panePop [data-pane-done]');
  await is('Done: the column is back', (s) => s.cols.join('|') === '40m 20m|20m 15m');

  // ---- the map beside the columns ----
  await A.setViewportSize({ width: 1700, height: 900 });
  await is('a wider screen: the plus again', (s) => s.add && s.cols.length === 2);
  await A.click('#paneAdd');
  await A.click('#panePop [data-pane-new=map]');
  await is('Map: the map is beside the columns', (s) => s.map && s.mapIn === 'pane' && s.cols.length === 2, 15000);
  await is("it has the room the columns leave, to the page's right margin",
    (s) => !!s.mapBox && s.mapBox[0] > 800 && 1700 - (s.mapBox[0] + s.mapBox[1]) <= 17 && s.mapBox[2] > 400, 15000);
  check('and it is drawn', await until(() => drawn(A), 15000));
  check('the columns end where the map starts', await A.evaluate(() => {
    const r = [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) => c.getBoundingClientRect());
    const m = document.getElementById('opMapPane').getBoundingClientRect(), dock = document.querySelector('#opDock .dockinner').getBoundingClientRect();
    return r[1].right <= m.left + 1 && dock.right <= m.left + 1 && r[0].width > 300;
  }));
  await is('the plus is in the map\'s strip: room for one more column', (s) => !s.add && s.addMap);
  await A.click('#paneAddMap');
  check('with a map open the plus offers Decodes and QSOs, no second map', (await A.evaluate(() =>
    [...document.querySelectorAll('#panePop [data-pane-new]')].map((b) => b.dataset.paneNew).join())) === 'decodes,qsos');
  await A.click('#panePop [data-pane-cancel]');

  await A.evaluate(() => showView('map'));
  await is('the Map tab has the map, the screen wide', (s) => s.mapIn === 'tab' && !s.map && !!s.mapBox && s.mapBox[1] > 1600);
  check('drawn there', await until(() => drawn(A), 15000));
  await A.evaluate(() => showView('operate'));
  await is('Operate has it back beside the columns', (s) => s.map && s.mapIn === 'pane' && !!s.mapBox && s.mapBox[0] > 800 && s.cols.length === 2);
  check('drawn again', await until(() => drawn(A), 15000));

  await A.click('#opColHeads [data-pane-close="1"]');
  await is('a column closed beside the map: one column, no buttons on it, and the map wider',
    (s) => s.map && s.cols.length === 1 && s.heads.join() === '40m1 20m2 15m1 []' && !!s.mapBox && s.mapBox[0] < 500, 15000);
  check('and drawn at its new width', await until(() => drawn(A), 15000));
  await A.setViewportSize({ width: 700, height: 800 });
  await is('no room for the map: it is gone from Operate', (s) => !s.map && !s.cols.length && s.mapIn === 'tab');
  await A.setViewportSize({ width: 1700, height: 900 });
  await is('and back with the width', (s) => s.map && s.mapIn === 'pane');
  await A.click('#paneMapClose');
  await is('Close map: one column and the plus, the map back in its tab', (s) => !s.map && !s.cols.length && s.add && s.mapIn === 'tab');

  // ---- nothing kept ----
  await A.click('#paneAdd');
  await A.click('#panePop [data-pane-new=map]');
  await is('a map again', (s) => s.map);
  await A.reload();
  await A.evaluate(() => showView('operate'));
  await until(() => A.evaluate(() => document.querySelectorAll('#opDecodeRows .drow').length > 0), 60000);
  await is('a reload: a column per band, as the page starts, and no map', (s) => !s.map && s.cols.join('|') === '40m|20m|15m' && s.add);

});
