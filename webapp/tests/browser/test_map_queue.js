#!/usr/bin/env node
// The map's Queue layer (docs/architecture/webapp.md, The map), in one browser on a simulated station: off
// until its chip is tapped; then a labelled dot for each queued station whose grid is known, the CQ never one
// of them; the station the sequencer puts first marked as the lead; the note counting the queue and those with
// no grid yet; and the map following the queue with no reopening, as a grid is learned, the order changes and
// a station leaves.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const A = await st.browser('A');
  await A.setViewportSize({ width: 1100, height: 800 });
  await A.evaluate(() => showView('map'));
  check('the map draws', await until(() => A.evaluate(() => !!window.MapUi && MapUi.drawn()), 15000));

  // The simulated station's own queue is kept off the page, so the queue below is the only one: its entries
  // would arrive each second and its order replace the test's.
  await A.evaluate(() => {
    const apply = applyEvent;
    applyEvent = (e) => { if (e.d !== 2) apply(e); };
    rebuildQueueOrderFromEvents = () => {};
  });

  // The queue as the station would send it: our CQ, two stations whose grids are known and one whose is not.
  // lastSeenMs is far ahead so the page's sweep of entries the station stopped sending leaves them be.
  const setQueue = (ids) => A.evaluate((want) => {
    const all = { 9000: 'CQ', 9001: 'LU9DCB', 9002: 'K1AAA', 9003: 'ZZ9ZZZ' };
    queue = {};
    want.forEach((id) => { queue[id] = { dxcall: all[id], state: 0, tries_sent: 0, try_limit: 4, lastSeenMs: Date.now() + 1e12 }; });
    queueOrder = want.map(String);
    renderQueue();
  }, ids);
  await A.evaluate(() => { CallInfo.learnGrid('LU9DCB', 'GF05'); CallInfo.learnGrid('K1AAA', 'FN42'); });
  await setQueue([9000, 9001, 9002, 9003]);

  const pins = () => A.evaluate(() => MapUi.pins().filter((p) => p.source === 'Queue')
    .map((p) => p.call + (p.lead ? '*' : '')).filter((c, i, a) => a.indexOf(c) === i).sort().join());
  const note = () => A.evaluate(() => document.getElementById('mapNote').textContent);
  const sees = (want) => until(async () => (await pins()) === want, 5000);

  check('the Queue chip is there, and off', await A.evaluate(() => {
    const b = document.getElementById('layerQueue');
    return !!b && b.textContent === 'Queue' && !b.classList.contains('on') && !MapUi.layers().queue;
  }));
  check('off, it draws no queued station', (await pins()) === '', await pins());

  await A.click('#layerQueue');
  check('on, the stations with a grid are drawn, the first as the lead, the CQ not at all',
        await sees('K1AAA,LU9DCB*'), await pins());
  check('the note counts the queue and the one with no grid yet', /3 queued, 1 with no grid yet/.test(await note()), await note());
  check('a queued station is where its grid is', await A.evaluate(() => {
    const p = MapUi.pins().filter((q) => q.source === 'Queue' && q.call === 'K1AAA')[0];
    return !!p && p.grid === 'FN42' && Math.abs(p.lat - 42.5) < 0.01 && Math.abs(p.lon + 71) < 0.01;
  }));
  check('its dot is drawn in a colour of its own', await A.evaluate(() => {
    const c = document.getElementById('mapCanvas');
    const k = c.width / c.clientWidth;
    const p = MapUi.pins().filter((q) => q.source === 'Queue' && q.x > 0 && q.x < c.clientWidth && q.y > 0 && q.y < c.clientHeight)[0];
    if (!p) return false;
    const d = c.getContext('2d').getImageData(Math.round(p.x * k), Math.round(p.y * k), 1, 1).data;
    const is = (r, g, b) => Math.abs(d[0] - r) < 12 && Math.abs(d[1] - g) < 12 && Math.abs(d[2] - b) < 12;
    return is(14, 116, 144) || is(34, 211, 238);
  }));

  // Zoomed out, where a dot alone takes no tap, the callsign does, and a little past its text.
  const text = await A.evaluate(() => {
    const r = document.getElementById('mapCanvas').getBoundingClientRect();
    const p = MapUi.pins().filter((q) => q.source === 'Queue' && q.call === 'K1AAA' && q.labelBox.x1 < r.width - 20 && q.x > 0)[0];
    return p && { x: r.left + p.labelBox.x1 + 5, y: r.top + p.y, zoom: MapUi.view().zoom };
  });
  if (text) {
    await A.mouse.click(text.x, text.y);
    check('a tap just past the end of a queued station\'s callsign opens its card, zoomed out as the map is',
          text.zoom < 4 && await until(() => A.evaluate(() => !document.getElementById('callInfoModal').hidden &&
            document.getElementById('callInfoCallName').textContent === 'K1AAA'), 5000), text);
    await A.evaluate(() => CallInfo.hide());
  } else check('a queued station\'s callsign in view to tap', false);

  // "Over the last" is about the past; the queue is now.
  await A.selectOption('#mapTimeSelect', '900000');
  check('the time window does not filter it', await sees('K1AAA,LU9DCB*'), await pins());

  // The map is watched: it follows the queue as Operate draws it.
  await A.evaluate(() => { CallInfo.learnGrid('ZZ9ZZZ', 'JN48'); renderQueue(); });
  check('a station whose grid is learned appears with no reopening', await sees('K1AAA,LU9DCB*,ZZ9ZZZ'), await pins());
  check('and the note no longer counts it', /3 queued(?!,)/.test(await note()), await note());

  await setQueue([9000, 9002, 9001, 9003]);
  check('the lead follows the queue\'s order', await sees('K1AAA*,LU9DCB,ZZ9ZZZ'), await pins());

  await setQueue([9000, 9001, 9003]);
  check('a station that leaves the queue leaves the map', await sees('LU9DCB*,ZZ9ZZZ'), await pins());

  await setQueue([9000]);
  check('with only the CQ, nothing is drawn and the note says so',
        (await sees('')) && /nothing queued/.test(await note()), (await pins()) + ' | ' + (await note()));

  await A.click('#layerQueue');
  check('off again, the note says nothing of the queue', !/queued/.test(await note()), await note());
});
