#!/usr/bin/env node
// Operate's two minutes of decodes, the part older than the sidekick's snapshot read from the main board's heard
// ring (docs/architecture/webapp.md, Decode rows and tap to reply; row xm7u): app.html's own fillDecodeHistory(),
// historySlots() and heardRowEvent() against a stubbed /api/heard. Ring rows become the list's slots with their
// worked marks and to-me flag, never replyable; slots the page holds are not added twice; the reads stop at the
// window's start; a fill overtaken by a fresh read of the state is dropped.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const src = fs.readFileSync(path.join(__dirname, '..', 'app', 'app.html'), 'utf8');

// As test_decode_batching.js extracts: by braces, skipping strings and comments.
function extractFunction(text, name) {
  const marker = 'function ' + name + '(';
  const start = text.indexOf(marker);
  assert(start !== -1, 'function not found in app.html: ' + name);
  let depth = 0, inStr = null, inLine = false, inBlock = false, i = text.indexOf('{', start);
  for (; i < text.length; i++) {
    const c = text[i], prev = text[i - 1];
    if (inLine) { if (c === '\n') inLine = false; continue; }
    if (inBlock) { if (c === '/' && prev === '*') inBlock = false; continue; }
    if (inStr) { if (c === inStr && prev !== '\\') inStr = null; continue; }
    if (c === '/' && text[i + 1] === '/') { inLine = true; continue; }
    if (c === '/' && text[i + 1] === '*') { inBlock = true; continue; }
    if (c === '"' || c === "'") { inStr = c; continue; }
    if (c === '{') depth++;
    else if (c === '}' && --depth === 0) { i++; break; }
  }
  const from = text.slice(start - 6, start) === 'async ' ? start - 6 : start;
  return text.slice(from, i);
}
function extractVar(text, name) {
  const m = new RegExp('var\\s+' + name + '\\b\\s*=[^\\n]*;').exec(text);
  assert(m, 'var not found in app.html: ' + name);
  return m[0];
}

function sandbox() {
  const box = {
    console, Date, Promise, setTimeout, clearTimeout, AbortController,
    lastCfg: { call: 'KB2SLO', freq_khz: '14074', band_name: '20m' },
    LIVE_POLL_TIMEOUT_MS: 10000, SLOT_MS: 15000,
    decodeSlots: [], renders: 0, saves: 0, urls: [], pages: [],
    renderDecodes() { box.renders++; },
    saveStateCache() { box.saves++; },
    decodeColorClass() { return ''; },
  };
  box.fetch = async (url) => {
    box.urls.push(url);
    const page = box.pages.shift();
    if (box.onFetch) box.onFetch();
    return { json: async () => page };
  };
  vm.createContext(box);
  vm.runInContext([
    extractVar(src, 'DECODE_WINDOW_MS'), extractVar(src, 'liveGen'), extractVar(src, 'historyFilling'),
    extractVar(src, 'HISTORY_PAGE_ROWS'), extractVar(src, 'HISTORY_PAGES_MAX'), extractVar(src, 'replyOpenDrawn'),
    ...['trimDecodeSlots', 'batchSlots', 'heardRowEvent', 'historySlots', 'slotKeyOf', 'fillDecodeHistory',
      'decodeSortGroup', 'decodeSortCmp', 'isReplyableDecode', 'slotReplyOpen', 'decodeRowReplyable',
      'replyOpenSlots', 'expireReplyRows']
      .map((n) => extractFunction(src, n)),
  ].join('\n'), box);
  return box;
}

// A ring row of FT8 slot `si`, its `s` the ring's seq.
const row = (s, si, x, extra) => Object.assign({ s, d: 1, x, snr: -8, hz: 1200, dt: 0.1, cq: x.startsWith('CQ ') ? 1 : 0,
  wk: 0, si, sl: 150, fq: 14074000 }, extra || {});
// A slot the page holds, as the snapshot gave it and applyEvent() keeps it: decodes of slot `si` with IDs, and
// no si or sl on them (bench, 2026-11-28: a key read from the decodes found none, and every snapshot slot came
// again from the ring).
function heldSlot(box, si, n) {
  const decodes = [];
  for (let k = 0; k < n; k++) decodes.push({ d: 1, id: 100 + si * 10 + k, x: 'CQ H' + k + 'HH FN20', cq: 1, snr: -5, fq: 14074000 });
  return box.batchSlots(decodes, si, 150)[0];
}

(async () => {
  // ---- A ring row as a decode ----
  {
    const box = sandbox();
    const e = box.heardRowEvent(row(7, 500, '<KB2SLO> W9XYZ -05', { wk: 6 }), 'kb2slo');
    assert.strictEqual(e.me, 1, 'addressed to us, by its first call, <> and case aside');
    assert.strictEqual(e.wk, 6, 'its worked mark, as the main board read it');
    assert.strictEqual(e.id, 0, 'no decode ID');
    assert.strictEqual(e.fq, 14074, 'its dial in kHz, as a live decode\'s');
    assert.strictEqual(box.heardRowEvent(row(8, 500, 'W9XYZ KB2SLO -05'), 'KB2SLO').me, 0, 'from us is not to us');
    assert.strictEqual(box.heardRowEvent(row(9, 500, 'CQ K1ABC FN42'), '').me, 0, 'no call of ours: never to us');
  }

  // ---- The fill: the rest of the window, oldest pages last ----
  {
    const box = sandbox();
    // The snapshot held slots 108..111; the ring has 100..111, two rows a slot, newest first.
    box.decodeSlots = [111, 110, 109, 108].map((si) => heldSlot(box, si, 2));
    const ring = [];
    let s = 24;
    for (let si = 111; si >= 100; si--) { ring.push(row(s--, si, 'CQ R' + si + 'A FN20')); ring.push(row(s--, si, 'K1ABC W' + si + 'B -10', { wk: 2 })); }
    box.pages = [{ ok: true, decodes: ring.slice(0, 12), more: 1 }, { ok: true, decodes: ring.slice(12, 24), more: 0 }];
    await box.fillDecodeHistory();
    assert.deepStrictEqual(Array.from(box.urls), ['/api/heard?take=24', '/api/heard?take=24&before=13'], 'paged from the last row');
    const sis = Array.from(box.decodeSlots, (sl) => sl.ts / 15000 - 1);
    assert.deepStrictEqual(sis, [111, 110, 109, 108, 107, 106, 105, 104], 'the two minutes before the newest, newest first');
    assert.strictEqual(box.decodeSlots[0][0].id > 0, true, 'the snapshot\'s slots kept as they were');
    assert.strictEqual(box.decodeSlots[4].length, 2, 'a slot from the ring with both its rows');
    assert.strictEqual(box.decodeSlots[4].freqKhz, '14074', 'headed with its dial in kHz, as a live slot is');
    assert.ok(box.decodeSlots[4].every((d) => d.id === 0), 'and no decode ID on them');
    assert.ok(box.decodeSlots[4].some((d) => d.wk === 2), 'worked marks kept');
    assert.strictEqual(box.renders, 1);
    assert.strictEqual(box.saves, 1);
    // Never replyable, even in a slot still open for a reply.
    const slot = box.decodeSlots[4];
    assert.strictEqual(box.decodeRowReplyable(slot.find((d) => d.cq), slot, slot.ts + 1000, null), false, 'a ring row is not replyable');
    const held = box.decodeSlots[0];
    assert.strictEqual(box.decodeRowReplyable(held[0], held, held.ts + 1000, null), true, 'a live one still is');
  }

  // ---- An FT4 slot the snapshot gave is not added again from the ring ----
  {
    const box = sandbox();
    const held = box.batchSlots([{ d: 1, id: 7, x: 'CQ F4AA JN18', cq: 1, snr: -2, fq: 14080000 }], 239449600, 75)[0];
    box.decodeSlots = [held];
    box.pages = [{ ok: true, decodes: [row(9, 239449600, 'CQ F4AA JN18', { sl: 75 }), row(8, 239449598, 'CQ G4BB IO91', { sl: 75 })], more: 0 }];
    await box.fillDecodeHistory();
    assert.deepStrictEqual(Array.from(box.decodeSlots, (sl) => sl.length + (sl[0].id ? ' live' : ' ring')), ['1 live', '1 ring'],
      'the held period once, and the one before it from the ring');
  }

  // ---- The reads stop once a page reaches before the window ----
  {
    const box = sandbox();
    box.decodeSlots = [heldSlot(box, 200, 1)];
    box.pages = [{ ok: true, decodes: [row(50, 199, 'CQ A1AA FN20'), row(49, 180, 'CQ B1BB FN20')], more: 1 },
                 { ok: true, decodes: [row(48, 170, 'CQ C1CC FN20')], more: 1 }];
    await box.fillDecodeHistory();
    assert.strictEqual(box.urls.length, 1, 'no second page once a row ended before the window');
    assert.deepStrictEqual(Array.from(box.decodeSlots, (sl) => sl.ts / 15000 - 1), [200, 199], 'and nothing from before it');
  }

  // ---- With nothing held (the sidekick just restarted), the window is the ring's newest two minutes ----
  {
    const box = sandbox();
    const now = Date.now();
    const si = Math.floor(now / 15000) - 1;
    box.pages = [{ ok: true, decodes: [row(3, si, 'CQ A1AA FN20'), row(2, si - 1, 'CQ B1BB FN20'), row(1, si - 40, 'CQ C1CC FN20')], more: 0 }];
    await box.fillDecodeHistory();
    assert.deepStrictEqual(Array.from(box.decodeSlots, (sl) => sl.ts / 15000 - 1), [si, si - 1]);
    const open = box.decodeSlots[0];
    assert.strictEqual(box.decodeRowReplyable(open[0], open, now, null), false, 'the newest slot from the ring: still no reply');
  }

  // ---- A fresh read of the state meanwhile drops the fill; one with no ring changes nothing ----
  {
    const box = sandbox();
    box.decodeSlots = [heldSlot(box, 300, 1)];
    box.pages = [{ ok: true, decodes: [row(9, 299, 'CQ A1AA FN20')], more: 0 }];
    box.onFetch = () => { box.liveGen++; };
    await box.fillDecodeHistory();
    assert.strictEqual(box.decodeSlots.length, 1, 'dropped once overtaken');
    const old = sandbox();
    old.decodeSlots = [heldSlot(old, 300, 1)];
    old.pages = [{ ok: false, why: 'unknown' }];
    await old.fillDecodeHistory();
    assert.strictEqual(old.decodeSlots.length, 1, 'no ring: the snapshot stands');
    assert.strictEqual(old.historyFilling, false);
  }

  // ---- A slot from the ring that the page holds is not added twice ----
  {
    const box = sandbox();
    box.decodeSlots = [heldSlot(box, 400, 3)];
    const added = box.historySlots([row(5, 400, 'CQ H0HH FN20'), row(4, 399, 'CQ Z9ZZ FN20'), row(3, 0, 'CQ NO1CLK')],
      { '400:150': true }, (400 - 8) * 15000, 'KB2SLO');
    assert.deepStrictEqual(Array.from(added, (sl) => sl.ts / 15000 - 1), [399], 'only the slot not held, and none without a slot');
  }

  // ---- A slot's reply window closing redraws the list, with no event to do it ----
  {
    const box = sandbox();
    const now = Date.now();
    const si = Math.floor(now / 15000) - 1;  // the slot just ended: open for a reply for 30 s
    box.decodeSlots = [heldSlot(box, si, 1), heldSlot(box, si - 1, 1)];
    box.replyOpenDrawn = box.replyOpenSlots(box.decodeSlots, now);
    box.expireReplyRows();
    assert.strictEqual(box.renders, 0, 'nothing closed since the list was drawn: no redraw');
    box.replyOpenDrawn += 1;  // as drawn when one more slot was open
    box.expireReplyRows();
    assert.strictEqual(box.renders, 1, 'a window closed since: one redraw');
  }

  console.log('test_decode_history: ok');
})().catch((e) => { console.error(e); process.exit(1); });
