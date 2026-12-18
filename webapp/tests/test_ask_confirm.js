#!/usr/bin/env node
// What a change of channels, and the update, say they end (webapp.md, Band and frequency;
// Settings › Software update): runs op_band.js's own endsClauses() and endsSentence(). One sentence,
// shared by the band change, the frequency change and the update, each of which ends a running CQ
// too (maintainer, 2026-11-13).
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');


function extractFunction(text, name) {
  const start = text.indexOf('function ' + name + '(');
  assert(start !== -1, 'function not found: ' + name);
  let depth = 0, i = text.indexOf('{', start), inStr = null, lc = false, bc = false;
  for (; i < text.length; i++) {
    const c = text[i], prev = text[i - 1];
    if (lc) { if (c === '\n') lc = false; continue; }
    if (bc) { if (c === '/' && prev === '*') bc = false; continue; }
    if (inStr) { if (c === inStr && prev !== '\\') inStr = null; continue; }
    if (c === '/' && text[i + 1] === '/') { lc = true; continue; }
    if (c === '/' && text[i + 1] === '*') { bc = true; continue; }
    if (c === '"' || c === "'") { inStr = c; continue; }
    if (c === '{') depth++;
    if (c === '}' && --depth === 0) { i++; break; }
  }
  return text.slice(start, i);
}

const sb = {};
vm.createContext(sb);
const bandSrc = fs.readFileSync(path.join(__dirname, '..', 'app', 'op_band.js'), 'utf8');
vm.runInContext(bandSrc, sb);  // op_band.js, loaded whole
const say = (calls, tx, cq) => sb.endsSentence(sb.endsClauses(calls, tx, cq));

// Nothing to end: no sentence, and a retune goes ahead without asking.
assert.strictEqual(say([], false, false), '');
assert.deepStrictEqual(Array.from(sb.endsClauses([], false, false)), []);

// The retune's sentences, as they were under the native confirm.
assert.strictEqual(say(['K9ABC'], false, false), 'This ends your QSO with K9ABC.');
assert.strictEqual(say(['K9ABC'], true, false), 'This ends your QSO with K9ABC and stops the transmission on the air.');
assert.strictEqual(say(['K9ABC', 'W1AW'], false, false), 'This ends your 2 QSOs with K9ABC, W1AW.');
assert.strictEqual(say([], true, false), 'This stops the transmission on the air.');

// With a running CQ, named first.
assert.strictEqual(say([], false, true), 'This ends your CQ.');
assert.strictEqual(say(['K9ABC'], true, true),
  'This ends your CQ, ends your QSO with K9ABC and stops the transmission on the air.');

// retuneEnds() reads the queue and the TX display: a running CQ always, an aborted transmission
// not at all. One answer, whoever asks: no caller spares the CQ.
sb.queue = { 1: { dxcall: 'CQ' }, 2: { dxcall: 'K9ABC' } };
sb.txHud = { active: true, aborted: false };
assert.deepStrictEqual(Array.from(sb.retuneEnds()),
  ['ends your CQ', 'ends your QSO with K9ABC', 'stops the transmission on the air']);
sb.queue = { 1: { dxcall: 'CQ' } };
sb.txHud = { active: true, aborted: true };
assert.deepStrictEqual(Array.from(sb.retuneEnds()), ['ends your CQ'], 'a lone CQ is asked about, and ended');
sb.txHud = null;
sb.queue = {};
assert.deepStrictEqual(Array.from(sb.retuneEnds()), []);

// endQueueAndTx() cancels the transmission and every entry, the CQ included.
{
  const posted = [];
  const ctx2 = { Promise };
  vm.createContext(ctx2);
  vm.runInContext(bandSrc, ctx2);
  ctx2.queue = { 1: { dxcall: 'CQ' }, 2: { dxcall: 'K9ABC' } };
  ctx2.authPostQuiet = (p, b) => { posted.push(p + (b === undefined ? '' : ' ' + b)); return Promise.resolve(true); };
  ctx2.endQueueAndTx();
  assert.deepStrictEqual(posted, ['/api/tx/cancel', '/api/queue/cancel 1', '/api/queue/cancel 2']);
}

// The update asks the band change's question first, by the same function, then ends things the
// same way, and only then shows its own review.
{
  const updatesUi = fs.readFileSync(path.join(__dirname, '..', 'app', 'updates_ui.js'), 'utf8');
  const review = extractFunction(updatesUi, 'openFwReview');
  assert(/confirmRetune\('Update'\)/.test(review), 'the band change dialog, with the verb Update');
  assert(/endQueueAndTx\(\)/.test(review), 'ended by the band change code path');
  assert(review.indexOf("confirmRetune('Update')") < review.indexOf('Update the station?'), 'that dialog first');
  assert(!/retuneEnds\(true\)|endsSentence/.test(review), 'the review itself names nothing it ends');
}

// No native confirm() is left on the retune path: it often cancels silently on phones.
['bandTap', 'listenChipTap', 'setRowFreq', 'applyPlusInput', 'applyChannels', 'rxOnlyTap', 'confirmRetune'].forEach(function (n) {
  assert(!/\bconfirm\(/.test(extractFunction(bandSrc, n)), n + ' must ask with askConfirm(), not confirm()');
});

// endsPhrase() is the sentence's clauses alone, which endsSentence() wraps.
assert.strictEqual(sb.endsPhrase(['ends your CQ', 'ends your QSO with K9ABC']), 'ends your CQ and ends your QSO with K9ABC');
assert.strictEqual(sb.endsPhrase([]), '');

console.log('ok');
