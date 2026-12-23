#!/usr/bin/env node
// Operate keeps two minutes of decodes, the part older than the sidekick's snapshot read from the main board's
// heard ring (docs/architecture/webapp.md, Decode rows and tap to reply; row xm7u), in a browser on one simulated
// station. The scenario decodes too few slots to need the ring, so the ring here answers with older slots of its
// own: once the page reads the station afresh (as after `lost`), those slots show under the snapshot's, with their
// worked marks and a message to us in red, and none of them offers a reply.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const state = async () => (await (await fetch(st.origin + '/api/state?slots=4')).json()).events.filter((e) => e.d === 1);
  check('the simulator decodes', await until(async () => (await state()).length > 0, 60000));
  const live = await state();
  const oldest = Math.min(...live.map((e) => e.si));
  const sl = live[0].sl || 150;

  const A = await st.browser('A');
  // The ring: three slots older than the snapshot's oldest, inside two minutes of it, and one outside them.
  const rows = [
    { s: 40, d: 1, x: 'CQ W1AW FN31', snr: -3, hz: 900, dt: 0.1, cq: 1, wk: 2, si: oldest - 1, sl, fq: 14074000 },
    { s: 39, d: 1, x: 'AG6AQ K2ABC -12', snr: -14, hz: 1400, dt: 0.2, cq: 0, wk: 0, si: oldest - 1, sl, fq: 14074000 },
    { s: 38, d: 1, x: 'CQ VE3XYZ FN03', snr: -9, hz: 700, dt: 0.0, cq: 1, wk: 0, si: oldest - 2, sl, fq: 14074000 },
    { s: 37, d: 1, x: 'CQ DL1AA JO31', snr: -18, hz: 1900, dt: 0.3, cq: 1, wk: 4, si: oldest - 3, sl, fq: 14074000 },
    { s: 36, d: 1, x: 'CQ JA1OLD PM95', snr: -20, hz: 2100, dt: 0.1, cq: 1, wk: 0, si: oldest - 30, sl, fq: 14074000 },
  ];
  // A real ring also holds the snapshot's own slots, newest first, before the older ones.
  const again = live.slice().sort((a, b) => b.si - a.si).map((e, k) => ({ s: 100 - k, d: 1, x: e.x, snr: e.snr, hz: e.hz,
    dt: e.dt, cq: e.cq, wk: e.wk || 0, si: e.si, sl: e.sl || sl, fq: e.fq }));
  rows.unshift(...again);
  let reads = 0;
  await A.route('**/api/heard**', (r) => { reads++; return r.fulfill({ contentType: 'application/json',
    body: JSON.stringify({ ok: true, decodes: rows, groups: [], total: rows.length, more: 0, lost: 0 }) }); });
  // The next poll reads the station afresh, as after `lost`.
  await A.evaluate(async () => {
    while (evPolling) await new Promise((r) => setTimeout(r, 10));  // a poll in flight would write its own evSeq over this one
    evSeq = 0;
  });
  const shown = await until(async () => /CQ DL1AA JO31/.test(await A.textContent('#opDecodeRows')), 15000);
  const text = await A.textContent('#opDecodeRows');
  check('the ring is read once the page reads the station afresh', reads >= 1, reads);
  check('the ring\'s slots inside the two minutes show', shown && /CQ W1AW FN31/.test(text) && /CQ VE3XYZ FN03/.test(text), text);
  check('not one from before them', !/JA1OLD/.test(text), text);
  check('the snapshot\'s decodes are still there', live.every((e) => text.includes(e.x)), live.map((e) => e.x));
  const counts = await A.evaluate(() => {
    const c = {};
    document.querySelectorAll('#opDecodeRows [data-id]').forEach((el) => { const t = el.querySelector('.txt').textContent; c[t] = (c[t] || 0) + 1; });
    return c;
  });
  const twice = Object.keys(counts).filter((t) => counts[t] > 1 && live.some((e) => t.includes(e.x)));
  check('a slot the snapshot gave is not shown again from the ring', twice.length === 0, twice);
  const headers = await A.evaluate(() => Array.from(document.querySelectorAll('#opDecodeRows .dslot .day')).length);
  check('more than three slots now', headers >= new Set(live.map((e) => e.si)).size + 3, headers);
  const heads = await A.evaluate(() => Array.from(document.querySelectorAll('#opDecodeRows .dslot .day > span:first-child')).map((e) => e.textContent));
  check('every slot headed with its band and its dial in MHz, the ring\'s too', heads.length > 0 && heads.every((h) => /^20m FT[48] · 14\.0\d\d MHz$/.test(h)), heads);

  const ringRow = async (msg) => A.evaluate((m) => {
    const row = Array.from(document.querySelectorAll('#opDecodeRows [data-id]'))
      .find((el) => el.textContent.includes(m));
    return row ? { html: row.outerHTML, text: row.textContent } : null;
  }, msg);
  const w1aw = await ringRow('CQ W1AW FN31');
  check('a worked mark on a ring row', !!w1aw && /Worked/.test(w1aw.text), w1aw && w1aw.text);
  check('and no reply offered on it', !!w1aw && !/›|Reply to/.test(w1aw.html), w1aw && w1aw.html);
  const me = await ringRow('K2ABC -12');
  const call = await A.evaluate(() => lastCfg.call);
  check('a ring row to us is marked as one (the scenario\'s station is AG6AQ)', call === 'AG6AQ' && !!me && /→ ME/.test(me.text), { call, row: me && me.text });
  const dl = await ringRow('CQ DL1AA JO31');
  check('New on band where the log says so', !!dl && /New on band/.test(dl.text), dl && dl.text);
});
