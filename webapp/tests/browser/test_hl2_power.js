#!/usr/bin/env node
// Settings › Radio & bands, Transmit power (docs/architecture/hl2.md, Transmit), in two browsers on one simulated
// station: there is no control for a QMX, nor for an HL2 on firmware that does not transmit on one, and the Radio
// menu then says receive only; on firmware that does, the control offers the levels up to that firmware's cap; a
// pick is written to the station and the other browser shows it; and a level the station refuses (one over the
// cap, as the main board refuses it: station_hl2_power_refusal()) says why and puts the control back.
// node webapp/tests/test_hl2_power.js holds the model; this holds the wiring.
'use strict';
const { run, check, until } = require('./harness');

const shown = (p) => p.evaluate(() => {
  const sel = document.getElementById('hl2_power_mw');
  return {
    hidden: document.getElementById('hl2Power').hidden,
    levels: Array.from(sel.options).map((o) => o.value),
    value: sel.value,
    label: sel.options[sel.selectedIndex] ? sel.options[sel.selectedIndex].textContent : '',
    radio: document.querySelector('#radio option[value="6"]').textContent,
  };
});
const reload = async (p) => {
  await p.evaluate(() => ConfigUi.loadConfig());
  await p.settings('radio');
};

run(async (st) => {
  const A = await st.browser('A');
  const B = await st.browser('B');
  await A.settings('radio');

  let s = await shown(A);
  check('a QMX has no Transmit power', s.hidden, s);

  await st.put('radio=6\n');
  await reload(A);
  s = await shown(A);
  check('nor has an HL2 on firmware that does not transmit on one', s.hidden, s);
  check('which the Radio menu calls receive only', s.radio === 'Hermes-Lite 2 (receive only)', s.radio);
  let r = await st.put('hl2_power_mw=500\n');
  check('and the station refuses a power there', r.status === 400 && /does not transmit/.test((await r.json()).why));

  // Firmware that transmits on an HL2, capped at 1 W; the station starts at the bench level.
  await st.put('hl2_tx_max_mw=1000\n');
  await st.put('hl2_power_mw=2\n');
  await reload(A);
  await reload(B);
  s = await shown(A);
  check('on firmware that transmits, the control shows', !s.hidden, s);
  check('with the levels up to the firmware\'s cap', s.levels.join(' ') === '2 100 500 1000', s.levels);
  check('at the bench level to start', s.value === '2' && /^Bench level/.test(s.label), s);
  check('and the Radio menu no longer says receive only', s.radio === 'Hermes-Lite 2', s.radio);

  await A.selectOption('#hl2_power_mw', '500');
  const took = await until(async () => (await st.station()).hl2_power_mw === '500', 5000);
  check('a pick is written to the station', took, (await st.station()).hl2_power_mw);
  s = await shown(A);
  check('and stays picked once the station has answered', s.value === '500' && s.label === '0.5 W', s);
  await reload(B);
  s = await shown(B);
  check('the other browser shows it', !s.hidden && s.value === '500', s);

  // A level the station will not take: over the cap, offered here only by a page older than the firmware.
  await A.evaluate(() => {
    const sel = document.getElementById('hl2_power_mw');
    sel.insertAdjacentHTML('beforeend', '<option value=5000>5 W</option>');
    sel.value = '5000';
    sel.dispatchEvent(new Event('change', { bubbles: true }));
  });
  const toast = await until(async () => (await A.toasts()).find((t) => /transmit power/i.test(t)), 5000);
  check('a level over the cap is refused, with the station\'s reason', /over the most this build transmits/.test(toast || ''), await A.toasts());
  s = await until(async () => { const v = await shown(A); return v.value === '500' ? v : null; }, 5000);
  check('and the control goes back to what the station holds', !!s && s.levels.join(' ') === '2 100 500 1000', await shown(A));
  check('which is unchanged', (await st.station()).hl2_power_mw === '500', (await st.station()).hl2_power_mw);
});
