#!/usr/bin/env node
// The radio drawer's other bands (docs/architecture/webapp.md, Band and frequency: Also listening on), in two
// browsers on one simulated station: a QMX has no such row; an HL2 has a chip for each active band but the
// operating one; turning one on asks first, saying the station is receive only while it listens to two bands and
// what the change ends, and a "no" writes nothing; a "yes" writes rx_bands and the other browser shows it; a tap
// on another band switches to it, the HL2 having two receivers; turning one off asks nothing; and a refusal from
// the station shows its reason and leaves the chips as the station holds them.
// node webapp/tests/test_channels.js holds the model; this holds the wiring.
'use strict';
const { run, check, until, sleep } = require('./harness');

const chips = (p) => p.evaluate(() => document.getElementById('opRxBands').hidden ? 'hidden'
  : [...document.querySelectorAll('#opRxBandChips .lsnchip')]
    .map((b) => b.dataset.n + (b.getAttribute('aria-pressed') === 'true' ? '+' : '-')).join(' '));
const rxBands = async (st) => (await st.station()).rx_bands;

run(async (st) => {
  const A = await st.browser('A');
  const B = await st.browser('B');
  for (const p of [A, B]) await p.evaluate(() => { showView('operate'); setDrawerOpen(true); });
  check('a QMX has no other bands to listen to', (await chips(A)) === 'hidden', await chips(A));

  await st.put('radio=6\nactive_bands=40 30 20\n');
  for (const p of [A, B]) await p.evaluate(() => ConfigUi.loadConfig());
  const band = await A.evaluate(() => BANDS[operatingBandIdx(lastCfg)].n);
  const others = [40, 30, 20].filter((n) => n !== band);
  const none = others.map((n) => n + '-').join(' ');
  check('an HL2 has a chip per active band but the operating one, none on', (await chips(A)) === none, await chips(A));

  const [first, second] = others;
  await A.click('#opRxBandChips .lsnchip[data-n="' + first + '"]');
  check('turning a band on asks first', await until(() => A.isVisible('#askSheet'), 3000));
  const asked = await A.textContent('#askSheet');
  check('and says the station is receive only meanwhile', /receive only while it listens to two bands/.test(asked), asked);
  await A.click('#askNo');
  await sleep(300);
  check('a no writes nothing', !(await rxBands(st)) && (await chips(A)) === none, [await rxBands(st), await chips(A)]);

  await A.click('#opRxBandChips .lsnchip[data-n="' + first + '"]');
  await until(() => A.isVisible('#askSheet'), 3000);
  await A.click('#askOk');
  check('a yes writes the band', await until(async () => (await rxBands(st)) === String(first), 5000), await rxBands(st));
  const one = others.map((n) => n + (n === first ? '+' : '-')).join(' ');
  check('its chip is on', await until(async () => (await chips(A)) === one, 5000), await chips(A));
  await B.evaluate(() => ConfigUi.loadConfig());
  check('and on in the other browser', await until(async () => (await chips(B)) === one, 5000), await chips(B));
  check('whose note says how to transmit again',
    /Receive only while .* is listened to too/.test(await B.textContent('#opRxBandNote')), await B.textContent('#opRxBandNote'));

  await A.click('#opRxBandChips .lsnchip[data-n="' + second + '"]');
  await until(() => A.isVisible('#askSheet'), 3000);
  await A.click('#askOk');
  check('a tap on another band switches to it', await until(async () => (await rxBands(st)) === String(second), 5000),
    await rxBands(st));

  await A.click('#opRxBandChips .lsnchip[data-n="' + second + '"]');
  check('turning it off writes none', await until(async () => (await rxBands(st)) === '', 5000), await rxBands(st));
  check('and asks nothing', !(await A.isVisible('#askSheet').catch(() => false)));
  check('the chips are all off again', await until(async () => (await chips(A)) === none, 5000), await chips(A));

  // The station refuses: its reason is shown, and the chips stay as the station holds them.
  await A.route(st.origin + '/api/config', (r) => r.request().method() !== 'PUT' ? r.continue()
    : r.fulfill({ status: 400, contentType: 'application/json', body: '{"ok":false,"why":"3.573 MHz: more bands than the HL2\'s receivers in use"}' }));
  let said = '';
  A.once('dialog', (d) => { said = d.message(); d.accept(); });
  await A.click('#opRxBandChips .lsnchip[data-n="' + first + '"]');
  await until(() => A.isVisible('#askSheet'), 3000);
  await A.click('#askOk');
  check('a refusal shows the station\'s reason', await until(() => /more bands than the HL2/.test(said), 5000), said);
  check('and the chips stay off', await until(async () => (await chips(A)) === none, 5000), await chips(A));
});
