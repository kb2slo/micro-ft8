#!/usr/bin/env node
// The Decodes bar's Rows panel as a tap feels it (docs/architecture/webapp.md, Decode sort and filter, and Settings
// that live on the station), in one browser whose config replies come back 1.5 s after the station answered, as a
// busy link can hold them. A switch moves in the frame its tap is drawn in, and three taps in quick succession redraw
// the list once, after the last (ROWS_SETTLE_MS); two switches tapped in quick succession never jump back while the
// first one's re-read, which left the station before the second write landed, arrives. A tap on Sort's, Filter's or
// Rows' pill while its panel is open closes it unchanged.
// It times a tap to its frame and counts redraws in a settle window, so it runs with the processor to itself:
// check.sh: alone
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
  const A = await st.browser('A', { route: lateReplies, lag: false });  // its own late replies, and a count of redraws
  await A.evaluate(() => showView('operate'));
  await A.waitForSelector('#dvRows', { state: 'visible', timeout: 60000 });
  await A.click('#dvRows');
  await A.waitForSelector('#dvRowsSheet.open');

  // The redraw waits for the frame that shows the switch.
  await A.evaluate(() => {
    window.__redraws = [];
    window.__frames = [];
    const orig = window.renderDecodesNow;
    window.renderDecodesNow = function () { window.__redraws.push(performance.now()); return orig.apply(this, arguments); };
    const sw = document.querySelector('#dvRowsSheet [data-pref=show_bearing]');
    // On the sheet, capturing: it runs before the switch's own handler, so the tap's time is before anything it does.
    document.getElementById('dvRowsSheet').addEventListener('click', (ev) => {
      if (window.__tapAt || ev.target.closest('[data-pref]') !== sw) return;
      window.__tapAt = performance.now();
      requestAnimationFrame((t) => { window.__frames.push(t); window.__checkedInTap = sw.getAttribute('aria-checked'); });
    }, true);
  });
  await A.click('#dvRowsSheet [data-pref=show_bearing]');
  // The second tap right after, before the first one's re-read is back; a third, and back, on another switch.
  await A.click('#dvRowsSheet [data-pref=queue_marks]');
  await A.click('#dvRowsSheet [data-pref=show_sent]');
  await A.click('#dvRowsSheet [data-pref=show_sent]');
  const lastTap = await A.evaluate(() => performance.now());
  await sleep(800);
  const t = await A.evaluate(() => ({ tap: window.__tapAt, frame: window.__frames[0], redraws: window.__redraws.slice(),
    checked: window.__checkedInTap }));
  check('the switch is on in the first frame after the tap', t.checked === 'true', t);
  const after = t.redraws.filter((r) => r >= t.tap);
  check('four quick taps redraw the list once, after the last', after.length === 1 && after[0] > lastTap, { after, lastTap });

  // Neither switch jumps back while the re-reads come in late.
  const seen = [];
  const end = Date.now() + 5000;
  while (Date.now() < end) {
    seen.push(await A.evaluate(() => [
      document.querySelector('#dvRowsSheet [data-pref=show_bearing]').getAttribute('aria-checked'),
      document.querySelector('#dvRowsSheet [data-pref=queue_marks]').getAttribute('aria-checked')].join()));
    await sleep(50);
  }
  const bad = seen.filter((v) => v !== 'true,false');
  check('over 5 s of late replies, the two switches stay as tapped', bad.length === 0, [...new Set(seen)]);
  const c = await st.station();
  check('the station holds both', c.show_bearing === '1' && c.queue_marks === '0', c);
  check('and the page agrees once nothing is pending', await A.evaluate(() =>
    Object.keys(ConfigUi.prefPending).length === 0 && showBearing === true && showQueueMarks === false));

  // The open panel's own pill closes it. It sits under the panel's clear layer, so the tap goes where it is drawn.
  await A.keyboard.press('Escape');
  await A.waitForSelector('#dvRowsSheet', { state: 'hidden' });
  const tapPill = async (id) => {
    const r = await A.evaluate((x) => { const b = document.getElementById(x).getBoundingClientRect();
      return { x: b.left + b.width / 2, y: b.top + b.height / 2 }; }, id);
    await A.mouse.click(r.x, r.y);
  };
  for (const [pill, sheet] of [['dvSort', 'dvSortSheet'], ['dvFilter', 'dvFilterSheet'], ['dvRows', 'dvRowsSheet']]) {
    await A.click('#' + pill);
    await A.waitForSelector('#' + sheet + '.open');
    if (pill === 'dvFilter') await A.click('#dvFilterSheet [data-key=reply]');  // a tick not applied
    await tapPill(pill);
    const shut = await until(() => A.evaluate((x) => document.getElementById(x).hidden, sheet), 2000);
    check('a tap on ' + pill + ' while its panel is open closes it', shut);
  }
  check('the tick made before closing Filter that way is not applied', await A.evaluate(() => !decodeView.reply));
});
