#!/usr/bin/env node
// The heard-you mark on decodes (docs/architecture/webapp.md, Who hears me), in one browser on a simulated station:
// a PSKReporter spot of us by a decode's sender, on that decode's band, marks its rows "Heard you 3m ago"; one on
// another band, or older than half an hour, does not. Settings' Mark stations that heard you (PSKReporter), off,
// takes the mark away, and the station keeps the switch. The feed is not reached: the spots go into the page's own
// copy (PskrLive.state()) as the feed's would.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const A = await st.browser('A');
  await A.evaluate(() => showView('operate'));

  // A sender on the list, and its slot's band.
  const pickSender = () => A.evaluate(() => {
    for (const slot of decodeSlots) {
      for (const d of slot) {
        const call = extractSenderCall(d.x);
        if (call && !d.me) return { call, band: slotBandName(slot) };
      }
    }
    return null;
  });
  const got = await until(pickSender, 60000);
  check('the simulator lists a decode with a sender', !!got);
  const { call, band } = await pickSender();
  check('its band is known', /^\d+c?m$/.test(band), band);
  const other = band === '20m' ? '40m' : '20m';

  const spot = (rx, b, agoMs) => A.evaluate(([rx, b, agoMs]) => {
    PskrCore.addSpots(PskrLive.state(), [{ rx, grid: '', band: b, mode: 'FT8', snr: -12, hz: 0, t: Date.now() - agoMs }]);
    renderDecodes();
  }, [rx, b, agoMs]);
  // The heard-you mark of each listed row from that sender ('' for none), found by the decode each row draws.
  const heardOn = () => A.evaluate((call) => {
    const byId = {};
    decodeSlots.forEach((slot) => slot.forEach((d) => { byId[d.id] = d; }));
    return [...document.querySelectorAll('#opDecodeRows .drow')]
      .filter((r) => { const d = byId[r.dataset.id]; return d && extractSenderCall(d.x) === call; })
      .map((r) => (r.querySelector('.wflag-heard') || {}).textContent || '');
  }, call);

  check('a station on PSKReporter state', await until(() => A.evaluate(() => !!PskrLive.state()), 5000));
  await spot(call, other, 2 * 60000);
  await spot(call, band, 40 * 60000);
  await A.waitForTimeout(500);
  const none = await heardOn();
  check('a spot on another band, or 40 minutes old, marks nothing', none.length > 0 && none.every((t) => t === ''), none);

  await spot(call, band, 3.5 * 60000);
  const marked = await until(async () => (await heardOn()).some((t) => t === 'Heard you 3m ago'), 5000);
  check("a spot on the decode's band 3½ minutes ago reads Heard you 3m ago", marked, await heardOn());

  // The switch off: no mark, and the station keeps it.
  await A.settings('device');
  check('the switch starts On', await A.isChecked('#show_heard_marks'));
  await A.click('label:has(#show_heard_marks)');
  check('the station holds heard_marks=0', await until(async () => (await st.station()).heard_marks === '0', 5000),
    await st.station());
  await A.evaluate(() => showView('operate'));
  check('no row carries the mark', await until(async () => (await A.$$('#opDecodeRows .wflag-heard')).length === 0, 5000));

  // A second browser reads the station's switch.
  const B = await st.browser('B');
  await B.settings('device');
  check('B shows the switch off', !(await B.isChecked('#show_heard_marks')));

  // Back on: the mark returns.
  await A.settings('device');
  await A.click('label:has(#show_heard_marks)');
  check('the station holds heard_marks=1', await until(async () => (await st.station()).heard_marks === '1', 5000));
  await A.evaluate(() => showView('operate'));
  check('on again: the mark is back', await until(async () => (await heardOn()).some((t) => /^Heard you \dm ago$/.test(t)), 15000),
    await heardOn());
});
