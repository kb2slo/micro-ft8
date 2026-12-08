#!/usr/bin/env node
// Two quick taps on a control that writes the station's config (docs/architecture/webapp.md, Settings that live on
// the station), in one browser whose config replies come back 1.5 s after the station answered, as a busy link can
// hold them: the second tap builds on the first, nothing on screen jumps back while the late replies come in, and
// the station ends where the screen says. The radio drawer's channel chips (FT4 on, then FT8 off: FT4 alone) and
// Settings' active bands (two bands ticked off).
'use strict';
const { run, check, until, sleep } = require('./harness');

run(async (st) => {
  const lateReplies = async (ctx) => {
    await ctx.route(st.origin + '/api/config', async (r) => {
      if (r.request().method() !== 'GET') return r.continue();
      const resp = await r.fetch();  // the station's answer as of now
      const body = await resp.text();
      await sleep(1500);
      return r.fulfill({ status: resp.status(), headers: resp.headers(), body });
    });
  };
  const A = await st.browser('A', { route: lateReplies });
  // Watches a state for `ms`, every 50 ms, and returns each distinct value seen in order.
  const watch = async (fn, ms) => {
    const seen = [];
    const end = Date.now() + ms;
    while (Date.now() < end) {
      const v = await A.evaluate(fn);
      if (seen[seen.length - 1] !== v) seen.push(v);
      await sleep(50);
    }
    return seen;
  };

  // The channel chips, on the operating band (20 m, where FT8 and FT4 fit the radio's window together).
  const band = await A.evaluate(() => operatingBandIdx(lastCfg));
  check('the station listens to FT8 alone to start', (await st.station())['listen' + band] === undefined
    || (await st.station())['listen' + band] === '1', await st.station());
  await A.evaluate(() => { showView('operate'); setDrawerOpen(true); });
  await A.waitForSelector('#opListenChips .lsnchip[data-mode=FT4]', { state: 'visible' });
  const chips = () => [...document.querySelectorAll('#opListenChips .lsnchip')]
    .map((b) => b.dataset.mode + (b.getAttribute('aria-pressed') === 'true' ? '+' : '-')).join(' ');
  await A.click('#opListenChips .lsnchip[data-mode=FT4]');
  await sleep(150);
  check('no confirmation was asked', !(await A.isVisible('#askSheet').catch(() => false)));
  await A.click('#opListenChips .lsnchip[data-mode=FT8]');
  // Dropping FT8 ends the simulator's FT8 QSO, so the station asks: the second tap was worked out from the first.
  // Before laying a write over the config (beginConfigWrite()), it was worked out from FT8 alone and did nothing.
  const asked = await until(() => A.isVisible('#askSheet'), 3000);
  check('the second tap asks to end the FT8 QSO', asked && /Change channels/.test(await A.textContent('#askSheet')));
  await A.click('#askOk');
  const seenChips = await watch(chips, 5000);
  check('the chips end on FT4 alone', seenChips[seenChips.length - 1] === 'FT8- FT4+', seenChips);
  check('and never go back on the way', !seenChips.some((v, i) => seenChips.indexOf(v) < i), seenChips);
  const listen = await until(async () => (await st.station())['listen' + band] === '2', 5000);
  check('the station listens to FT4 alone', listen, (await st.station())['listen' + band]);
  await A.evaluate(() => setDrawerOpen(false));

  // Settings' active bands: two ticks off in quick succession.
  await A.settings('radio');
  await A.waitForSelector('#bandList .bandactive[data-n="40"]');
  // The line under the radio select names the radio the bands are kept for (the station's radio_id).
  check('Radio & bands names the radio its settings are kept for',
    /kept for this radio: .*0123-ABCD\.$/.test(await A.evaluate(() => document.getElementById('radioKept').textContent)));
  const ticks = () => ['40', '30'].map((n) => document.querySelector('#bandList .bandactive[data-n="' + n + '"]').checked ? 1 : 0).join('');
  check('40 m and 30 m start ticked', (await A.evaluate(ticks)) === '11');
  await A.click('#bandList label:has(.bandactive[data-n="40"])');
  await A.click('#bandList label:has(.bandactive[data-n="30"])');
  const seenTicks = await watch(ticks, 5000);
  check('both stay off while the late replies come in', seenTicks.join() === '00', seenTicks);
  const bands = await until(async () => {
    const a = String((await st.station()).active_bands || '').split(/[ ,]+/);
    return a.length > 1 && a.indexOf('40') < 0 && a.indexOf('30') < 0;
  }, 5000);
  check('the station has neither', bands, (await st.station()).active_bands);
});
