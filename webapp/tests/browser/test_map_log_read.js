#!/usr/bin/env node
// What the map's QSOs layer reads of the log (docs/architecture/webapp.md, The map), in one browser on a
// simulated station whose log is stood in for by 600 QSOs, ten a day for 60 days: a first opening reads back
// to the time filter's edge, 7 days, and not the whole log; a longer window carries on from the oldest row
// read; a request the station does not answer keeps what was read, and the next showing carries on from
// there; All time reads to the log's end.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const N = 600, now = Date.now();
  const rows = [];
  for (let k = 0; k < N; k++) {
    const d = new Date(now - 3600000 - k * 8640000);  // 2.4 h apart, the newest an hour old
    const p = (n) => String(n).padStart(2, '0');
    rows.push({ id: N - k, call: 'K' + (k % 10) + 'AAA', grid: 'FN' + p(k % 100), my_grid: 'EM10',
      date: d.getUTCFullYear() + p(d.getUTCMonth() + 1) + p(d.getUTCDate()), time: p(d.getUTCHours()) + ':' + p(d.getUTCMinutes()),
      band: '20M', mode: 'FT8' });
  }
  const reads = [];
  let failNext = false;
  const A = await st.browser('A', {
    route: (ctx) => ctx.route(/\/api\/log\/entries\?/, (route) => {
      const q = new URL(route.request().url()).searchParams;
      if ([...q.keys()].some((k) => k !== 'take' && k !== 'before')) return route.continue();
      reads.push(q.get('before') || '');
      if (failNext) { failNext = false; return route.fulfill({ status: 200, contentType: 'application/json', body: '{"ok":false,"why":"busy"}' }); }
      const before = q.get('before');
      const from = before ? rows.findIndex((r) => r.id === Number(before.split('.')[2])) + 1 : 0;
      const page = rows.slice(from, from + Number(q.get('take')));
      return route.fulfill({ status: 200, contentType: 'application/json', body: JSON.stringify({ ok: true, entries: page, total: N }) });
    }),
  });
  await A.setViewportSize({ width: 320, height: 640 });
  const state = () => A.evaluate(() => MapUi.qsoLoadState());
  const done = () => until(async () => (await state()) === 'done', 30000);
  const note = () => A.textContent('#mapNote');

  // ---- the first opening: the 7 days the filter starts on ----
  // Before the map's code has come, too: the filter shows while it loads, seconds on a station's link.
  check('the time filter reads 7 days before the map\'s code loads',
    (await A.evaluate(() => !window.MapUi)) && (await A.inputValue('#mapTimeSelect')) === '604800000', await A.inputValue('#mapTimeSelect'));
  await A.click('#tabbar button[data-view=map]');
  await until(() => A.evaluate(() => !!window.MapUi && MapUi.drawn()), 15000);
  check('the time filter starts on 7 days', (await A.inputValue('#mapTimeSelect')) === '604800000', await A.inputValue('#mapTimeSelect'));
  check('the QSOs layer finishes its read', await done(), await state());
  // 70 QSOs in 7 days: 8 pages of ten reach past the edge.
  check('reading back to the filter\'s edge, not the whole log', reads.length >= 7 && reads.length <= 9, reads.length);
  check('and the note counts the grids shown', /^70 QSO grids/.test(await note()), await note());
  const first = reads.length;

  // ---- another showing reads only what is new ----
  await A.click('#tabbar button[data-view=operate]');
  await A.click('#tabbar button[data-view=map]');
  // The read is waited for, then a moment for one more that must not come: the layer still reads done from before
  // while this one is on its way, so its state alone does not say the read was made.
  await until(() => reads.length > first, 10000);
  await A.waitForTimeout(500);
  check('a second showing asks once, for what was logged since', (await done()) && reads.length === first + 1 && reads[first] === '', reads.slice(first));

  // ---- a longer window carries on from the oldest row read ----
  const at = reads.length;
  await A.selectOption('#mapTimeSelect', '2592000000');
  // Three reads, not two: the layer reads done from before until its first page back is in, which the second page's
  // request shows.
  await until(async () => reads.length > at + 2, 10000);
  check('30 days reads further back', await done(), await state());
  const more = reads.slice(at);
  check('first what is new, then on from the oldest row read, never from the top again',
    more[0] === '' && more.slice(1).every((b) => b !== '') && Number(more[1].split('.')[2]) === Number(reads[first - 1].split('.')[2]) - 10, more.slice(0, 3));
  check('to that window\'s edge', more.length >= 22 && more.length <= 26, more.length);
  check('and the note counts its grids', /^100 QSO grids/.test(await note()), await note());  // 300 QSOs, 100 squares

  // ---- a request the station refuses: what was read stays ----
  const held = reads.length;
  await A.selectOption('#mapTimeSelect', '');
  await until(async () => reads.length > held + 4, 10000);
  failNext = true;
  check('a refused read stops it', await until(async () => (await state()) === 'error', 10000), await state());
  check('and the note says how far it got', /QSOs: \d+ read, then no reply from the station/.test(await note()), await note());
  const stopped = reads.length, lastGood = reads[stopped - 1];
  await A.click('#tabbar button[data-view=operate]');
  await A.click('#tabbar button[data-view=map]');
  check('the next showing reads to the log\'s end', await until(async () => (await state()) === 'done', 60000), await state());
  const rest = reads.slice(stopped);
  check('carrying on from the page that failed', rest[0] === '' && rest[1] === lastGood, rest.slice(0, 3));
  // Every page of the log once, the refused one twice, an empty one at the end, and a look for new QSOs at
  // each showing and each change of the filter.
  check('the whole log read once and no more', reads.filter((b) => b !== '').length === N / 10 + 1, reads.filter((b) => b !== '').length);
  check('and All time counts every grid', /^100 QSO grids/.test(await note()), await note());

  // ---- the rule itself ----
  check('qsoReadWanted(): the edge, All time, and the log\'s end', await A.evaluate(() => {
    const w = MapUi.qsoReadWanted, day = 86400000, t = 1e12;
    return w(false, null, 7 * day, t) && w(false, t - 6 * day, 7 * day, t) && !w(false, t - 8 * day, 7 * day, t)
      && w(false, t - 400 * day, null, t) && !w(true, t - day, null, t) && !w(true, null, 7 * day, t);
  }));

  // ---- callsigns beside the dots ----
  // A hundred neighbouring squares on a phone, zoomed out: some get their callsign, where there is room.
  const labels = await A.evaluate(() => {
    const r = document.getElementById('mapCanvas').getBoundingClientRect();
    const q = MapUi.pins().filter((p) => p.source === 'QSO');
    const named = q.filter((p) => p.labelBox);
    const over = named.some((a, i) => named.some((b, j) => j > i &&
      a.labelBox.x0 < b.labelBox.x1 && a.labelBox.x1 > b.labelBox.x0 && a.labelBox.y0 < b.labelBox.y1 && a.labelBox.y1 > b.labelBox.y0));
    const tap = named.filter((p) => p.labelBox.x1 < r.width - 4 && p.labelBox.x0 > 0 && document.elementFromPoint(r.left + p.labelBox.x0 + 2, r.top + p.y) === document.getElementById('mapCanvas'))[0];
    const inside = named.filter((p) => p.x > 0 && p.x < r.width).every((p) => p.labelBox.x1 <= r.width + 4);
    return { all: q.length, named: named.length, over, inside, at: named.map((p) => [Math.round(p.x), Math.round(p.y), Math.round(p.labelBox.x1)]), w: r.width, h: r.height, zoom: MapUi.view().zoom,
             tap: tap && { call: tap.call, x: r.left + (tap.labelBox.x0 > tap.x ? tap.labelBox.x1 - 2 : tap.labelBox.x0 + 2), y: r.top + tap.y,
                    far: Math.abs((tap.labelBox.x0 > tap.x ? tap.labelBox.x1 - 2 : tap.labelBox.x0 + 2) - tap.x) } };
  });
  check('some QSOs have their callsign beside the dot, not all, and none over another',
        labels.named > 0 && labels.named < labels.all && !labels.over, labels);
  check('a callsign that would run off the map\'s right edge is on its dot\'s left', labels.inside, labels);
  check('zoomed out, the note says a callsign takes a tap', labels.zoom < 4 && /tap a callsign for info/.test(await note()), await note());
  if (labels.tap) {
    await A.mouse.click(labels.tap.x, labels.tap.y);
    check('a tap on the callsign\'s text, well off the dot, opens that station\'s card',
          labels.tap.far > 22 && await until(() => A.evaluate((c) => !document.getElementById('callInfoModal').hidden &&
            document.getElementById('callInfoCallName').textContent === c, labels.tap.call), 5000), labels.tap);
  } else check('a callsign in view to tap', false, labels);
});
