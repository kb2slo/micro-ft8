#!/usr/bin/env node
// Operate scrolls back through the main board's heard ring (row ngft; docs/architecture/webapp.md, Decode rows and
// tap to reply), in a browser on one simulated station. The ring here is an hour deep, its own: rows paged by
// `before` as the main board pages them, five decodes a slot and our transmission every fourth. Scrolled to its end, the
// list reads older slots under the live two minutes, with our transmissions among them as sent lines, never a
// slot twice and no slot short, though pages end inside slots; a filter redraws them; at the ring's start it says where the history begins.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const A = await st.browser('A');
  await until(async () => A.evaluate(() => decodeSlots.length > 0), 30000);
  const newest = await A.evaluate(() => Math.min(...decodeSlots.map((s) => s.ts)) / 15000 - 1);

  // An hour of FT8 slots older than the live list: seq 1 is the oldest.
  const SLOTS = 240;
  const ring = [];
  for (let k = SLOTS; k >= 1; k--) {
    const si = newest - k;
    // Five a slot, so a page of 24 rows ends inside a slot most times (bench, 2026-11-28: the rest was dropped).
    for (let n = 0; n < 5; n++) ring.push({ d: 1, x: 'CQ R' + k + 'A' + 'BCDEF'[n] + ' FN20', snr: -10, hz: 1000 + k + n * 300, dt: 0.1, cq: 1, wk: k % 7 === 0 ? 2 : 0, si, sl: 150, fq: 14074000 });
    if (k % 4 === 0) ring.push({ d: 1, x: 'R' + k + 'AA AG6AQ CM97', snr: 0, hz: 1500, dt: 0, cq: 0, wk: 0, si, sl: 150, fq: 14074000, tx: 1 });
  }
  ring.forEach((r, i) => { r.s = i + 1; });
  const newestFirst = ring.slice().reverse();
  let reads = 0;
  await A.route('**/api/heard**', (r) => {
    reads++;
    const u = new URL(r.request().url());
    const before = +(u.searchParams.get('before') || 0), take = +(u.searchParams.get('take') || 10);
    const rows = newestFirst.filter((x) => !before || x.s < before).slice(0, take);
    const more = rows.length && rows[rows.length - 1].s > 1 ? 1 : 0;
    return r.fulfill({ contentType: 'application/json',
      body: JSON.stringify({ ok: true, decodes: rows, groups: [], total: ring.length, since: (newest - SLOTS) * 15, more, lost: 0 }) });
  });

  // The short live list's history line was in view at once and read the simulator's own ring: read the station
  // afresh, as after `lost`, so the history starts over from this one.
  await A.evaluate(async () => {
    while (evPolling) await new Promise((r) => setTimeout(r, 10));  // a poll in flight would write its own evSeq over this one
    evSeq = 0;
  });
  const scrollEnd = () => A.evaluate(() => { const v = document.getElementById('view-operate'); v.scrollTop = v.scrollHeight; });
  await scrollEnd();
  check('scrolled to the end, older decodes load', await until(async () => A.evaluate(() => olderSlots.length > 0), 15000),
    await A.evaluate(() => olderSlots.length));
  await until(async () => /CQ R\d+A[BCDE] FN20/.test(await A.textContent('#opDecodeOlder')), 5000);
  const text1 = await A.textContent('#opDecodeOlder');
  check('older slots show under the live list', /CQ R\d+A[BCDE] FN20/.test(text1), text1.slice(0, 200));
  check('with our transmissions among them as sent lines', /Sent\s*R\d+AA AG6AQ CM97/.test(text1), text1.slice(0, 300));
  check('a worked mark on an older row', /Worked/.test(text1));

  // Scroll on to the ring's start.
  // By the clock, not a count of scrolls: a page read takes as long as the machine makes it.
  check('the ring read to its start', await until(async () => {
    if (await A.evaluate(() => olderDone)) return true;
    await scrollEnd();
    return false;
  }, 60000), reads);
  // The hour this ring served: a slot of the simulator's own that ages out meanwhile goes to the history too.
  // Each in the live list or the history, never both.
  const slots = await A.evaluate((top) => decodeSlots.concat(olderSlots).map((s) => s.ts)
    .filter((ts) => ts / 15000 - 1 <= top), newest - 1);
  check('every slot of the hour, none twice', new Set(slots).size === slots.length && slots.length === SLOTS, { n: slots.length });
  // Counted in the live list and the history together, as the slots are above, once a redraw held for the scroll has
  // run (decodeRedrawHeld()): until then the live list can still show a slot that just aged into the history.
  // Waited for, as the rows are below: a slot that ages into the history as this is read is in both lists until the
  // next redraw, and the ring's newest slots, our transmissions among them, start in the live list.
  await until(() => A.evaluate(() => !decodesDeferred), 3000);
  const countSent = () => A.evaluate(() => Array.from(document.querySelectorAll('#opDecodeRows .dsent, #opDecodeOlder .dsent'))
    .filter((e) => /R\d+AA AG6AQ CM97/.test(e.textContent)).length);
  await until(async () => (await countSent()) === SLOTS / 4, 10000);
  check('every transmission a line', (await countSent()) === SLOTS / 4, await countSent());
  check('the end says where the history starts', await until(async () =>
    /The station’s history starts at \d\d:\d\d:\d\dz/.test(await A.textContent('#opDecodeMore')), 5000),
    await A.textContent('#opDecodeMore'));
  const ringRows = () => A.evaluate(() => Array.from(document.querySelectorAll('#opDecodeRows .drow .txt, #opDecodeOlder .drow .txt')).filter((e) => /^CQ R\d+A[BCDEF] FN20/.test(e.textContent)).length);
  // Waited for: a slot that ages into the history as this is read is in both lists until the next redraw, five rows
  // too many in one run on a busy runner (2026-12-21).
  await until(async () => (await ringRows()) === SLOTS * 5, 10000);
  const rowsBefore = await ringRows();
  check('every older decode drawn, a slot split across pages whole', rowsBefore === SLOTS * 5, rowsBefore);
  check('none offers a reply', await A.evaluate(() => document.querySelectorAll('#opDecodeOlder .drow.tap').length === 0));

  // A filter redraws the history under it: Worked on band hides the rest.
  await A.evaluate(() => { decodeView = Object.assign({}, decodeView, { need: 'new' }); renderDecodes(true); });
  const rowsAfter = await ringRows();
  check('a filter redraws the history', rowsAfter > 0 && rowsAfter < rowsBefore, { rowsBefore, rowsAfter });
  await A.evaluate(() => { decodeView = Object.assign({}, decodeView, { need: 'all' }); renderDecodes(true); });

  // Content off screen is not laid out.
  check('older slots skip layout off screen', await A.evaluate(() =>
    getComputedStyle(document.querySelector('#opDecodeOlder .dslot')).contentVisibility === 'auto'));
});
