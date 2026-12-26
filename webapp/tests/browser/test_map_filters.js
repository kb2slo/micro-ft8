#!/usr/bin/env node
// The map's "Over the last" Other, its band menu, and the Decodes layer as it is watched (docs/architecture/
// webapp.md, The map), in one browser on a simulated station with the page's clock in the test's hands: Other
// takes a number and a unit, and is kept; the band menu lists the bands on the map and shows one; a station is
// dated and banded by when and where it was last heard, not by when its grid was learned; one heard while the
// map is open appears with no reopening; and one that passes out of the time window falls off as the map is
// watched.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const A = await st.browser('A', { clock: true });
  await A.setViewportSize({ width: 1100, height: 800 });
  await A.evaluate(() => showView('map'));
  check('the map draws', await until(() => A.evaluate(() => !!window.MapUi && MapUi.drawn()), 15000));
  await A.click('#layerDecodes');

  // Four stations whose grids were all learned just now, heard at different times and on different bands.
  await A.evaluate(() => {
    const now = Date.now();
    [['K1AAA', 'FN42'], ['K2BBB', 'EM12'], ['K3CCC', 'CN87'], ['K4DDD', 'DM79']].forEach((p) => CallInfo.learnGrid(p[0], p[1]));
    CallInfo.noteHeard([{ call: 'K1AAA', ts: now - 2 * 60000, khz: 14074 }, { call: 'K2BBB', ts: now - 2 * 60000, khz: 7074 },
                        { call: 'K3CCC', ts: now - 50 * 60000, khz: 14074 }, { call: 'K4DDD', ts: now - 9.5 * 60000, khz: 14080 }]);
    MapUi.decodesChanged();
  });
  const ours = ['K1AAA', 'K2BBB', 'K3CCC', 'K4DDD', 'K5EEE'];
  const shown = () => A.evaluate((o) => MapUi.visibleDecodes().map((d) => d.call).filter((c) => o.indexOf(c) >= 0).sort().join(), ours);
  const drawn = () => A.evaluate((o) => MapUi.pins().filter((p) => p.source === 'Decode' && o.indexOf(p.call) >= 0).map((p) => p.call).sort().join(), ours);

  // ---- Other ----
  check('Other is offered, its number hidden until chosen', await A.evaluate(() =>
    [...document.getElementById('mapTimeSelect').options].some((o) => o.value === 'other') && document.getElementById('mapTimeOther').hidden));
  await A.selectOption('#mapTimeSelect', 'other');
  check('choosing it shows a number and a unit, and keeps the window', await A.evaluate(() =>
    !document.getElementById('mapTimeOther').hidden && document.getElementById('mapTimeN').value === '7' &&
    document.getElementById('mapTimeUnit').value === '86400000' && MapUi.timeWindowMs() === 604800000));
  await A.fill('#mapTimeN', '10');
  await A.selectOption('#mapTimeUnit', '60000');
  check('10 minutes is the window', await A.evaluate(() => MapUi.timeWindowMs()) === 600000);
  check('a station heard 50 minutes ago is off it, its grid learned just now though it was', (await shown()) === 'K1AAA,K2BBB,K4DDD', await shown());
  await A.fill('#mapTimeN', '');
  check('an empty number leaves the window as it was', await A.evaluate(() => MapUi.timeWindowMs()) === 600000);
  await A.fill('#mapTimeN', '2');
  await A.selectOption('#mapTimeUnit', '3600000');
  check('2 hours brings it back', (await shown()) === 'K1AAA,K2BBB,K3CCC,K4DDD', await shown());

  // ---- one band ----
  const bands = await A.evaluate(() => [...document.getElementById('mapBandSelect').options].map((o) => o.value));
  check('the band menu lists all bands and those on the map, in band order',
        bands[0] === '' && bands.indexOf('40m') > 0 && bands.indexOf('20m') > bands.indexOf('40m'), bands);
  await A.selectOption('#mapBandSelect', '40m');
  check('40m shows the station heard on 40 m alone', (await shown()) === 'K2BBB', await shown());
  check('and so does the map as drawn', (await drawn()) === 'K2BBB', await drawn());

  // ---- kept ----
  await A.reload();
  await until(() => A.evaluate(() => typeof showView === 'function' && !!document.getElementById('tabbar')), 15000);
  await A.evaluate(() => showView('map'));
  await until(() => A.evaluate(() => !!window.MapUi && MapUi.drawn()), 15000);
  check('a reload keeps Other at 2 hours and the band at 40m', await A.evaluate(() =>
    document.getElementById('mapTimeSelect').value === 'other' && !document.getElementById('mapTimeOther').hidden &&
    document.getElementById('mapTimeN').value === '2' && document.getElementById('mapTimeUnit').value === '3600000' &&
    MapUi.timeWindowMs() === 7200000 && MapUi.band() === '40m' && document.getElementById('mapBandSelect').value === '40m'),
    await A.evaluate(() => [document.getElementById('mapTimeSelect').value, document.getElementById('mapTimeN').value, MapUi.band()]));

  // ---- watched: one arrives, one falls off ----
  await A.selectOption('#mapBandSelect', '');
  await A.click('#layerDecodes');
  await A.fill('#mapTimeN', '10');
  await A.selectOption('#mapTimeUnit', '60000');
  check('at 10 minutes, all bands: the three heard within it', (await drawn()) === 'K1AAA,K2BBB,K4DDD', await drawn());
  // A decode as the page takes one from the station: its grid, and when and where it was heard.
  await A.evaluate(() => {
    const si = Math.floor(Date.now() / 15000) - 1;
    learnCallsignGrid('CQ K5EEE EL96');
    noteHeardRows([{ x: 'CQ K5EEE EL96', si: si, sl: 150, fq: 14074000 }]);
  });
  await A.clock.fastForward(1500);
  check('a station heard while the map is open is drawn, with no reopening', await until(async () => (await drawn()) === 'K1AAA,K2BBB,K4DDD,K5EEE', 10000), await drawn());
  // K4DDD was heard 9.5 minutes before the page loaded: a minute on, it is past the window.
  await A.clock.fastForward(60000);
  check('one that passes out of the window falls off as the map is watched', await until(async () => (await drawn()) === 'K1AAA,K2BBB,K5EEE', 10000), await drawn());
});
