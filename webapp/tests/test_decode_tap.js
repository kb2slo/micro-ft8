#!/usr/bin/env node
// Tap a decode row to reply (webapp.md, Decode rows and tap to reply): runs app.html's own
// decodeRowReplyable() and decodeTapAction(). A row replies only when its message is replyable
// (isReplyableDecode()) on a slot still open (slotReplyOpen()), and not while a reply from it is
// sending or queued; a tap on its callsign or grid link is the link's, never a reply.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');



const sb = { lastCfg: {} };
vm.createContext(sb);
const decodesSrc = fs.readFileSync(path.join(__dirname, '..', 'app', 'op_decodes.js'), 'utf8');
vm.runInContext(decodesSrc, sb);  // op_decodes.js, loaded whole
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_cues.js'), 'utf8'), sb);  // extractSenderCall()

const now = Date.UTC(2026, 9, 25, 14, 2, 36);
const slot = (endMs, lenMs) => Object.assign([], { ts: endMs, lenMs: lenMs || 15000 });
const fresh = slot(now - 6000), previous = slot(now - 21000), old = slot(now - 31000);
const cq = { id: 11, x: 'CQ POTA K4XYZ EM85', cq: true };
const rr73 = { id: 12, x: 'W9ABC G4ABC RR73', cq: false };
const report = { id: 13, x: 'KB2SLO VE3ABC R-09', cq: false, me: true };
const tap = (d, s, st) => sb.decodeRowReplyable(d, s, now, st);

assert(tap(cq, fresh), 'a CQ in the slot just ended');
assert(tap(cq, previous), 'and in the slot before it');
assert(!tap(cq, old), 'not past two slot lengths');
assert(tap(rr73, fresh), 'a closing RR73 is replyable');
assert(tap({ id: 14, x: 'W9ABC G4ABC 73', cq: false }, fresh), 'and a 73');
assert(!tap({ id: 0, x: 'CQ POTA K4XYZ EM85', cq: true }, fresh), 'a decode read from the heard ring has no ID to reply to');
assert(!tap(report, fresh), 'a report to us from a station in the queue is not a reply target: the station answers it');
// A message to us from a station the queue holds no entry for can be picked up, whatever it says.
const unanswered = (d, s, st) => sb.decodeRowReplyable(d, s, now, st, true);
assert(unanswered(report, fresh), 'a report to us from a station not in the queue is one');
assert(!unanswered(report, old), 'within the same two slots');
assert(!unanswered({ id: 15, x: 'W9ABC VE3ABC R-09', cq: false }, fresh), 'never a report to someone else');
assert(!unanswered(report, fresh, { phase: 'queued' }), 'and not once its reply is queued');
assert(sb.toMeUnanswered(report, ['K1ABC']) && !sb.toMeUnanswered(report, ['K1ABC', 'VE3ABC']), 'unanswered is: to us, and its sender not queued');
assert(!sb.toMeUnanswered(cq, []), 'a CQ is not a message to us');
assert(tap(cq, slot(now - 14000, 7500)) === true && !tap(cq, slot(now - 16000, 7500)), 'FT4 halves the window');

assert(!tap(cq, fresh, { phase: 'sending' }), 'not while its reply is sending');
assert(!tap(cq, fresh, { phase: 'queued' }), 'not once queued');
assert(tap(cq, fresh, { phase: 'refused' }), 'a refused reply can be tried again');

assert.strictEqual(sb.decodeTapAction(true, true), 'link', 'a callsign or grid link in a replyable row keeps its tap');
assert.strictEqual(sb.decodeTapAction(true, false), 'link');
assert.strictEqual(sb.decodeTapAction(false, true), 'reply', 'anywhere else on a replyable row replies');
assert.strictEqual(sb.decodeTapAction(false, false), 'none', 'a row that is not replyable does nothing');

// The row's markup carries the rule: a tappable row is a button with the callsign in its label,
// and the reply goes through the same checks as before (too old, another frequency).
assert(/role=button tabindex=0 aria-label="Reply to /.test(decodesSrc), 'a replyable row is a button for assistive technology');
assert(/function tryReply\(id\) \{\s*var why = replyTooOld\(id\) \|\| replyFrequencyMismatch\(id\);/.test(decodesSrc),
  'a tap is refused for an aged slot or another frequency');

// A redraw never moves rows under a finger: held while touched, just after the lift (the tap's
// click comes after it), and while a flick coasts; free once all three have passed.
const HOLD = sb.DECODE_HOLD_MS, t0 = 1e6;
const held = (o) => sb.decodeRedrawHeld(t0, Object.assign({ down: false, upAt: 0, scrollAt: 0 }, o));
assert(held({ down: true }), 'finger on the list');
assert(held({ upAt: t0 - HOLD + 50 }), 'just lifted: the click has not landed yet');
assert(held({ scrollAt: t0 - 100 }), 'still coasting');
assert(!held({ upAt: t0 - HOLD - 1, scrollAt: t0 - HOLD - 1 }), 'free after the hold');
assert(!held({}), 'never touched');
assert(sb.decodeRedrawHeld(t0, { down: false, upAt: 0, scrollAt: 0 }, true), 'a panel open over the list: its Apply and Cancel are not kept waiting');
assert(/async function sendReply\(id, ofCall\) \{[\s\S]*?renderDecodes\(true\);/.test(decodesSrc),
  'the operator\'s own reply redraws at once (Sending…), not after the hold');

console.log('PASS: decode tap to reply');
