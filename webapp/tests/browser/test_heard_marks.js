#!/usr/bin/env node
// The heard-you mark on decodes (docs/architecture/webapp.md, Who hears me), in one browser on a simulated station:
// a PSKReporter spot of us by a decode's sender, on that decode's band, marks its rows "Heard you (-12 dB) 3m ago";
// one with no SNR, "Heard you 3m ago"; one on
// another band, or older than half an hour, does not. The Rows panel's Heard you, off,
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
  if (!got) return;
  const { call, band } = got;  // the one found: a second look is another moment's list
  check('its band is known', /^\d+c?m$/.test(band), band);
  const other = band === '20m' ? '40m' : '20m';

  // snr: what the report gave, -12 unless said; null for a report with none.
  const spot = (rx, b, agoMs, snr = -12) => A.evaluate(([rx, b, agoMs, snr]) => {
    PskrCore.addSpots(PskrLive.state(), [{ rx, grid: '', band: b, mode: 'FT8', snr, hz: 0, t: Date.now() - agoMs }]);
    renderDecodes();
  }, [rx, b, agoMs, snr]);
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
  const marked = await until(async () => (await heardOn()).some((t) => t === 'Heard you (-12 dB) 3m ago'), 5000);
  check("a spot at -12 dB on the decode's band 3½ minutes ago reads Heard you (-12 dB) 3m ago", marked, await heardOn());
  const counts = await until(() => A.evaluate(() => { refreshVisibleAgo(); return [...document.querySelectorAll('#opDecodeRows .wflag-heard')]
    .every((e) => /^Heard you \(-12 dB\) \dm ago$/.test(e.textContent)); }), 3000);
  check('the age ticks on and keeps the SNR', counts, await heardOn());
  await spot(call, band, 60000, null);
  const plain = await until(async () => (await heardOn()).some((t) => t === 'Heard you 1m ago'), 5000);
  check('a newer spot with no SNR reads Heard you 1m ago', plain, await heardOn());

  // The switch off: no mark, and the station keeps it.
  check('the switch starts On', await A.rowsOn('heard_marks'));
  await A.rowsTap('heard_marks');
  check('the station holds heard_marks=0', await until(async () => (await st.station()).heard_marks === '0', 5000),
    await st.station());
  check('no row carries the mark', await until(async () => (await A.$$('#opDecodeRows .wflag-heard')).length === 0, 5000));

  // A second browser reads the station's switch.
  const B = await st.browser('B');
  check('B shows the switch off', !(await B.rowsOn('heard_marks')));

  // Back on: the mark returns.
  await A.rowsTap('heard_marks');
  check('the station holds heard_marks=1', await until(async () => (await st.station()).heard_marks === '1', 5000));
  check('on again: the mark is back', await until(async () => (await heardOn()).some((t) => /^Heard you (\(-12 dB\) )?\dm ago$/.test(t)), 15000),
    await heardOn());
});
