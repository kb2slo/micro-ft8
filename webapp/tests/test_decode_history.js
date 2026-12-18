#!/usr/bin/env node
// Operate's two minutes of decodes, the part older than the sidekick's snapshot read from the main board's heard
// ring (docs/architecture/webapp.md, Decode rows and tap to reply; row xm7u): op_poll.js's own fillDecodeHistory(),
// historySlots() and heardRowEvent() against a stubbed /api/heard. Ring rows become the list's slots with their
// worked marks and to-me flag, never replyable; slots the page holds are not added twice; the reads stop at the
// window's start; a fill overtaken by a fresh read of the state is dropped.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');


// As test_decode_batching.js extracts: by braces, skipping strings and comments.
function extractFunction(text, name) {
  const marker = 'function ' + name + '(';
  const start = text.indexOf(marker);
  assert(start !== -1, 'function not found: ' + name);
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

const decodesSrc = fs.readFileSync(path.join(__dirname, '..', 'app', 'op_decodes.js'), 'utf8');
const pollSrc = fs.readFileSync(path.join(__dirname, '..', 'app', 'op_poll.js'), 'utf8');
function sandbox() {
  const box = {
    console, Date, Promise, setTimeout, clearTimeout, AbortController,
    lastCfg: { call: 'KB2SLO', freq_khz: '14074', band_name: '20m' },
    LIVE_POLL_TIMEOUT_MS: 10000, SLOT_MS: 15000,
    decodeSlots: [], renders: 0, saves: 0, urls: [], pages: [],
    renderDecodes() { box.renders++; },
    appended: [],
    appendOlder(slots, sents) { box.appended.push({ slots, sents }); box.olderSlots = box.olderSlots.concat(slots); box.olderSent = box.olderSent.concat(sents); },
    renderOlderMore() {},
    saveStateCache() { box.saves++; },
    decodeColorClass() { return ''; },
    learned: [],
    learnHistoryGrids(rows) { box.learned.push(rows.length); },
  };
  box.fetch = async (url) => {
    box.urls.push(url);
    const page = box.pages.shift();
    if (box.onFetch) box.onFetch();
    return { json: async () => page };
  };
  vm.createContext(box);
  // The decode list's and the polls' own functions and state (the history among them): op_decodes.js and
  // op_poll.js, loaded whole, with this sandbox's stubs laid back over what they define.
  const stubs = Object.assign({}, box);
  vm.runInContext(decodesSrc, box, { filename: 'op_decodes.js' });
  vm.runInContext(pollSrc, box, { filename: 'op_poll.js' });
  Object.keys(stubs).forEach((k) => { box[k] = stubs[k]; });
  const defines = (text, n, isVar) => new RegExp(isVar ? '\\bvar ' + n + '\\b' : '\\bfunction ' + n + '\\(').test(text);
  const VARS = ['DECODE_WINDOW_MS', 'liveGen', 'historyFilling', 'HISTORY_PAGE_ROWS', 'HISTORY_PAGES_MAX', 'replyOpenDrawn', 'sentTx', 'SENT_TX_MAX', 'RING_SENT_STATE', 'olderSlots', 'olderSent', 'olderBefore', 'olderDone', 'olderLoading', 'olderSince', 'olderMoreInView', 'OLDER_ROWS_WANTED', 'OLDER_PAGES_MAX', 'olderCarry', 'SENT_RECENT_MS', 'olderViewKey', 'historyGen'];
  const FNS = ['trimDecodeSlots', 'batchSlots', 'heardRowEvent', 'historySlots', 'slotKeyOf', 'fillDecodeHistory', 'decodeSortGroup', 'decodeSortCmp', 'isReplyableDecode', 'slotReplyOpen', 'decodeRowReplyable', 'replyOpenSlots', 'expireReplyRows', 'mergeRingSent', 'olderFromRows', 'mergeRingSentAll', 'loadOlderDecodes', 'olderStarted', 'ageIntoOlder', 'splitOldestSlot', 'sentShown'];
  VARS.concat(FNS).forEach((n) => assert(defines(decodesSrc, n, VARS.includes(n)) || defines(pollSrc, n, VARS.includes(n)),
    n + ' is in neither op_decodes.js nor op_poll.js'));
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
    assert.deepStrictEqual(Array.from(box.learned), [24], 'every row read is offered to the callsign-grid cache, once');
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
    box.onFetch = () => { box.liveGen++; box.onFetch = null; };
    await box.fillDecodeHistory();
    assert.strictEqual(box.decodeSlots.length, 1, 'dropped once overtaken');
    await new Promise((r) => setImmediate(r));
    assert.strictEqual(box.urls.length, 2, 'and the overtaking read\'s own fill run in its place');
    assert.strictEqual(box.historyGen, box.liveGen, 'which, done, lets the history read');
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

  // ---- Our transmissions from the ring: sent lines in the window, never decodes ----
  {
    const box = sandbox();
    box.decodeSlots = [heldSlot(box, 600, 1)];
    // A line the page saw live for slot 599, with its reason; the ring has 599 (sent) and 597 (stopped), and 560,
    // before the window.
    box.sentTx = [{ x: 'K1ABC KB2SLO R-07', hz: 1200, md: 'FT8', ts: 600 * 15000, lenMs: 15000, st: 'stopped', reason: 'SWR protection' }];
    box.pages = [{ ok: true, more: 0, decodes: [
      row(9, 599, 'K1ABC KB2SLO R-07', { tx: 1 }), row(8, 598, 'KB2SLO K1ABC -09'), row(7, 597, 'K1ABC KB2SLO EM10', { tx: 2 }),
      row(6, 596, 'CQ K1ABC FN42'), row(5, 560, 'CQ KB2SLO EM10', { tx: 1 })] }];
    await box.fillDecodeHistory();
    const sent = Array.from(box.sentTx, (l) => (l.ts / 15000 - 1) + ' ' + l.st + (l.ring ? ' ring' : '') + (l.reason ? ' ' + l.reason : ''));
    assert.deepStrictEqual(sent, ['597 stopped ring', '599 stopped SWR protection'],
      'the ring\'s line for a slot the page has none, the page\'s own kept with its reason, none before the window');
    const texts = [].concat(...Array.from(box.decodeSlots, (sl) => Array.from(sl, (d) => d.x)));
    assert.ok(!texts.includes('K1ABC KB2SLO R-07') && !texts.includes('K1ABC KB2SLO EM10'), 'no transmission among the decodes');
    assert.ok(texts.includes('KB2SLO K1ABC -09') && texts.includes('CQ K1ABC FN42'), 'the decodes around them are');
    assert.strictEqual(box.renders, 1);
  }
  {
    const box = sandbox();
    const many = [];
    for (let k = 0; k < 20; k++) many.push(row(100 - k, 800 - k, 'CQ KB2SLO EM10', { tx: 1, sl: 75 }));
    const merged = box.mergeRingSent([], many);
    assert.strictEqual(merged.length, box.SENT_TX_MAX, 'at most SENT_TX_MAX');
    assert.strictEqual(merged[merged.length - 1].ts, 801 * 7500, 'the newest kept, last');
    assert.strictEqual(merged[0].md, 'FT4');
    assert.deepStrictEqual(Array.from(box.mergeRingSent([], [row(1, 5, 'X', { tx: 3 })]), (l) => l.st), ['notkeyed'], 'not keyed');
  }

  // ---- The history: what a page of the ring gives it ----
  {
    const box = sandbox();
    const liveOldest = 700 * 15000;  // the live list's oldest slot is 699
    const rows = [row(30, 700, 'CQ L1VE FN20'), row(29, 699, 'CQ L2VE FN20'), row(28, 698, 'CQ O1LD FN20'),
      row(27, 698, 'K1ABC KB2SLO R-07', { tx: 1 }), row(26, 697, 'CQ O2LD FN20'), row(25, 696, 'CQ O3LD FN20', { sl: 150 })];
    const add = box.olderFromRows(rows, liveOldest, { '696:150': true }, [], 'KB2SLO');
    assert.deepStrictEqual(Array.from(add.slots, (sl) => sl.ts / 15000 - 1), [698, 697], 'older than the live list, and not held');
    assert.deepStrictEqual(Array.from(add.sents, (l) => l.ts / 15000 - 1 + ' ' + l.st), ['698 sent'], 'our transmission as a sent line');
    const many = [];
    for (let k = 0; k < 30; k++) many.push(row(100 - k, 600 - k, 'CQ KB2SLO EM10', { tx: 1 }));
    assert.strictEqual(box.mergeRingSentAll([], many).length, 30, 'the history keeps every line, no cap');
    assert.strictEqual(box.mergeRingSentAll([{ ts: 601 * 15000, md: 'FT8' }], many).length, 29, 'but not one already shown');
  }

  // ---- The history's loader: reads past the live list to rows it can show, then stops at the end ----
  {
    const box = sandbox();
    box.decodeSlots = [heldSlot(box, 900, 1), heldSlot(box, 899, 1)];
    const page = (from, n, more) => {
      const out = [];
      for (let k = 0; k < n; k++) out.push(row(10000 - from - k, 900 - Math.floor((from + k) / 4), 'CQ T' + (from + k) + 'X FN20'));
      return { ok: true, decodes: out, more: more ? 1 : 0, since: 1795800000 };
    };
    // Eight rows in the live list's slots, then older ones: the first page shows none, the next ones do.
    box.pages = [page(0, 8, true), page(8, 24, true), page(32, 24, true), page(56, 10, false)];
    box.OLDER_ROWS_WANTED = 24;
    await box.loadOlderDecodes();
    assert.deepStrictEqual(Array.from(box.urls), ['/api/heard?take=24', '/api/heard?take=24&before=9993', '/api/heard?take=24&before=9969'],
      'on past the live rows to a page\'s worth it can show, the oldest slot of each held for the next');
    assert.strictEqual(box.olderDone, false);
    const first = box.olderSlots.length;
    assert.ok(first > 0 && box.olderSlots.every((sl) => sl.ts < 899 * 15000 + 1), 'only slots older than the live list');
    box.olderMoreInView = false;
    await box.loadOlderDecodes();
    await box.loadOlderDecodes();
    assert.strictEqual(box.olderDone, true, 'the ring\'s end reached');
    assert.strictEqual(box.olderSince, 1795800000, 'and where it starts');
    const keys = box.olderSlots.map((sl) => sl.ts);
    assert.strictEqual(new Set(keys).size, keys.length, 'no slot twice');
    const n = box.urls.length;
    await box.loadOlderDecodes();
    assert.strictEqual(box.urls.length, n, 'nothing more read once done');
  }

  // ---- A slot leaving the two minutes goes to the history's top, once the history has begun ----
  {
    const box = sandbox();
    const inserted = [];
    box.document = { getElementById: () => ({ insertAdjacentHTML: (where, html) => inserted.push({ where, html }) }) };
    box.decodeDrawCtx = () => ({});
    box.decodeColsNow = () => null;  // one column: a column per band is test_band_columns.js's
    box.decodeViewKey = () => 'k';
    box.olderViewKey = 'k';
    box.decodeShownSlots = (slots) => ({ slots: slots.map((slot) => ({ slot, shown: slot })) });
    box.decodeListOrder = (slots, sents) => slots.map((e) => 'slot ' + (e.slot.ts / 15000 - 1)).concat(sents.map((l) => 'sent ' + (l.ts / 15000 - 1)));
    box.decodeEntriesHtml = (entries) => entries.join(',');
    const dropped = [heldSlot(box, 500, 1)];
    box.ageIntoOlder(dropped);
    assert.strictEqual(inserted.length, 0, 'no history begun: nothing kept, the page holds the two minutes alone');
    box.olderSlots = [heldSlot(box, 480, 1)];
    box.olderSent = [{ ts: 479 * 15000 + 15000, md: 'FT8' }];
    box.sentTx = [{ ts: 499 * 15000 + 15000, md: 'FT8', x: 'a' }, { ts: 501 * 15000 + 15000, md: 'FT8', x: 'b' },
                  { ts: 470 * 15000 + 15000, md: 'FT8', x: 'old' }];
    box.ageIntoOlder([heldSlot(box, 500, 1), heldSlot(box, 499, 1)]);
    assert.deepStrictEqual(inserted, [{ where: 'afterbegin', html: 'slot 500,slot 499,sent 499' }],
      'the slots and the sent line beside them, on top; not a line still in the window, nor one already there');
    assert.deepStrictEqual(Array.from(box.olderSlots, (sl) => sl.ts / 15000 - 1), [500, 499, 480], 'newest first');
    assert.deepStrictEqual(Array.from(box.olderSent, (l) => l.ts / 15000 - 1), [479, 499], 'newest last');
  }

  // ---- A slot whose rows run across two pages arrives whole (bench, 2026-11-28: its rest was dropped) ----
  {
    const box = sandbox();
    box.decodeSlots = [heldSlot(box, 1000, 1)];
    // Slots 999..990, three rows each, 7 rows a page: every page boundary falls inside a slot.
    const all = [];
    let s = 500;
    for (let si = 999; si >= 990; si--) for (let k = 0; k < 3; k++) all.push(row(s--, si, 'CQ S' + si + 'X' + k + ' FN20'));
    const pages = [];
    for (let i = 0; i < all.length; i += 7) pages.push({ ok: true, decodes: all.slice(i, i + 7), more: i + 7 < all.length ? 1 : 0 });
    box.pages = pages;
    box.OLDER_ROWS_WANTED = 1000;
    await box.loadOlderDecodes();
    assert.strictEqual(box.olderDone, true);
    assert.deepStrictEqual(Array.from(box.olderSlots, (sl) => sl.length), [3, 3, 3, 3, 3, 3, 3, 3, 3, 3], 'every slot with all three rows');
  }

  // ---- A line the page holds but no longer shows goes in the history; a ring Stopped line has no note ----
  {
    const box = sandbox();
    const now = Date.now();
    const si = Math.floor(now / 15000);
    box.decodeSlots = [heldSlot(box, si - 1, 1)];
    box.sentTx = [{ x: 'K0MDS KB2SLO 73', md: 'FT8', ts: (si - 10) * 15000, lenMs: 15000, st: 'sent', ring: 1 }];  // 2.5 min old
    box.pages = [{ ok: true, more: 0, decodes: [row(9, si - 11, 'K0MDS KB2SLO 73', { tx: 1 }), row(8, si - 12, 'KB2SLO K0MDS RRR')] }];
    box.OLDER_ROWS_WANTED = 1000;
    await box.loadOlderDecodes();
    assert.deepStrictEqual(Array.from(box.olderSent, (l) => l.x), ['K0MDS KB2SLO 73'], 'the 73 past the two minutes, in the history');
    const model = vm.runInContext('(' + extractFunction(decodesSrc, 'sentLineModel') + ')', vm.createContext({ fmtUtcSecs: () => '' }));
    assert.strictEqual(model({ st: 'stopped', md: 'FT8', ts: 0, lenMs: 15000, ring: 1 }, false).note, '', 'a ring Stopped line: no note');
    assert.strictEqual(model({ st: 'stopped', md: 'FT8', ts: 0, lenMs: 15000, endMs: 6000 }, false).note, 'Ended 6 s in', 'a live one keeps its time');
  }

  // ---- The history waits for the window's fill, then goes on from where it stopped: no page read twice ----
  // (bench, 2026-12-05: run side by side, both read every page of the window, 34 reads for 18 pages.)
  {
    const box = sandbox();
    box.decodeSlots = [111, 110].map((si) => heldSlot(box, si, 1));
    box.liveGen = 1;  // the state read afresh: its fill not yet done
    box.olderMoreInView = true;
    await box.loadOlderDecodes();
    assert.strictEqual(box.urls.length, 0, 'the history reads nothing before the fill is done');
    // The ring: the window 111..104, then older 103..96, two rows a slot, 12 rows a page.
    const ring = [];
    let s = 32;
    for (let si = 111; si >= 96; si--) { ring.push(row(s--, si, 'CQ R' + si + 'A FN20')); ring.push(row(s--, si, 'CQ R' + si + 'B FN20')); }
    box.pages = [{ ok: true, decodes: ring.slice(0, 12), more: 1 }, { ok: true, decodes: ring.slice(12, 24), more: 1 },
                 { ok: true, decodes: ring.slice(24, 32), more: 0, since: 1795800000 }];
    box.OLDER_ROWS_WANTED = 1000;
    await box.fillDecodeHistory();
    await new Promise((r) => setImmediate(r));
    assert.deepStrictEqual(Array.from(box.urls), ['/api/heard?take=24', '/api/heard?take=24&before=21', '/api/heard?take=24&before=9'],
      'the fill read two pages, and the history went on from its last row');
    assert.strictEqual(new Set(box.urls).size, box.urls.length, 'no page read twice');
    assert.deepStrictEqual(Array.from(box.decodeSlots, (sl) => sl.ts / 15000 - 1), [111, 110, 109, 108, 107, 106, 105, 104],
      'the fill puts the window in the live list');
    assert.deepStrictEqual(Array.from(box.olderSlots, (sl) => sl.ts / 15000 - 1), [103, 102, 101, 100, 99, 98, 97, 96],
      'and the history every older slot, the fill\'s rows among them');
    assert.ok(box.olderSlots.every((sl) => sl.length === 2), 'each slot whole, though the fill\'s last page ended inside one');
    assert.strictEqual(box.olderDone, true);
  }

  // ---- A slot aging out of the two minutes that the history already holds takes that place, not a second ----
  {
    const box = sandbox();
    vm.runInContext('ageIntoOlder = ' + extractFunction(pollSrc, 'ageIntoOlder') + ';', box);
    box.decodeDrawCtx = () => ({});
    box.decodeViewKey = () => 'k';
    box.renderOlderDecodes = () => { box.redrawn = true; };
    box.olderSlots = [heldSlot(box, 104, 1), heldSlot(box, 100, 1)];
    box.olderViewKey = 'k';
    const live = heldSlot(box, 104, 2);
    box.ageIntoOlder([live]);
    assert.deepStrictEqual(Array.from(box.olderSlots, (sl) => sl.ts / 15000 - 1), [104, 100], 'once, not twice');
    assert.strictEqual(box.olderSlots[0], live, 'the live copy, which carries the decode IDs');
    assert.strictEqual(box.redrawn, true, 'and the history is drawn again');
  }

  console.log('test_decode_history: ok');
})().catch((e) => { console.error(e); process.exit(1); });
