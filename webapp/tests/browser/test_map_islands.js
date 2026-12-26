#!/usr/bin/env node
// The map's islands (docs/architecture/webapp.md, The map: A vector basemap), in a browser on one simulated station.
// The Map tab fetches the islands file with its land; as the map opens the islands under two pixels
// are not drawn, and zoomed in only those in view are; framed on the Canaries' square, Tenerife's coast is there. A browser that
// cannot fetch the file still draws the map, with sea where Tenerife is.
'use strict';
const { run, check, until } = require('./harness');

// How many pixels along Tenerife's latitude, from the sea west of it to the sea east of it, are not the sea's
// colour: the land is the sea's colour in the light theme, so an island is its coast's line, crossed twice or more.
const coastCrossed = (p) => p.evaluate(() => {
  const c = document.getElementById('mapCanvas'), ctx = c.getContext('2d'), k = c.width / c.clientWidth;
  const a = MapUi.xy(-16.98, 28.3), b = MapUi.xy(-16.05, 28.3);
  const row = ctx.getImageData(Math.round(a.x * k), Math.round(a.y * k), Math.round((b.x - a.x) * k), 1).data;
  let n = 0;
  for (let i = 4; i < row.length; i += 4) if (row[i] !== row[0] || row[i + 1] !== row[1] || row[i + 2] !== row[2]) n++;
  return { px: row.length / 4, coast: n };
});
const openOnCanaries = async (p) => {
  await p.setViewportSize({ width: 1000, height: 700 });
  await p.click('#tabbar button[data-view=map]');
  await until(() => p.evaluate(() => !!window.MapUi && MapUi.drawn()), 20000);
  const world = await p.evaluate(() => MapUi.islands());
  await p.evaluate(() => { location.hash = '#map?grid=IL18'; });
  await until(() => p.evaluate(() => MapUi.view().zoom >= 4 && Math.abs(MapUi.view().lon + 17) < 0.6), 8000);
  return world;
};

run(async (st) => {
  const A = await st.browser('A');
  const world = await openOnCanaries(A);
  check('the map fetches the islands with its land', st.served.some((l) => /^GET \/app\/ne_50m_islands\.json\S* 200/.test(l)),
    st.served.filter((l) => /ne_/.test(l)));
  check('and holds them', world.held > 1000, world);
  check('as the map opens it draws only those two pixels across or more', world.drawn > 0 && world.drawn < world.held, world);
  const near = await A.evaluate(() => MapUi.islands());
  check('framed on the Canaries, it draws those in view and no others', near.drawn >= 4 && near.drawn < 40, near);
  const seen = await coastCrossed(A);
  check('Tenerife\u2019s coast is drawn', seen.px > 100 && seen.coast >= 2, seen);

  // Without the file the map is as it was: the sea where Tenerife is.
  const B = await st.browser('B', { route: (ctx) => ctx.route('**/ne_50m_islands.json**', (r) => r.fulfill({ status: 404, body: '' })) });
  const none = await openOnCanaries(B);
  check('a browser that cannot fetch the islands still draws the map', none.held === 0 && (await B.evaluate(() => MapUi.drawn())), none);
  const bare = await coastCrossed(B);
  check('with sea where Tenerife is', bare.px > 100 && bare.coast === 0, bare);
});
