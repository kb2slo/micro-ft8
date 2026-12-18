#!/usr/bin/env node
// A column of decodes per band (docs/architecture/webapp.md, A column per band), in two browsers on one simulated
// station listening to FT8 and FT4 on 40 m and 20 m: one 1100 px wide, one a phone's width. The wide one shows a
// column per band, in band order, each slot under its own band, and each column's own slot bars, a bar per channel
// with its parity and its count, in place of the top slot row on Operate; the other tabs keep the top row. A CQ called
// on 40 m turns 40 m's FT8 bar red, mutes every other, and its Sending line is in 40 m's column. The phone shows one
// column under the same bars, a row a band, stacked; with one band both show the top row and no rows of bars. node webapp/tests/test_band_columns.js holds the model.
'use strict';
const { run, check, until } = require('./harness');

const cols = (p) => p.evaluate(() => [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) => c.dataset.band + ':' +
  [...new Set([...c.querySelectorAll('.day > span:first-child')].map((d) => d.textContent.split(' ')[0]))].join(',')));
const heads = (p) => p.evaluate(() => [...document.querySelectorAll('#opColHeads .colhead')].map((h) => h.dataset.band + ': ' +
  [...h.querySelectorAll('.colbar')].map((b) => b.querySelector('.slottext').textContent.split(' ')[0] +
    (b.querySelector('.slotfill.tx') ? '!' : '') + (b.classList.contains('muted') ? '~' : '')).join(' ')));
const shown = (p, sel) => p.evaluate((s) => { const e = document.querySelector(s); return !!e && e.offsetParent !== null; }, sel);

run(async (st) => {
  await st.put('tries=20\ncq_tries=99\nradio=6\nchannels=FT8@14074 FT4@14080 FT8@7074 FT4@7047.5\nactive_bands=40 20 15 10\n');
  await st.put('hl2_tx_max_mw=1000\n');
  await st.put('hl2=streaming\n');
  const W = await st.browser('wide');
  await W.setViewportSize({ width: 1100, height: 800 });
  const N = await st.browser('phone');
  await N.setViewportSize({ width: 390, height: 780 });
  for (const p of [W, N]) await p.evaluate(() => showView('operate'));

  check('wide, two bands: a column per band, in band order',
    await until(async () => (await cols(W)).map((c) => c.split(':')[0]).join(' ') === '40m 20m', 8000), await cols(W));
  check("each column holds its own band's slots, and only those",
    await until(async () => (await cols(W)).join(' ') === '40m:40m 20m:20m', 45000), await cols(W));
  check('the columns are side by side', await W.evaluate(() => {
    const r = [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) => c.getBoundingClientRect());
    return r[0].right <= r[1].left + 1 && Math.abs(r[0].top - r[1].top) < 2 && r[0].width > 300;
  }));
  check('each column has its own bars, a bar per channel', (await heads(W)).map((h) => h.replace(/[!~]/g, '')).join(' | ') === '40m: FT8 FT4 | 20m: FT8 FT4', await heads(W));
  check('each with its parity', await until(() => W.evaluate(() =>
    [...document.querySelectorAll('#opColHeads .slotpar')].every((t) => /^[EO]$/.test(t.textContent)) &&
    document.querySelectorAll('#opColHeads .slotpar').length === 4), 5000));
  check("a bar counts its own channel's signals", await until(() => W.evaluate(() =>
    [...document.querySelectorAll('#opColHeads .slottext')].some((t) => /^FT8 (≈\d+\+?|quiet)$/.test(t.textContent))), 20000),
    await W.evaluate(() => [...document.querySelectorAll('#opColHeads .slottext')].map((t) => t.textContent)));
  check('the top slot row is gone on Operate', !(await shown(W, '#opSlotRow')));
  check('the bars stay over the list as it scrolls', await W.evaluate(() => {
    const v = document.getElementById('view-operate'); v.scrollTop = 400;
    const top = document.getElementById('opColHeads').getBoundingClientRect().top, bar = document.getElementById('dvBar').getBoundingClientRect().bottom;
    v.scrollTop = 0;
    return Math.abs(top - bar) < 3;
  }));
  await W.evaluate(() => showView('qsos'));
  check('another tab keeps the top slot row', await until(() => shown(W, '#opSlotRow'), 3000));
  await W.evaluate(() => showView('operate'));

  check('the phone: one column', (await cols(N)).length === 0
    && (await N.evaluate(() => document.querySelectorAll('#opDecodeRows .drow').length)) > 0);
  check("the phone: each band's bars, a row a band, in place of the top row",
    (await heads(N)).map((h) => h.replace(/[!~]/g, '')).join(' | ') === '40m: FT8 FT4 | 20m: FT8 FT4' && !(await shown(N, '#opSlotRow'))
    && await N.evaluate(() => {
      const r = [...document.querySelectorAll('#opColHeads .colhead')].map((h) => h.getBoundingClientRect());
      return r[0].bottom <= r[1].top + 1 && Math.abs(r[0].left - r[1].left) < 1 && r[1].right <= window.innerWidth;
    }), await heads(N));
  await N.setViewportSize({ width: 320, height: 640 });
  check('inside the screen at 320 px', await N.evaluate(() =>
    [...document.querySelectorAll('#opColHeads .colhead, #opColHeads .colbar')].every((e) => { const r = e.getBoundingClientRect(); return r.left >= 0 && r.right <= 320 && r.width > 40; })));

  // A CQ on 40 m's FT8: its bar red, every other muted, the Sending line in 40 m's column.
  await W.click('#cqCallBtn');
  await W.click('#cqCallRows .cqchan:nth-child(1)');
  check("40 m's FT8 bar turns red and the others are muted",
    await until(async () => (await heads(W)).join(' | ') === '40m: FT8! FT4~ | 20m: FT8~ FT4~', 40000), await heads(W));
  // Its own line by the CQ's next slot: one keyed in the slot the script's QSO was stopped in shares that slot's line.
  check("what we send is in 40 m's column", await until(() => W.evaluate(() =>
    [...document.querySelectorAll('#opDecodeRows .dcol[data-band="40m"] .senttxt')].some((t) => /^CQ /.test(t.textContent)) &&
    ![...document.querySelectorAll('#opDecodeRows .dcol[data-band="20m"] .senttxt')].some((t) => /^CQ /.test(t.textContent))), 50000),
    await W.evaluate(() => [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) => c.dataset.band + ':' +
      [...c.querySelectorAll('.senttxt')].map((t) => t.textContent).join(',')) + ' ' + JSON.stringify(sentTx.slice(-2))));

  // One band: one column and the top row again.
  await st.put('channels=FT8@14074 FT4@14080\n');
  await W.evaluate(() => ConfigUi.loadConfig());
  await N.evaluate(() => ConfigUi.loadConfig());
  check('one band on the phone: the top row again, no rows of bars', await until(async () => (await shown(N, '#opSlotRow')) && !(await shown(N, '#opColHeads')), 8000));
  check('one band: one column, however wide', await until(async () => (await cols(W)).length === 0 && !(await shown(W, '#opColHeads')), 8000), await cols(W));
  check('and the top slot row is back', await until(() => shown(W, '#opSlotRow'), 3000));
});
