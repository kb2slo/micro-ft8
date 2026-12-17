#!/usr/bin/env node
// An HL2's bands in the radio drawer (docs/architecture/webapp.md, Band and frequency: the CQ band and the other
// bands), in two browsers on one simulated station: a QMX has no CQ band label; on an HL2 a tap on a band already
// listened to makes it the CQ band with one write, cq_band, asking nothing and moving neither the radio's band
// nor what is listened to, and the other browser shows it; the radio's own band is then the other band, whose
// channels its own row sets; the call
// button names the band and posts its dial; an other band is set RX and back, seen in the other browser; and a
// tap on a decode, and a CQ, on a band set receive only are refused with the station's reason.
// node webapp/tests/test_channels.js holds the model; this holds the wiring.
'use strict';
const { run, check, until, sleep } = require('./harness');

const grid = (p) => p.evaluate(() => [...document.querySelectorAll('#opBandGrid .bandbtn.on')].map((b) => b.textContent).join(' '));
const chips = (p) => p.evaluate(() => [...document.querySelectorAll('#opRxBandChips .lsnchip')]
  .map((b) => b.dataset.n + (b.getAttribute('aria-pressed') === 'true' ? '+' : '-')).join(' '));
const states = (p) => p.evaluate(() => [...document.querySelectorAll('#opRxBandStates .rxstate')]
  .map((r) => r.dataset.n + ':' + r.querySelector('.rxtxbtn.on').textContent).join(' '));
const modes = (p, n) => p.evaluate((m) => [...document.querySelectorAll('#opRxBandStates .rxstate[data-n="' + m + '"] .rxmodebtn.on')]
  .map((b) => b.textContent).join('+'), n);

run(async (st) => {
  const A = await st.browser('A');
  const B = await st.browser('B');
  for (const p of [A, B]) await p.evaluate(() => { showView('operate'); setDrawerOpen(true); });
  check('a QMX has no CQ band label', !(await A.isVisible('#opBandGridLbl')));

  await st.put('radio=6\nactive_bands=40 30 20\n');
  for (const p of [A, B]) await p.evaluate(() => ConfigUi.loadConfig());
  check('an HL2 labels the band grid CQ band', await until(() => A.isVisible('#opBandGridLbl'), 3000)
    && (await A.textContent('#opBandGridLbl')) === 'CQ band');
  const radio = await A.evaluate(() => BANDS[radioBandIdx(lastCfg)]);
  const other = [40, 30, 20].filter((n) => n !== radio.n)[0];
  const otherIdx = await A.evaluate((n) => BANDS.filter((b) => b.n === n)[0].i, other);
  await st.put('rx_bands=' + other + '\n');
  for (const p of [A, B]) await p.evaluate(() => ConfigUi.loadConfig());
  check('the CQ band is the radio\'s until one is chosen', (await grid(A)) === radio.name, await grid(A));

  // A band already listened to: one write, no question, nothing else moved.
  const puts = [];
  A.on('request', (r) => { if (new URL(r.url()).pathname === '/api/config' && r.method() === 'PUT') puts.push(r.postData()); });
  const cqPosts = [];
  A.on('request', (r) => { if (new URL(r.url()).pathname === '/api/cq' && r.method() === 'POST') cqPosts.push(r.postData()); });
  await A.click('#opBandGrid .bandbtn[data-i="' + otherIdx + '"]');
  check('choosing it writes cq_band', await until(async () => String((await st.station()).cq_band) === String(otherIdx), 5000),
    (await st.station()).cq_band);
  check('and that alone', puts.length === 1 && puts[0].trim() === 'cq_band=' + otherIdx, puts);
  check('with no question', !(await A.isVisible('#askSheet').catch(() => false)));
  const held = await st.station();
  check('the radio\'s band and what is listened to are as they were',
    String(held.band_sel) === String(radio.i) && held.rx_bands === String(other), [held.band_sel, held.rx_bands]);
  await A.evaluate(() => setDrawerOpen(true));
  check('the grid marks it', await until(async () => (await grid(A)) === other + 'm', 5000), await grid(A));
  await B.evaluate(() => ConfigUi.loadConfig());
  check('and in the other browser', await until(async () => (await grid(B)) === other + 'm', 5000), await grid(B));
  check('where the radio\'s own band is now the other band',
    await until(async () => (await chips(B)).split(' ').includes(radio.n + '+'), 5000), await chips(B));

  // The call button names the band, and posts the CQ band's dial.
  check('the call button names the band', (await A.textContent('#cqCallFt8')).trim() === 'CQ ' + other + 'm FT8',
    await A.textContent('#cqCallFt8'));
  const dial = await A.evaluate(() => cqChannelFor(lastCfg, 'FT8').dial_hz);
  await A.click('#cqCallFt8');
  check('and calls on its dial', await until(() => cqPosts.length === 1, 3000) && cqPosts[0] === 'FT8 ' + dial, [cqPosts, dial]);
  await sleep(300);

  // The other band's own channels, set from its row without making it the CQ band.
  check('the other band\'s row shows its channels', (await modes(A, radio.n)) === 'FT8', await modes(A, radio.n));
  await A.click('#opRxBandStates .rxstate[data-n="' + radio.n + '"] .rxmodebtn[data-mode="FT4"]');
  check('FT4 there writes that band\'s listen', await until(async () => String((await st.station())['listen' + radio.i]) === '3', 5000),
    (await st.station())['listen' + radio.i]);
  await B.evaluate(() => ConfigUi.loadConfig());
  check('and the other browser shows both', await until(async () => (await modes(B, radio.n)) === 'FT8+FT4', 5000), await modes(B, radio.n));
  await A.click('#opRxBandStates .rxstate[data-n="' + radio.n + '"] .rxmodebtn[data-mode="FT8"]');
  // The simulated station may have a QSO queued on its band's FT8: dropping that channel then asks first.
  if (await until(() => A.isVisible('#askSheet'), 1500)) {
    check('dropping a channel with a QSO on it asks, naming the band', /Change channels on /.test(await A.textContent('#askSheet')),
      await A.textContent('#askSheet'));
    await A.click('#askOk');
  }
  check('FT8 off leaves FT4 alone', await until(async () => String((await st.station())['listen' + radio.i]) === '2', 5000),
    (await st.station())['listen' + radio.i]);
  check('the CQ band is as it was', String((await st.station()).cq_band) === String(otherIdx));
  await st.put('listen' + radio.i + '=1\n');
  for (const p of [A, B]) await p.evaluate(() => ConfigUi.loadConfig());

  // The other band RX, and back.
  check('the other band starts RX/TX', (await states(A)) === radio.n + ':RX/TX', await states(A));
  await A.click('#opRxBandStates .rxstate[data-n="' + radio.n + '"] .rxstatebtn[data-rxonly="1"]');
  // The simulated station may have a QSO queued on its band by now: making the band receive only then asks.
  if (await until(() => A.isVisible('#askSheet'), 1500)) {
    check('with a QSO queued there it asks first', /receive only\?/.test(await A.textContent('#askSheet')), await A.textContent('#askSheet'));
    await A.click('#askOk');
  }
  check('RX writes rx_only_bands', await until(async () => (await st.station()).rx_only_bands === String(radio.n), 5000),
    (await st.station()).rx_only_bands);
  await B.evaluate(() => ConfigUi.loadConfig());
  check('the other browser shows it', await until(async () => (await states(B)) === radio.n + ':RX', 5000), await states(B));
  check('and its note says the station never transmits there',
    /never transmits there/.test(await B.textContent('#opRxBandNote')), await B.textContent('#opRxBandNote'));

  // The simulated station's channel is on the radio's band, now receive only: a reply and a CQ there are refused.
  const refused = await A.evaluate(async () => {
    const r = await MicroFT8Pairing.authFetch('/api/queue/reply', { method: 'POST', body: '1' });
    return (await r.json()).why;
  });
  check('a reply on a receive-only band is refused with its reason', refused === radio.name + ' is receive only', refused);
  await A.click('#opBandGrid .bandbtn[data-i="' + radio.i + '"]');
  check('and it cannot be made the CQ band while it is',
    await until(async () => /is receive only/.test(await A.textContent('#opToast')), 3000), await A.textContent('#opToast'));
  check('which writes nothing', String((await st.station()).cq_band) === String(otherIdx), (await st.station()).cq_band);

  await A.click('#opRxBandStates .rxstate[data-n="' + radio.n + '"] .rxstatebtn[data-rxonly="0"]');
  check('RX/TX writes it back', await until(async () => (await st.station()).rx_only_bands === '', 5000),
    (await st.station()).rx_only_bands);
});
