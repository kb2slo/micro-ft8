#!/usr/bin/env node
// Settings › Radio & bands, Transmit power (docs/architecture/hl2.md, Transmit), in two browsers on one simulated
// station: there is no control for a QMX, nor for an HL2 on firmware that does not transmit on one, and the Radio
// menu then says receive only; on firmware that does, the control offers the levels up to that firmware's cap; a
// pick is written to the station and the other browser shows it; and a level the station refuses (one over the
// cap, as the main board refuses it: station_hl2_power_refusal()) says why and puts the control back. And when the
// station says a transmission read under its setting (hl2_tx_low_mw), the radio bar says so in both browsers,
// until the station stops saying it. Settings › Amplifier shows a QMX's PTT outputs and SWR-protection recovery
// for a QMX alone: an HL2 keys an amplifier with nothing to set, and Min TX delay is both radios'. And Operate's
// Tune is offered for an HL2 that can be keyed, on firmware that transmits on one, and for no other HL2.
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
  const ampPage = (p) => p.evaluate(() => {
    const on = (id) => !document.getElementById(id).hidden;
    return [on('ampDetail'), on('ampQmxKeying'), on('ampHl2Keying'), on('ampQmxSwrGuard')].join(' ');
  });
  await st.put('amp=1\n');
  await reload(A);
  check('with the amplifier on, a QMX has its PTT outputs and its SWR-protection recovery', await ampPage(A) === 'true true false true', await ampPage(A));

  await st.put('radio=6\n');
  await reload(A);
  s = await shown(A);
  check('nor has an HL2 on firmware that does not transmit on one', s.hidden, s);
  check('which the Radio menu calls receive only', s.radio === 'Hermes-Lite 2 (receive only)', s.radio);
  check('an HL2 has neither: a line says how it keys an amplifier, and Min TX delay stays', await ampPage(A) === 'true false true false', await ampPage(A));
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

  // The HL2 streams and can be keyed; its last transmission on this band at this level read 0.21 W.
  const bar = (p) => p.evaluate(() => ({
    tone: document.getElementById('opRadioBar').className.split(' ')[0],
    sub: document.getElementById('rbSubText').textContent,
  }));
  const barIs = (p, tone, sub) => until(async () => { const v = await bar(p); return v.tone === tone && sub.test(v.sub); }, 5000);
  // Tune is offered on Ready's line in the radio drawer, as a QMX's is.
  const tuneOffered = async (p) => {
    await p.evaluate(() => { showView('operate'); setDrawerOpen(true); });
    const shown = await p.isVisible('#opTune');
    await p.evaluate(() => setDrawerOpen(false));
    return shown;
  };
  await st.put('hl2=streaming\n');
  await reload(A);
  await reload(B);
  check('an HL2 that reads as it should is ready', await barIs(A, 't-quiet', /ready/), await bar(A));
  check('and is offered Tune, as a QMX is', await until(() => tuneOffered(A), 5000) && await until(() => tuneOffered(B), 5000),
    [await tuneOffered(A), await tuneOffered(B)]);
  await st.put('hl2_tx_max_mw=0\n');
  await reload(A);
  check('on firmware that does not transmit on an HL2 there is no Tune to offer', !(await tuneOffered(A)), await bar(A));
  await st.put('hl2_tx_max_mw=1000\n');
  await reload(A);
  check('and with it back, Tune is', await until(() => tuneOffered(A), 5000), await bar(A));
  await st.put('hl2_tx_low_mw=210\n');
  await reload(A);
  await reload(B);
  check('output under the setting turns the radio bar amber, with what it read and what was set',
    await barIs(A, 't-amber', /^TX power low · reads 0\.21 W, set 0\.5 W$/), await bar(A));
  check('in the other browser too', await barIs(B, 't-amber', /^TX power low · reads 0\.21 W, set 0\.5 W$/), await bar(B));
  await st.put('hl2_tx_low_mw=0\n');
  await reload(A);
  await reload(B);
  check('and it goes when a transmission reads right', await barIs(A, 't-quiet', /ready/), await bar(A));
  // The HL2's temperature beside Ready, against the one it will not transmit over.
  await st.put('hl2_temp_c=34\nhl2_temp_max_c=50\n');
  await reload(A);
  await reload(B);
  check('the radio bar shows the HL2\'s temperature and its limit', await barIs(A, 't-quiet', /ready · 34C\/50C/), await bar(A));
  check('in the other browser too', await barIs(B, 't-quiet', /ready · 34C\/50C/), await bar(B));
  check('in both', await barIs(B, 't-quiet', /ready/), await bar(B));
});
