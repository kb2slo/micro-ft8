#!/usr/bin/env node
// A column of decodes per band (docs/architecture/webapp.md, A column per band), in two browsers on one simulated
// station listening to FT8 and FT4 on 40 m and 20 m: one 1100 px wide, one a phone's width. The wide one shows a
// column per band, in band order, each slot under its own band, and each column's own slot bars, a row per channel,
// its bar the full width with its band's name, its parity and its count, in place of the top slot row; every other tab has the ring's row there. A CQ called
// on 40 m turns 40 m's FT8 bar red, mutes every other, and its Sending line is in 40 m's column. The phone shows one
// column under the same bars, a row a channel, stacked; three bands are three columns on a screen wide enough
// for them and one on a narrower one; with one band both show the top row and no rows of bars, its
// FT4 bar under its FT8 one. Rows' Slot bars switch, turned off on the phone, hides its bars and no other browser's,
// across a reload, until a transmission brings them back. node webapp/tests/test_band_columns.js holds the model.
'use strict';
const { run, check, until, CYCLE_MS } = require('./harness');

const cols = (p) => p.evaluate(() => [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) => c.dataset.band + ':' +
  [...new Set([...c.querySelectorAll('.day > span:first-child')].map((d) => d.textContent.split(' ')[0]))].join(',')));
const heads = (p) => p.evaluate(() => [...document.querySelectorAll('#opColHeads .colhead')].map((h) => h.dataset.band + ': ' +
  [...h.querySelectorAll('.colbar')].map((b) => b.querySelector('.slottext').textContent.split(' ')[0] +
    (b.querySelector('.slotfill.tx') ? '!' : '') + (b.classList.contains('muted') ? '~' : '')).join(' ')));
// The other tabs' top row: its colour, its height, the two rings' states and its text.
const ringRow = (p) => p.evaluate(() => {
  const row = document.getElementById('opRingRow'), c = (id) => document.getElementById(id).getAttribute('class').replace('rp ', '');
  return { shown: row.offsetParent !== null, bars: document.getElementById('opSlotRow').offsetParent !== null, air: row.className,
    h: document.getElementById('opTop').offsetHeight, rings: c('opRingA') + ' ' + c('opRingB'), text: document.getElementById('opRingText').textContent,
    top: document.getElementById('view-log').getBoundingClientRect().top - document.getElementById('opTop').getBoundingClientRect().bottom };
});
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
  await W.evaluate(() => showView('log'));
  check('another tab has the ring\'s row, no bars', await until(async () => { const r = await ringRow(W); return r.shown && !r.bars; }, 3000), await ringRow(W));
  await W.evaluate(() => showView('operate'));

  // A decode's arrival is the slot clock's: waited for, since the phone's page can be up before the first one.
  check('the phone: one column', (await cols(N)).length === 0
    && await until(async () => (await N.evaluate(() => document.querySelectorAll('#opDecodeRows .drow').length)) > 0, CYCLE_MS));
  check("the phone: each band's bars, a row a band, in place of the top row",
    (await heads(N)).map((h) => h.replace(/[!~]/g, '')).join(' | ') === '40m: FT8 FT4 | 20m: FT8 FT4' && !(await shown(N, '#opSlotRow'))
    && await N.evaluate(() => {
      const r = [...document.querySelectorAll('#opColHeads .colhead')].map((h) => h.getBoundingClientRect());
      return r[0].bottom <= r[1].top + 1 && Math.abs(r[0].left - r[1].left) < 1 && r[1].right <= window.innerWidth;
    }), await heads(N));
  check('a row a channel: one bar in each, the full width, with its band\'s name', await N.evaluate(() => {
    const rows = [...document.querySelectorAll('#opColHeads .colrow')];
    const r = rows.map((e) => e.getBoundingClientRect());
    return rows.length === 4 && rows.every((e) => e.querySelectorAll('.colbar').length === 1) &&
      rows.map((e) => e.querySelector('b').textContent).join(' ') === '40m 40m 20m 20m' &&
      r.every((x, i) => !i || r[i - 1].bottom <= x.top + 1) &&
      rows.every((e) => e.querySelector('.colbar').getBoundingClientRect().width > window.innerWidth * 0.6);
  }));
  check('wide: each column\'s rows are stacked over it', await W.evaluate(() => {
    const h = [...document.querySelectorAll('#opColHeads .colhead')].map((c) => [...c.querySelectorAll('.colbar')].map((b) => b.getBoundingClientRect()));
    return h.length === 2 && h.every((b) => b.length === 2 && b[0].bottom <= b[1].top + 1 && Math.abs(b[0].left - b[1].left) < 1) &&
      h[0][0].right <= h[1][0].left && Math.abs(h[0][0].top - h[1][0].top) < 2;
  }));
  await N.setViewportSize({ width: 320, height: 640 });
  check('inside the screen at 320 px', await N.evaluate(() =>
    [...document.querySelectorAll('#opColHeads .colhead, #opColHeads .colbar')].every((e) => { const r = e.getBoundingClientRect(); return r.left >= 0 && r.right <= 320 && r.width > 40; })));

  // Another tab's top row is the ring: both modes' slots, no text while we receive, the page straight under it.
  // Waited for: the script's QSO transmits meanwhile.
  await N.evaluate(() => showView('log'));
  let rxRow;
  check('on another tab a slim row holds the ring, FT8\'s and FT4\'s, and nothing else', await until(async () => {
    rxRow = await ringRow(N);
    return rxRow.shown && !rxRow.bars && rxRow.air === '' && rxRow.rings === 'rx rx' && rxRow.text === '' && rxRow.h < 40 && Math.abs(rxRow.top) < 1;
  }, CYCLE_MS), rxRow);
  await N.evaluate(() => showView('operate'));

  // Slot bars off on the phone: its bars go and the list takes their room; the wide browser keeps its own.
  const listTop = () => N.evaluate(() => document.querySelector('#opDecodeRows').getBoundingClientRect().top);
  const before = await listTop();
  await N.evaluate(() => document.getElementById('dvRows').click());
  check('Rows has a Slot bars switch, on', await until(() => N.evaluate(() => {
    const b = document.querySelector('#dvRowsSheet [data-pref=slot_bars]');
    return !!b && b.offsetParent !== null && b.getAttribute('aria-checked') === 'true';
  }), 3000));
  await N.evaluate(() => document.querySelector('#dvRowsSheet [data-pref=slot_bars]').click());
  check('off: the phone has no bars, and the list moves up into their room',
    await until(async () => !(await shown(N, '#opColHeads')) && !(await shown(N, '#opSlotRow')) && (await listTop()) < before - 40, CYCLE_MS), [before, await listTop()]);
  check('a ring stands in beside Rows, FT8\'s and FT4\'s, inside the bar at 320 px', await until(() => N.evaluate(() => {
    const ring = document.getElementById('dvRing'), bar = document.getElementById('dvBar');
    const r = ring.getBoundingClientRect(), rows = document.getElementById('dvRows').getBoundingClientRect();
    const on = (id) => document.getElementById(id).getBoundingClientRect().width > 0 && /\brx\b/.test(document.getElementById(id).getAttribute('class'));
    return ring.offsetParent !== null && on('dvRingA') && on('dvRingB') && r.left >= rows.right && r.right <= 320 &&
      bar.scrollWidth <= bar.clientWidth && document.getElementById('dvRingText').textContent === '';
  }), CYCLE_MS));  // both rings read rx only between the script's transmissions
  check('the Rows pill is filled', await N.evaluate(() => document.getElementById('dvRows').getAttribute('aria-pressed') === 'true'));
  check('the other browser keeps its bars', await shown(W, '#opColHeads'));
  await N.reload();
  await until(() => N.evaluate(() => typeof showView === 'function' && !!document.querySelector('#opDecodeRows .drow')), 30000);
  await N.evaluate(() => showView('operate'));
  check('still off after a reload: this browser keeps it', await until(async () => !(await shown(N, '#opColHeads')) && !(await shown(N, '#opSlotRow')), 5000));
  await N.evaluate(() => showView('log'));
  check('another tab has its ring all the same', await until(async () => { const r = await ringRow(N); return r.shown && !r.bars; }, 3000), await ringRow(N));
  await N.evaluate(() => showView('operate'));
  const offTop = await listTop();

  // A CQ on 40 m's FT8: its bar red, every other muted, the Sending line in 40 m's column.
  await W.click('#cqCallBtn');
  await W.click('#cqCallRows .cqchan:nth-child(1)');
  check("40 m's FT8 bar turns red and the others are muted",
    await until(async () => (await heads(W)).join(' | ') === '40m: FT8! FT4~ | 20m: FT8~ FT4~', CYCLE_MS), await heads(W));
  const ring = () => N.evaluate(() => [document.getElementById('dvRingA').getAttribute('class'),
    document.getElementById('dvRingB').getAttribute('class'), document.getElementById('dvRingText').textContent].join(' | '));
  check('the phone, its bars off: FT8\'s ring turns red with power and SWR, FT4\'s is muted',
    await until(async () => /^rp tx \| rp muted \| .* W \u00b7 /.test(await ring()), CYCLE_MS), await ring());
  check('and nothing moved: no bars, the list where it was',
    !(await shown(N, '#opColHeads')) && !(await shown(N, '#opSlotRow')) && Math.abs((await listTop()) - offTop) < 1, [offTop, await listTop()]);
  // Another tab: the whole row red, no taller, and a tap on it goes to Operate, where Stop is.
  // Waited for there: the transmission the ring showed may have ended by now, and the CQ's next is a slot away.
  await N.evaluate(() => showView('log'));
  let txRow;
  check('on another tab the row turns red with power and SWR, FT4\'s ring muted, and is no taller', await until(async () => {
    txRow = await ringRow(N);
    return txRow.air === 'tx' && txRow.rings === 'tx muted' && / W \u00b7 /.test(txRow.text) && txRow.h === rxRow.h && Math.abs(txRow.top) < 1;
  }, CYCLE_MS), txRow);
  await N.click('#opRingRow');
  check('a tap on it goes to Operate, the bars still off', await until(async () => (await N.evaluate(() => currentView)) === 'operate' &&
    !(await shown(N, '#opRingRow')) && !(await shown(N, '#opColHeads')) && !(await shown(N, '#opSlotRow')), 3000));
  await N.evaluate(() => setRowPref('slot_bars', true));
  check('bars on again: no ring', await until(async () => !(await shown(N, '#dvRing')) && (await shown(N, '#opColHeads')), 5000));
  // Its own line by the CQ's next slot: one keyed in the slot the script's QSO was stopped in shares that slot's line.
  check("what we send is in 40 m's column", await until(() => W.evaluate(() =>
    [...document.querySelectorAll('#opDecodeRows .dcol[data-band="40m"] .senttxt')].some((t) => /^CQ /.test(t.textContent)) &&
    ![...document.querySelectorAll('#opDecodeRows .dcol[data-band="20m"] .senttxt')].some((t) => /^CQ /.test(t.textContent))), 50000),
    await W.evaluate(() => [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) => c.dataset.band + ':' +
      [...c.querySelectorAll('.senttxt')].map((t) => t.textContent).join(',')) + ' ' + JSON.stringify(sentTx.slice(-2))));

  // Three bands: a column each on a screen three of the page's columns wide (1248 px), one column on one that fits
  // two. Four are the model's (test_band_columns.js): the station has three receivers, and refuses a fourth band.
  const sideBySide = (n) => W.evaluate((n) => {
    const r = [...document.querySelectorAll('#opDecodeRows .dcol')].map((c) => c.getBoundingClientRect());
    const h = [...document.querySelectorAll('#opColHeads .colhead')].map((c) => c.getBoundingClientRect());
    return r.length === n && h.length === n && r.every((c, i) => c.width > 300 && c.right <= window.innerWidth &&
      Math.abs(c.left - h[i].left) < 2 && (!i || (r[i - 1].right <= c.left + 1 && Math.abs(c.top - r[0].top) < 2)));
  }, n);
  await st.put('channels=FT8@14074 FT8@7074 FT8@21074\n');
  await W.evaluate(() => ConfigUi.loadConfig());
  check('three bands, room for two: one column under the stacked bars', await until(async () =>
    (await cols(W)).length === 0 && (await heads(W)).length === 3, 8000), [await cols(W), await heads(W)]);
  await W.setViewportSize({ width: 1300, height: 800 });
  check('three bands, room for three: a column per band, in band order', await until(async () =>
    (await cols(W)).map((c) => c.split(':')[0]).join(' ') === '40m 20m 15m', 8000), await cols(W));
  check('side by side, each under its own band\'s bars, inside the screen', await until(() => sideBySide(3), 5000));
  await W.setViewportSize({ width: 1100, height: 800 });
  check('and one column again on the narrower screen', await until(async () => (await cols(W)).length === 0, 8000), await cols(W));

  // One band: one column and the top row again.
  await st.put('channels=FT8@14074 FT4@14080\n');
  await W.evaluate(() => ConfigUi.loadConfig());
  await N.evaluate(() => ConfigUi.loadConfig());
  check('one band on the phone: the top row again, no rows of bars', await until(async () => (await shown(N, '#opSlotRow')) && !(await shown(N, '#opColHeads')), 8000));
  check('one band: one column, however wide', await until(async () => (await cols(W)).length === 0 && !(await shown(W, '#opColHeads')), 8000), await cols(W));
  check('and the top slot row is back', await until(() => shown(W, '#opSlotRow'), 3000));
  check('its FT4 bar is under its FT8 one, each the full width', await until(() => N.evaluate(() => {
    const a = document.getElementById('opSlotBar').getBoundingClientRect(), b = document.getElementById('opSlotBar4').getBoundingClientRect();
    return b.width > 0 && a.bottom <= b.top + 1 && Math.abs(a.left - b.left) < 1 && a.width > window.innerWidth * 0.6;
  }), 5000));
  check('and the list starts under both', await N.evaluate(() =>
    document.getElementById('view-operate').getBoundingClientRect().top >= document.getElementById('opTop').getBoundingClientRect().bottom - 1));

  // One band or several, the other tabs' row is the same; and a receive cue is its text, on no colour.
  await N.evaluate(() => showView('log'));
  check('one band: another tab has the same row', await until(async () => { const r = await ringRow(N); return r.shown && !r.bars && r.h === rxRow.h; }, 3000), await ringRow(N));
  await st.put('hl2=nolink\n');
  await N.evaluate(() => ConfigUi.loadConfig());
  check('no audio: the row says so, no taller', await until(async () => {
    const r = await ringRow(N);
    return r.air === '' && r.text === 'No audio \u00b7 no Ethernet link' && r.h === rxRow.h;
  }, CYCLE_MS), await ringRow(N));
});
