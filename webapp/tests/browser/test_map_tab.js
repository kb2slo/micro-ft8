#!/usr/bin/env node
// The Map tab (docs/architecture/webapp.md, The map), in one browser on a simulated station, 320 px wide: the
// tab bar's five tabs fit; the map's code and basemap are not fetched until the tab is first opened, and then
// once; the map opens from the tab bar and Operate comes back with its decodes as they were, the page
// never loaded again; Show on map opens the tab with the PSKReporter layer on; a grid link, on a decode row and
// on the callsign card, opens it framed on that square; zoomed all the way out it shows the whole world across; on a wide screen the map takes the screen's width and the other tabs keep the page's column; and map.html is gone. PSKReporter's feed is stood in
// for, as in test_tools.js: the page's socket goes nowhere.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const feeds = [];
  const A = await st.browser('A', {
    route: (ctx) => ctx.routeWebSocket(/mqtt\.pskreporter\.info/, (ws) => { feeds.push(ws.url()); }),
  });
  await A.setViewportSize({ width: 320, height: 640 });
  const fetched = (name) => st.served.filter((l) => l.startsWith('GET /app/' + name)).length;
  const view = () => A.evaluate(() => currentView);

  // ---- the tab bar ----
  const bar = await A.evaluate(() => {
    const nav = document.getElementById('tabbar');
    return {
      tabs: [...nav.querySelectorAll('button')].map((b) => b.getAttribute('data-view')),
      fit: [...nav.querySelectorAll('button')].every((b) => b.scrollWidth <= b.clientWidth && b.getBoundingClientRect().right <= innerWidth + 0.5),
      wide: nav.scrollWidth, page: innerWidth,
    };
  });
  check('the tab bar is Operate, QSOs, Map, Tools, Settings', bar.tabs.join() === 'operate,log,map,tools,settings', bar.tabs);
  check('and fits at 320 px, every label whole', bar.page === 320 && bar.fit && bar.wide <= 320, bar);

  // ---- Operate, with something to lose ----
  await A.evaluate(() => showView('operate'));
  const listed = () => A.evaluate(() => ({
    slots: decodeSlots.map((s) => s.ts), rows: document.querySelectorAll('#opDecodeRows .drow').length,
    queue: document.getElementById('opQueueRows').textContent.replace(/\s+/g, ' ').trim(),
  }));
  await until(async () => (await listed()).rows > 0, 60000);
  const before = await listed();
  check('Operate lists decodes', before.rows > 0, before);
  await A.evaluate(() => { window.__sameLoad = true; });

  // ---- the first opening ----
  check('the map\'s code and basemap are not fetched before the tab is opened',
    fetched('map_ui.js') === 0 && fetched('ne_110m_land.json') === 0 && !(await A.evaluate(() => !!window.MapUi)));
  await A.click('#tabbar button[data-view=map]');
  const drawn = await until(() => A.evaluate(() => !!window.MapUi && MapUi.drawn()), 15000);
  check('the tab opens the map and draws its basemap', drawn && (await view()) === 'map');
  check('fetching its code once, by its tag', st.served.filter((l) => /^GET \/app\/map_ui\.js\?v=[0-9a-f]{16} 200$/.test(l)).length === 1,
    st.served.filter((l) => l.includes('map_ui')));
  check('only QSOs is on', await A.evaluate(() => {
    const l = MapUi.layers();
    return l.qsos && !l.decodes && l.pota === 'off' && l.sota === 'off' && !l.places && !l.grid && !l.psk
      && document.querySelectorAll('#mapToolbar .layerbtn.on').length === 1;
  }));
  const qsos = await until(() => A.evaluate(() => MapUi.qsoLoadState() === 'done'), 20000);
  check('the QSOs layer reads the log', qsos, await A.evaluate(() => MapUi.qsoLoadState()));
  check('and the note counts its grids', /\d+ QSO grids?/.test(await A.textContent('#mapNote')), await A.textContent('#mapNote'));
  check('the canvas fills the tab, between the slot bar and the tab bar', await A.evaluate(() => {
    const box = (id) => document.getElementById(id).getBoundingClientRect();
    const c = box('mapCanvas'), port = box('viewport');
    return c.width === port.width && c.height > 300 && Math.abs(c.top - box('opTop').bottom) < 1 && Math.abs(c.bottom - box('tabbar').top) < 1;
  }));

  // ---- back to Operate ----
  await A.click('#tabbar button[data-view=operate]');
  const after = await listed();
  check('Operate is back, its decodes as they were', (await view()) === 'operate' && after.rows >= before.rows
    && before.slots.every((ts) => after.slots.includes(ts)), [before, after]);
  // Not its queue: the script's QSO goes on while the map is shown, so the queue's text (a state, a try count, an
  // age) is another by now on any but a quick machine. That the page was not loaded again is held below.
  check('with no reload', (await A.evaluate(() => window.__sameLoad === true && performance.getEntriesByType('navigation').length === 1))
    && fetched('app.html') === 1, fetched('app.html'));
  await A.click('#tabbar button[data-view=map]');
  check('a second opening fetches no code again', (await view()) === 'map' && fetched('map_ui.js') === 1);

  // ---- zoomed all the way out: the whole world across, on a canvas taller than it is wide ----
  const box = await A.evaluate(() => { const r = document.getElementById('mapCanvas').getBoundingClientRect(); return { x: r.left + r.width / 2, y: r.top + r.height / 2, w: r.width, h: r.height }; });
  check('at first the map fills the canvas, part of the world across', (await A.evaluate(() => MapUi.view().zoom)) === 1 && box.h > box.w / 2);
  await A.mouse.move(box.x, box.y);
  for (let i = 0; i < 30; i++) await A.mouse.wheel(0, 400);
  const out = await A.evaluate(() => MapUi.view().zoom);
  const whole = (box.w / 360) / Math.max(box.w / 360, box.h / 180);
  check('zooming out stops with the whole world across the canvas', Math.abs(out - whole) < 2e-3 && out < 1, [out, whole]);
  // The world is then shorter than the canvas: its turns over the poles fill the rest, so land is drawn in
  // every sixth of the canvas, top to bottom.
  const strips = await A.evaluate(() => {
    const c = document.getElementById('mapCanvas'), g = c.getContext('2d'), n = 6, got = [];
    for (let i = 0; i < n; i++) {
      const d = g.getImageData(0, Math.floor(c.height * i / n), c.width, Math.floor(c.height / n)).data, seen = {};
      for (let k = 0; k < d.length; k += 4) seen[d[k] + ',' + d[k + 1] + ',' + d[k + 2]] = 1;
      got.push(Object.keys(seen).length);
    }
    return got;
  });
  check('and the canvas is drawn top to bottom, none of it bare ocean', strips.every((n) => n > 1), strips);
  for (let i = 0; i < 30; i++) await A.mouse.wheel(0, -400);
  for (let i = 0; i < 60 && (await A.evaluate(() => MapUi.view().zoom)) > 1.001; i++) await A.mouse.wheel(0, 100);


  // ---- Show on map ----
  await A.click('#tabbar button[data-view=tools]');
  await A.click('#toolsRoot .navrow[data-page=hears]');
  await A.click('#pskrMapLink');
  check('Show on map opens the tab with the PSKReporter layer on', await until(() => A.evaluate(() => currentView === 'map'
    && MapUi.layers().psk && document.getElementById('layerPsk').classList.contains('on')), 5000));
  check('and the link leaves nothing in the address', await A.evaluate(() => location.hash === '' && location.search === ''));
  check('the page listens to the feed for the layer', (await until(() => feeds.length >= 1, 5000)) && /PSKReporter|heard/.test(await A.textContent('#mapNote')),
    [feeds.length, await A.textContent('#mapNote')]);

  // ---- a grid link on a decode row ----
  await A.click('#tabbar button[data-view=operate]');
  const link = await until(() => A.evaluate(() => {
    const a = document.querySelector('#opDecodeRows a.gridlink');
    return a ? decodeURIComponent(a.getAttribute('href').split('grid=')[1]) : null;
  }), 60000);
  check('a decode row links its grid', !!link, link);
  const framed = async () => A.evaluate((grid) => {
    const at = gridToLatLon(grid), v = MapUi.view();
    return currentView === 'map' && Math.abs(v.lon - at.lon) < 1e-6 && Math.abs(v.lat - at.lat) < 1e-6 && v.zoom > 4;
  }, link);
  await A.click('#opDecodeRows a.gridlink');
  check('which opens the map framed on that square', await until(framed, 5000), await A.evaluate(() => [currentView, MapUi.view()]));
  check('Operate was not left for another page', await A.evaluate(() => window.__sameLoad === true && location.hash === ''));
  await A.click('#tabbar button[data-view=operate]');
  await A.click('#opDecodeRows a.gridlink');
  check('and does so again when tapped again', await until(async () => (await view()) === 'map', 5000));

  // ---- a grid link on the callsign card ----
  await A.click('#tabbar button[data-view=operate]');
  const call = await A.evaluate(() => {
    const id = document.querySelector('#opDecodeRows a.gridlink').closest('.drow').getAttribute('data-id');
    for (const slot of decodeSlots) for (const d of slot) if (String(d.id) === id) return extractSenderCall(d.x);
    return null;
  });
  if (call) {
    await A.evaluate((c) => showCallInfo(c), call);
    const card = await until(() => A.evaluate(() => !document.getElementById('callInfoModal').hidden
      && !!document.querySelector('#callInfoModal a.gridlink')), 8000);
    check('the callsign card links the station\'s grid', card, call);
    await A.click('#callInfoModal a.gridlink');
    check('which closes the card and opens the map', await until(() => A.evaluate(() => currentView === 'map'
      && document.getElementById('callInfoModal').hidden), 5000));
  } else {
    check('a decode with a grid link names a call', false);
  }

  // ---- a finger's tap on a station's dot opens its card, and it stays open ----
  // A touch's tap opens the card, a backdrop over the whole page; the mouse events a phone makes up after the touch
  // then landed on that backdrop and closed it again at once (bench, 2026-12-12), unless the tap cancels them.
  const T = await st.browser('T', { context: { hasTouch: true, isMobile: true },
    route: (ctx) => ctx.routeWebSocket(/mqtt\.pskreporter\.info/, () => {}) });
  await T.setViewportSize({ width: 390, height: 844 });
  await T.click('#tabbar button[data-view=map]');
  await until(() => T.evaluate(() => !!window.MapUi && MapUi.drawn() && MapUi.qsoLoadState() === 'done'), 20000);
  // The simulator's log puts no QSO on the map; a decoded station's dot opens the same card.
  await T.click('#layerDecodes');
  await until(() => T.evaluate(() => MapUi.pins().some((q) => q.source === 'Decode')), 20000);
  const qsoGrid = await T.evaluate(() => (MapUi.pins().find((q) => q.source === 'Decode') || {}).grid);
  await T.evaluate((g) => { location.hash = '#map?grid=' + g; }, qsoGrid);
  await until(() => T.evaluate(() => MapUi.view().zoom >= 4), 5000);
  // Drag the dot up near the top, above where the card will rise: the made-up click lands where the finger was, so
  // over the card itself it hit the card and did no harm, and above it the backdrop, which closed the card.
  const dotAt = () => T.evaluate(() => {
    const r = document.getElementById('mapCanvas').getBoundingClientRect();
    const q = MapUi.pins().filter((p) => p.source === 'Decode' && p.x > 10 && p.y > 10 && p.x < r.width - 10 && p.y < r.height - 10)
      .sort((a, b) => Math.hypot(a.x - r.width / 2, a.y - r.height / 2) - Math.hypot(b.x - r.width / 2, b.y - r.height / 2))[0];
    return q && { x: r.left + q.x, y: r.top + q.y, call: q.call, top: r.top };
  });
  let dot = await dotAt();
  if (dot) {
    // the first height below the map's own controls where the canvas itself is under the finger
    const clear = await T.evaluate((x) => {
      const c = document.getElementById('mapCanvas'), r = c.getBoundingClientRect();
      for (let y = r.top + 10; y < r.top + r.height / 2; y += 5) if (document.elementFromPoint(x, y) === c && document.elementFromPoint(x, y + 30) === c) return y + 30;
      return r.top + r.height / 3;
    }, dot.x);
    await T.mouse.move(dot.x, dot.y); await T.mouse.down();
    await T.mouse.move(dot.x, clear, { steps: 8 }); await T.mouse.up();
    dot = await dotAt();
  }
  if (dot) {
    await T.touchscreen.tap(dot.x, dot.y);
    await T.waitForTimeout(500);
    check('a finger\'s tap on a station\'s dot opens its card, and it stays open',
      await T.evaluate(() => !document.getElementById('callInfoModal').hidden), dot.call);
  } else {
    check('a station\'s dot in view to tap', false, qsoGrid);
  }

  // ---- the return from the location page: a load of app.html at #map, with where the phone is ----
  // The hash route runs while the page is still parsing, before callinfo.js has put its card in: opening the
  // map must not need the card (a load like this threw, and the page's script stopped there: bench, 2026-12-12).
  const errorsBefore = st.errors.length;
  await A.goto(st.origin + '/app/app.html?lat=40.7&lon=-74.0#map');
  check('a load at #map opens the Map tab', await until(() => A.evaluate(() => typeof currentView !== 'undefined'
    && currentView === 'map' && !!window.MapUi && MapUi.drawn()), 15000));
  check('with no page error', st.errors.length === errorsBefore, st.errors.slice(errorsBefore));
  check('centred on where the phone is', await until(() => A.evaluate(() => {
    const v = MapUi.view(); return Math.abs(v.lat - 40.7) < 1 && Math.abs(v.lon + 74.0) < 1;
  }), 5000), await A.evaluate(() => window.MapUi && MapUi.view()));

  // ---- on a wide screen the map takes its width, and the other tabs keep the page's column ----
  await A.setViewportSize({ width: 1300, height: 800 });
  await A.evaluate(() => showView('map'));
  const mapW = () => A.evaluate(() => { const c = document.getElementById('mapCanvas'); return [c.getBoundingClientRect().width, c.width / (window.devicePixelRatio || 1)]; });
  check('1300 px wide: the map is as wide as the screen but its edges, and drawn at that width',
    await until(async () => { const [w, drawn] = await mapW(); return w >= 1260 && Math.abs(drawn - w) < 2; }, 5000), await mapW());
  check('its toolbar with it', await A.evaluate(() => document.getElementById('mapToolbar').getBoundingClientRect().width >= 1260));
  await A.evaluate(() => showView('log'));
  check('QSOs keeps the page\'s one column, centred', await until(() => A.evaluate(() => {
    const r = document.getElementById('view-log').getBoundingClientRect();
    return r.width <= 26 * 16 && Math.abs((r.left + r.right) / 2 - window.innerWidth / 2) < 2;
  }), 5000));
  await A.setViewportSize({ width: 320, height: 640 });

  // ---- no page of its own ----
  check('map.html is gone', (await fetch(st.origin + '/app/map.html')).status === 404);
  check('Tools no longer links to a map page', await A.evaluate(() => !document.getElementById('toolsMapLink')
    && ![...document.querySelectorAll('a[href]')].some((a) => /map\.html/.test(a.getAttribute('href')))));
});
