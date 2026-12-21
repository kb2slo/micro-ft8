#!/usr/bin/env node
// Tools (docs/architecture/webapp.md, Tools), in one browser on a simulated station: a menu of three rows,
// each with a line saying what its page holds, and a page each for Who hears me and space weather, walked
// there and back as Settings' are. The first time Tools is shown space weather reads NOAA (answered here from
// canned replies, so it is the same with or without internet) and the menu's line and the page draw each
// value; Who hears me names the station's call; a spot on the live copy (PskrLive.state(), as
// test_heard_marks.js adds one) lists on its page with a band chip and counts on the menu, and a sort chip is
// kept on the phone. SWR sweep's row is a link to its own page, amber while a sweep runs. PSKReporter's feed
// is stood in for: the page's socket goes nowhere, so neither this test nor CI subscribes to the real one.
// node webapp/tests/test_tools_menu.js holds the menu's lines and test_pskr_core.js the list's rules; this
// holds the wiring.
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

  // NOAA alone: the feed is also wanted on any tab for a while after the station transmits (PskrCore.wanted()), and
  // the script's QSO keys when it will, so the feed was open here in one run of four on a slow runner (2026-12-21).
  check('NOAA is not read before Tools is shown', noaa.length === 0, noaa);
  await A.click('button[data-view=tools]');
  const line = (page) => A.textContent('#toolsRoot .navrow[data-page=' + page + '] .navtext');
  const showing = () => A.evaluate(() => [...document.querySelectorAll('#view-tools .setpage')].filter((p) => !p.hidden).map((p) => p.getAttribute('data-page')).join(' '));
  check('Tools opens on its menu: Who hears me, Space weather, SWR sweep', (await showing()) === 'root'
    && (await A.evaluate(() => [...document.querySelectorAll('#toolsRoot .navmain')].map((e) => e.textContent).join('|'))) === 'Who hears me|Space weather|SWR sweep');

  // ---- the menu's lines ----
  const wxLine = await until(async () => { const t = await line('wx'); return /^SFI/.test(t) ? t : null; }, 10000);
  check('the first show reads NOAA, and the menu says SFI and K with their age', /^SFI 151 · K 2\.3 · 5 ?m\w* ago$/.test(wxLine || ''), wxLine);
  // Waited for: the line is drawn from the first two replies, with the last requests still to leave.
  await until(() => noaa.length >= Object.keys(NOAA).length, 5000);
  check('each source read once', noaa.length === Object.keys(NOAA).length, noaa);
  check('Who hears me listens to the feed while Tools is shown, and its row says so', feeds.length === 1 && (await line('hears')) === 'Connecting…',
    [feeds, await line('hears')]);
  check('SWR sweep is a link to its own page', await A.evaluate(() => {
    const a = document.getElementById('toolsSwrLink');
    return a.tagName === 'A' && a.getAttribute('href') === 'swr.html' && !a.classList.contains('t-amber');
  }) && /Tune an antenna/.test(await line('swr')), await line('swr'));
  const sweeping = await A.evaluate(() => {
    const was = lastCfg.swr_sweep;
    lastCfg.swr_sweep = '1'; ToolsUi.renderToolsMenu();
    const a = document.getElementById('toolsSwrLink'), got = [a.querySelector('.navtext').textContent, a.classList.contains('t-amber'), a.querySelector('.glyph').textContent];
    lastCfg.swr_sweep = was; ToolsUi.renderToolsMenu();
    return got;
  });
  check('and is amber, in words and a glyph, while a sweep runs', sweeping[0] === 'Sweep running' && sweeping[1] && sweeping[2] === '!', sweeping);

  // ---- Space weather, and back ----
  await A.click('#toolsRoot .navrow[data-page=wx]');
  check('its row opens the Space weather page, focus on its title', (await showing()) === 'wx'
    && await A.evaluate(() => document.activeElement === document.querySelector('#toolsp-wx h2')));
  // Each row: its label, its value, and its age, read from the API's own time.
  const wx = await until(() => A.evaluate(() => {
    const rows = [...document.querySelectorAll('#spaceWxRow .swrow')].map((r) => {
      const v = r.querySelector('.v'), age = v.querySelector('.toolsnote');
      return [r.firstChild.textContent, v.firstChild.textContent.trim(), age.textContent];
    });
    return rows.length === 7 ? rows : null;
  }), 10000);
  check('the page draws what NOAA gave', !!wx, wx);
  [['SFI (10.7cm flux)', '151'], ['A-index (running)', '9'], ['Planetary K-index', '2.3'], ['X-ray flux', 'B3.8'],
    ['Solar wind speed', '413 km/s'], ['Solar wind Bz', '-3 nT'], ['NOAA scale (R/S/G)', 'R0 S0 G1']].forEach(([label, value], i) =>
    check('space weather shows ' + label + ' ' + value, !!wx && wx[i][0] === label && wx[i][1] === value, wx && wx[i]));
  check('each with its age from NOAA\'s own time', !!wx && wx.every((r) => /^5 ?m\w* ago$/.test(r[2])), wx && wx.map((r) => r[2]));
  await A.click('#toolsp-wx .setback');
  check('Back returns to the menu, focus on the row it came from', (await showing()) === 'root'
    && await A.evaluate(() => document.activeElement === document.querySelector('#toolsRoot .navrow[data-page=wx]')));
  await A.evaluate(() => showView('operate'));
  await A.click('button[data-view=tools]');
  check('a second show does not read NOAA again', noaa.length === Object.keys(NOAA).length, noaa);

  // ---- Who hears me, and back ----
  await A.click('#toolsRoot .navrow[data-page=hears]');
  check('its row opens the Who hears me page', (await showing()) === 'hears');
  const summary = await until(async () => {
    const t = await A.textContent('#pskrSummary');
    return t && t.includes(call) ? t : null;
  }, 5000);
  check('Who hears me names the station\'s call', !!summary, [summary, call]);
  check('and says the feed is connecting', (await A.textContent('#pskrNote')) === 'connecting…', await A.textContent('#pskrNote'));

  await A.evaluate(() => {
    PskrCore.addSpots(PskrLive.state(), [{ rx: 'K1ABC', grid: 'FN42', band: '20m', mode: 'FT8', snr: -12, hz: 0, t: Date.now() - 60000 }]);
    PskrLive.tick();
  });
  const rows = await until(async () => {
    const t = await A.textContent('#pskrListRows');
    return t && t.includes('K1ABC') ? t : null;
  }, 5000);
  check('the page lists the spot', !!rows, rows);
  check('with a chip for its band', (await A.textContent('#pskrBandChips')).includes('20m'), await A.textContent('#pskrBandChips'));
  await A.click('#pskrSort button[data-sort=distance]');
  check('a sort chip sorts the list', (await A.getAttribute('#pskrListRows', 'data-sort')) === 'distance');
  check('and is kept on the phone', await A.evaluate(() => JSON.parse(localStorage.getItem('microft8_pskr_list_v1')).sort) === 'distance');

  await A.evaluate(() => SettingsUi.openSettings());
  await A.click('button[data-view=tools]');
  check('leaving the tab and coming back keeps the page', (await showing()) === 'hears');
  await A.click('button[data-view=tools]');
  check('the Tools tab, tapped on Tools, returns to the menu', (await showing()) === 'root');
  check('where the row counts the station', (await line('hears')) === '1 station · last hour', await line('hears'));
  check('and the list\'s rows are gone with its page', (await A.evaluate(() => document.getElementById('pskrListRows').innerHTML)) === '');
});
