#!/usr/bin/env node
// A decode about a station in our queue keeps its place (docs/architecture/webapp.md, The queue in the decodes), in
// one browser on a simulated station: a row that shows its sender's place and distance still shows both, after the
// queue phrase, once that sender is in the queue; and at 320 px wide the phrase and the distance are whole, the
// place being what is cut short. The queue entry goes into the page's own copy (queue) and the list is drawn in the
// same step, since the next poll puts the station's queue back.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const A = await st.browser('A');
  await A.evaluate(() => showView('operate'));

  // A row from a sender whose place is drawn, not to us, with nothing of ours queued for it; then the same row with
  // that sender queued. What each draw's second line holds.
  const both = () => A.evaluate(() => {
    const byId = {};
    decodeSlots.forEach((slot) => slot.forEach((d) => { byId[d.id] = d; }));
    const line = (row) => {
      const tag = row.querySelector('.dmeta .qtag'), place = row.querySelector('.dmeta a.gridlink');
      const spans = row.querySelectorAll('.dmeta>span');
      const box = (e) => { const r = e.getBoundingClientRect(); return { left: r.left, right: r.right }; };
      return { tag: tag ? tag.textContent : '', place: place ? place.textContent : '',
               href: place ? place.getAttribute('href') : '', dist: spans[2].textContent,
               tagBox: tag && box(tag), midBox: box(spans[1]), distBox: box(spans[2]), rowBox: box(row) };
    };
    renderDecodesNow();
    for (const row of document.querySelectorAll('#opDecodeRows .drow:not(.involved)')) {
      const d = byId[row.dataset.id];
      const call = d && !d.me && extractSenderCall(d.x);
      if (!call || !row.querySelector('.dmeta a.gridlink')) continue;
      const before = line(row);
      if (!before.dist) continue;
      const kept = queue;
      queue = Object.assign({}, kept, { 9999: { dxcall: call, state: 'calling', tries_sent: 0, try_limit: 4, since: 0 } });
      renderDecodesNow();
      const again = document.querySelector('#opDecodeRows .drow[data-id="' + d.id + '"]');
      const after = again && again.classList.contains('involved') ? line(again) : null;
      queue = kept;
      renderDecodesNow();
      if (after) return { call, text: d.x, before, after };
    }
    return null;
  });

  const got = await until(both, 60000);
  check('the simulator lists a decode with its place and distance, and queueing its sender marks it', !!got);
  if (!got) return;
  const { before, after } = got;
  check('the marked row says what the decode means for the queue', /^(CQ again|Working |Done with )/.test(after.tag), after.tag);
  check('and still shows the place', after.place === before.place && after.place !== '', [before.place, after.place]);
  check('which still opens the map at that grid', after.href === before.href && /^#map\?grid=/.test(after.href), after.href);
  check('and the distance', after.dist === before.dist, [before.dist, after.dist]);
  check('the phrase comes first', after.tagBox.left <= after.midBox.left + 1, after);

  await A.setViewportSize({ width: 320, height: 640 });
  const narrow = await until(both, 60000);
  check('at 320 px the same holds', !!narrow && narrow.after.place !== '' && narrow.after.dist === narrow.before.dist, narrow && narrow.after);
  if (!narrow) return;
  const n = narrow.after;
  check('the phrase is whole', n.tagBox.right <= n.midBox.right + 0.5, n);
  check('the distance is whole, inside the row', n.distBox.left >= n.midBox.right - 0.5 && n.distBox.right <= n.rowBox.right + 0.5, n);
});
