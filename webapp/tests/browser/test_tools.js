#!/usr/bin/env node
// Tools (docs/architecture/webapp.md, Tools), in one browser on a simulated station: the first time Tools
// is shown the space-weather card reads NOAA (answered here from canned replies, so the card is the same
// with or without internet) and draws each value; Who hears me names the station's call; a spot on the
// live copy (PskrLive.state(), as test_heard_marks.js adds one) lists in Open list with a band chip, a sort
// chip is kept on the phone, and opening Settings closes the list. PSKReporter's feed is stood in for: the
// page's socket goes nowhere, so neither this test nor CI subscribes to the real one.
// node webapp/tests/test_pskr_core.js holds the list's rules; this holds the wiring.
'use strict';
const { run, check, until } = require('./harness');

const T = new Date(Date.now() - 5 * 60000).toISOString().slice(0, 19);  // five minutes ago, UTC, no offset, as NOAA writes it
const NOAA = {
  '/products/noaa-planetary-k-index.json': [{ time_tag: T, Kp: 2.33, a_running: 9 }],
  '/products/summary/10cm-flux.json': [{ time_tag: T, flux: 151.4 }],
  '/json/goes/primary/xray-flares-latest.json': [{ time_tag: T + 'Z', current_class: 'B3.8' }],
  '/products/summary/solar-wind-speed.json': [{ time_tag: T, proton_speed: 412.6 }],
  '/products/summary/solar-wind-mag-field.json': [{ time_tag: T, bz_gsm: -3, bt: 5 }],
  '/products/noaa-scales.json': { 0: { DateStamp: T.slice(0, 10), TimeStamp: T.slice(11), R: { Scale: '0' }, S: { Scale: '0' }, G: { Scale: '1' } } },
};

run(async (st) => {
  const noaa = [], feeds = [];
  const A = await st.browser('A', {
    route: async (ctx) => {
      await ctx.route('https://services.swpc.noaa.gov/**', (r) => {
        const p = new URL(r.request().url()).pathname;
        noaa.push(p);
        return NOAA[p] ? r.fulfill({ contentType: 'application/json', body: JSON.stringify(NOAA[p]) }) : r.fulfill({ status: 404, body: '' });
      });
      // Never connected to the server: the socket opens and hears nothing, so the page stays "connecting…".
      await ctx.routeWebSocket(/mqtt\.pskreporter\.info/, (ws) => { feeds.push(ws.url()); });
    },
  });
  const call = (await st.station()).call;

  check('NOAA is not read, nor the feed listened to, before Tools is shown', noaa.length === 0 && feeds.length === 0, [noaa, feeds]);
  await A.click('button[data-view=tools]');
  // Each row: its label, its value, and its age, read from the API's own time.
  const wx = await until(() => A.evaluate(() => {
    const rows = [...document.querySelectorAll('#spaceWxRow .swrow')].map((r) => {
      const v = r.querySelector('.v'), age = v.querySelector('.toolsnote');
      return [r.firstChild.textContent, v.firstChild.textContent.trim(), age.textContent];
    });
    return rows.length === 7 ? rows : null;
  }), 10000);
  check('the first show reads NOAA and draws the card', !!wx, wx);
  [['SFI (10.7cm flux)', '151'], ['A-index (running)', '9'], ['Planetary K-index', '2.3'], ['X-ray flux', 'B3.8'],
    ['Solar wind speed', '413 km/s'], ['Solar wind Bz', '-3 nT'], ['NOAA scale (R/S/G)', 'R0 S0 G1']].forEach(([label, value], i) =>
    check('space weather shows ' + label + ' ' + value, !!wx && wx[i][0] === label && wx[i][1] === value, wx && wx[i]));
  check('each with its age from NOAA\'s own time', !!wx && wx.every((r) => /^5 ?m\w* ago$/.test(r[2])), wx && wx.map((r) => r[2]));
  check('each source read once', noaa.length === Object.keys(NOAA).length, noaa);
  await A.evaluate(() => showView('operate'));
  await A.click('button[data-view=tools]');
  check('a second show does not read NOAA again', noaa.length === Object.keys(NOAA).length, noaa);

  const summary = await until(async () => {
    const t = await A.textContent('#pskrSummary');
    return t && t.includes(call) ? t : null;
  }, 5000);
  check('Who hears me names the station\'s call', !!summary, [summary, call]);
  check('and listens to the feed while Tools is shown', feeds.length === 1 && (await A.textContent('#pskrNote')) === 'connecting…',
    [feeds, await A.textContent('#pskrNote')]);

  await A.evaluate(() => {
    PskrCore.addSpots(PskrLive.state(), [{ rx: 'K1ABC', grid: 'FN42', band: '20m', mode: 'FT8', snr: -12, hz: 0, t: Date.now() - 60000 }]);
  });
  await A.click('#pskrOpenList');
  const rows = await until(async () => {
    const t = await A.textContent('#pskrListRows');
    return t && t.includes('K1ABC') ? t : null;
  }, 5000);
  check('Open list lists the spot', !!rows, rows);
  check('with a chip for its band', (await A.textContent('#pskrBandChips')).includes('20m'), await A.textContent('#pskrBandChips'));
  await A.click('#pskrSort button[data-sort=distance]');
  check('a sort chip sorts the list', (await A.getAttribute('#pskrListRows', 'data-sort')) === 'distance');
  check('and is kept on the phone', await A.evaluate(() => JSON.parse(localStorage.getItem('microft8_pskr_list_v1')).sort) === 'distance');

  await A.evaluate(() => SettingsUi.openSettings());
  check('opening Settings closes the list', await A.evaluate(() => !document.getElementById('pskrList').classList.contains('open')
    && document.getElementById('pskrListRows').innerHTML === ''));
});
