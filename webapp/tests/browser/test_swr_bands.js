#!/usr/bin/env node
// The SWR sweep page's band boxes (docs/architecture/webapp.md, The SWR sweep), in one browser on a simulated
// station: a band the station holds as receive only is greyed, reads RX only and cannot be ticked, so a sweep
// never asks for one, which the station would refuse whole; the others are as Settings has them, and a run's
// request names only the ticked ones. node webapp/tests/test_swr_core.js holds the rule; this holds the wiring.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  await st.put('rx_only_bands=30 17');
  check('the station holds 30 m and 17 m as receive only', await until(async () => (await st.station()).rx_only_bands === '30 17', 5000),
    (await st.station()).rx_only_bands);
  const A = await st.browser('A');
  const starts = [];
  await A.route('**/api/swr/start', (r) => { starts.push(r.request().postData()); return r.fulfill({ contentType: 'application/json', body: '{"ok":false,"why":"held by the test"}' }); });
  await A.goto(st.origin + '/app/swr.html');
  await A.waitForSelector('#bands label.rxonly');
  const boxes = () => A.evaluate(() => [...document.querySelectorAll('#bands label')].map((l) => {
    const cb = l.querySelector('input');
    return { n: cb.getAttribute('data-n'), text: l.textContent.trim(), disabled: cb.disabled, checked: cb.checked };
  }));
  let b = await boxes();
  const rx = b.filter((x) => x.disabled);
  check('30 m and 17 m are greyed and read RX only', rx.map((x) => x.n).join(' ') === '30 17' && rx.every((x) => /RX only$/.test(x.text) && !x.checked), rx);
  check('no other band is', b.filter((x) => !x.disabled).every((x) => !/RX only/.test(x.text)) && b.filter((x) => !x.disabled).length === b.length - 2, b);
  await A.click('#bands label.rxonly', { force: true });
  b = await boxes();
  check('a tap on a receive-only band does not tick it', b.filter((x) => x.disabled).every((x) => !x.checked), b);

  // Only 40 m and 20 m ticked: the request names those two ranges and no receive-only band.
  await A.evaluate(() => document.querySelectorAll('#bands input').forEach((cb) => {
    const want = cb.getAttribute('data-n') === '40' || cb.getAttribute('data-n') === '20';
    if (!cb.disabled && cb.checked !== want) cb.click();
  }));
  await A.click('#run');
  check('Run asks the station once', await until(() => starts.length === 1, 5000), starts);
  check('for 40 m and 20 m alone', /^7000-7300-\d+,14000-14350-\d+$/.test(starts[0] || ''), starts[0]);
  check('and afterwards the receive-only boxes are still greyed',
    (await boxes()).filter((x) => x.disabled).map((x) => x.n).join(' ') === '30 17', await boxes());
});
