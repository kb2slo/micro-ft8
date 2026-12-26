#!/usr/bin/env node
// A message to us from a station the queue holds no entry for can be tapped (docs/architecture/webapp.md, Decode
// rows and tap to reply), in one browser on a simulated station: such a row is a tap target whatever it says, a
// report included; it is none while that station is queued, the station answering by itself then; and the tap
// reaches the station, whose queue then holds the sender. The decode is one the simulator listed, its text made a
// report to us in the page's own copy, so the ID the tap sends is one the station holds.
'use strict';
const { run, check, until, CYCLE_MS } = require('./harness');

run(async (st) => {
  const A = await st.browser('A');
  await A.evaluate(() => showView('operate'));

  // The newest replyable CQ from a station not in the queue, rewritten as its sender's report to us, and how its
  // row is drawn with the sender queued and not.
  const made = await until(() => A.evaluate(() => {
    const queued = queuedCalls();
    const now = Date.now();
    for (const slot of decodeSlots) {
      if (!slotReplyOpen(slot, now)) continue;
      for (const d of slot) {
        const call = d.cq && d.id && extractSenderCall(d.x);
        if (!call || queued.indexOf(call) >= 0 || replyState[d.id]) continue;
        d.x = lastCfg.call + ' ' + call + ' -12';
        d.cq = false;
        d.me = true;
        const drawn = () => {
          renderDecodesNow();
          const row = document.querySelector('#opDecodeRows .drow[data-id="' + d.id + '"]');
          return row ? { tap: row.classList.contains('tap'), chev: row.querySelector('.dchev').textContent,
                         label: row.getAttribute('aria-label') || '', me: !!row.querySelector('.me') } : null;
        };
        const kept = queue;
        queue = Object.assign({}, kept, { 9999: { dxcall: call, state: 'replying', tries_sent: 0, try_limit: 4, since: 0 } });
        const whileQueued = drawn();
        queue = kept;
        return { id: d.id, call, text: d.x, whileQueued, free: drawn() };
      }
    }
    return null;
  }), CYCLE_MS);
  check('the simulator lists a CQ to make a report to us from', !!made);
  if (!made) return;
  check('the row is marked as to us', made.free && made.free.me, made);
  check('with its sender queued it is no tap target: the station answers by itself',
        made.whileQueued && !made.whileQueued.tap && made.whileQueued.chev === '', made.whileQueued);
  check('with no entry for its sender it is one, a report though it is',
        made.free && made.free.tap && made.free.chev === '›' && made.free.label.indexOf('Reply to ' + made.call) === 0, made.free);

  // The tap, on the row's signal report and not a callsign link, and the station's queue after it.
  const tapped = await A.evaluate((id) => {
    renderDecodesNow();
    const snr = document.querySelector('#opDecodeRows .drow.tap[data-id="' + id + '"] .dsnr');
    if (!snr) return false;
    snr.click();
    return true;
  }, made.id);
  check('the row was still a tap target when tapped', tapped);
  if (!tapped) return;
  const queued = await until(() => A.evaluate((call) => queuedCalls().indexOf(call) >= 0, made.call), CYCLE_MS);
  check('the station queues the sender', !!queued, made.call);
});
