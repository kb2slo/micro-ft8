#!/usr/bin/env node
// Tools (docs/architecture/webapp.md, Tools), in one browser on a simulated station: a menu of three rows,
// each with a line saying what its page holds, and a page each for Who hears me and band conditions, walked
// there and back as Settings' are. The first time Tools is shown band conditions read solar.w5mmw.net's solar.json
// (answered here from a canned file, so it is the same with or without internet) and the menu's line and the page
// draw it; Who hears me names the station's call; a spot on the live copy (PskrLive.state(), as
// test_heard_marks.js adds one) lists on its page with a band chip and counts on the menu, and a sort chip is
// kept on the phone. SWR sweep's row is a link to its own page, amber while a sweep runs. PSKReporter's feed
// is stood in for: the page's socket goes nowhere, so neither this test nor CI subscribes to the real one.
// node webapp/tests/test_tools_menu.js holds the menu's lines and test_pskr_core.js the list's rules; this
// holds the wiring.
'use strict';
const { run, check, until } = require('./harness');

const T = new Date(Date.now() - 5 * 60000).toISOString().slice(0, 19) + 'Z';  // observed five minutes ago
const fig = (value, display, units) => ({ value, display, units: units || null });
const SOLAR = {
  schema_version: 2, observed_utc: T,
  current: {
    solarflux: fig(151.4, '151', 'SFU'), sunspots: fig(36, '36'), aindex: fig(9, '9'), kindex: fig(2.33, '2.33'), xray: fig(null, 'B3.8'),
    solarwind: fig(412.6, '412.6', 'km/s'), magneticfield: fig(-3, '-3.0 nT', 'nT'), geomagfield: fig(0, 'Quiet', 'G-scale'),
    signalnoise: fig(null, 'S1-S2'), muf: fig(null, '--', 'MHz'),
  },
  bands: [['80m-40m', 'Fair', 'Good'], ['30m-20m', 'Good', 'Good'], ['17m-15m', 'Good', 'Poor'], ['12m-10m', 'Fair', 'Bogus']]
    .map(([name, day, night]) => ({ name, day: { conditions: day }, night: { conditions: night } })),
};

run(async (st) => {
  const solar = [], noaa = [], feeds = [];
  const A = await st.browser('A', {
    route: async (ctx) => {
      await ctx.route('https://solar.w5mmw.net/**', (r) => {
        const p = new URL(r.request().url()).pathname;
        solar.push(p);
        return p === '/solar.json' ? r.fulfill({ contentType: 'application/json', body: JSON.stringify(SOLAR) }) : r.fulfill({ status: 404, body: '' });
      });
      // The NOAA requests the card made before it read this file: none remains.
      await ctx.route('https://services.swpc.noaa.gov/**', (r) => { noaa.push(r.request().url()); return r.fulfill({ status: 404, body: '' }); });
      // Never connected to the server: the socket opens and hears nothing, so the page stays "connecting…".
      await ctx.routeWebSocket(/mqtt\.pskreporter\.info/, (ws) => { feeds.push(ws.url()); });
    },
  });
  const call = (await st.station()).call;

  // The file alone: the feed is also wanted on any tab for a while after the station transmits (PskrCore.wanted()), and
  // the script's QSO keys when it will, so the feed was open here in one run of four on a slow runner (2026-12-21).
  check('band conditions are not read before Tools is shown', solar.length === 0, solar);
  await A.click('button[data-view=tools]');
  const line = (page) => A.textContent('#toolsRoot .navrow[data-page=' + page + '] .navtext');
  const showing = () => A.evaluate(() => [...document.querySelectorAll('#view-tools .setpage')].filter((p) => !p.hidden).map((p) => p.getAttribute('data-page')).join(' '));
  // Listen's row is a Hermes-Lite 2's, and this station's radio is a QMX (test_listen.js has the other case).
  check('Tools opens on its menu: Who hears me, Band conditions, SWR sweep', (await showing()) === 'root'
    && (await A.evaluate(() => [...document.querySelectorAll('#toolsRoot .navrow')].filter((r) => !r.hidden)
      .map((r) => r.querySelector('.navmain').textContent).join('|'))) === 'Who hears me|Band conditions|SWR sweep');

  // ---- the menu's lines ----
  const wxLine = await until(async () => { const t = await line('wx'); return /^SFI/.test(t) ? t : null; }, 10000);
  check('the first show reads the file, and the menu says SFI and K with their age', /^SFI 151 · K 2\.3 · 5 ?m\w* ago$/.test(wxLine || ''), wxLine);
  check('one file, read once, and nothing from NOAA', solar.join() === '/solar.json' && noaa.length === 0, [solar, noaa]);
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

  // ---- Band conditions, and back ----
  await A.click('#toolsRoot .navrow[data-page=wx]');
  check('its row opens the Band conditions page, focus on its title', (await showing()) === 'wx'
    && await A.evaluate(() => document.activeElement === document.querySelector('#toolsp-wx h2')));
  const wx = await until(() => A.evaluate(() => {
    const cells = (sel) => [...document.querySelectorAll(sel)].map((r) => [...r.children].map((c) => c.textContent));
    const bands = cells('#condxBands .cxrow'), rows = cells('#condxRows .swrow');
    return bands.length === 5 && rows.length ? { bands, rows, note: document.getElementById('condxNote').textContent } : null;
  }), 10000);
  check('the page draws each band by day and night, under its heads', !!wx && JSON.stringify(wx.bands) === JSON.stringify(
    [['Band', 'Day', 'Night'], ['80–40 m', 'Fair', 'Good'], ['30–20 m', 'Good', 'Good'], ['17–15 m', 'Good', 'Poor'], ['12–10 m', 'Fair', '–']]), wx && wx.bands);
  check('a verdict that is not Good, Fair or Poor is not shown as one', await A.evaluate(() =>
    [...document.querySelectorAll('#condxBands .cx')].map((c) => c.className.replace('cx cx-', '')).join(' ')) === 'fair good good good good poor fair none');
  check('and the indices, a unit added once and a figure the file has none for left out', !!wx && JSON.stringify(wx.rows) === JSON.stringify(
    [['Solar flux (SFI)', '151 SFU'], ['Sunspots', '36'], ['A-index', '9'], ['K-index', '2.33'], ['X-ray', 'B3.8'], ['Solar wind', '412.6 km/s'],
      ['Bz', '-3.0 nT'], ['Geomagnetic field', 'Quiet'], ['Noise', 'S1-S2']]), wx && wx.rows);
  check('with their age, from when they were observed', !!wx && /^5 ?m\w* ago$/.test(wx.note), wx && wx.note);
  check('and who they are from, with a link', await A.evaluate(() => {
    const p = document.querySelector('#toolsp-wx .cxcredit');
    return p.textContent === 'Band conditions by W5MMW (solar.w5mmw.net), from NOAA SWPC data.'
      && [...p.querySelectorAll('a')].map((a) => a.getAttribute('href') + ' ' + a.target + ' ' + a.rel).join('|') === 'https://solar.w5mmw.net/ _blank noopener';
  }));
  await A.click('#toolsp-wx .setback');
  check('Back returns to the menu, focus on the row it came from', (await showing()) === 'root'
    && await A.evaluate(() => document.activeElement === document.querySelector('#toolsRoot .navrow[data-page=wx]')));
  await A.evaluate(() => showView('operate'));
  await A.click('button[data-view=tools]');
  check('a second show does not read the file again', solar.length === 1 && noaa.length === 0, [solar, noaa]);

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
