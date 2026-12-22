// The slot bar's receive cues and the HL2's radio chip: op_clock.js's own rxCue() and radioChipState(), so the bar
// says why a slot is not decoding for either radio, in the order the cues are checked.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const ctx = {};
vm.createContext(ctx);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_radio.js'), 'utf8'), ctx);  // op_radio.js, loaded whole
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'page.js'), 'utf8'), ctx);  // yn(): page.js, loaded whole
// rxCue(): op_clock.js, loaded whole.
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'op_clock.js'), 'utf8'), ctx);

const hl2 = (state, extra) => Object.assign({ radio: '6', cat_ready: '0', audio_rx: '0', decode_failed: '0',
  hl2: state, hl2_overload: '0' }, extra || {});

// The HL2: each transport state is its own reason, on the bar and the chip.
assert.strictEqual(ctx.rxCue(hl2('nolink')), 'No audio · no Ethernet link');
assert.strictEqual(ctx.rxCue(hl2('silent')), 'No audio · HL2 not answering');
assert.strictEqual(ctx.rxCue(hl2('busy')), 'No audio · HL2 busy, another program has it');
assert.strictEqual(ctx.rxCue(hl2('lost')), 'No audio · stream lost');
assert.strictEqual(ctx.rxCue(hl2('found')), 'No audio · HL2 found, starting');
assert.strictEqual(ctx.rxCue(hl2('listening')), 'No audio · Listen has the radio');
assert.strictEqual(ctx.radioChipState(hl2('listening')), 'busy', 'Listen has the receiver: busy, not gone');
assert.strictEqual(ctx.rxCue(hl2('streaming', { audio_rx: '1' })), '', 'streaming and decoding: nothing to say');
assert.strictEqual(ctx.rxCue(hl2('streaming', { audio_rx: '1', hl2_overload: '1' })), 'Overload · ADC clipping');
assert.strictEqual(ctx.rxCue(hl2('streaming', { audio_rx: '1', decode_failed: '1', hl2_overload: '1' })),
  'Not decoding · decoder could not start', 'the decoder outranks overload');
assert.strictEqual(ctx.radioChipState(hl2('nolink')), 'none');
assert.strictEqual(ctx.radioChipState(hl2('silent')), 'none');
assert.strictEqual(ctx.radioChipState(hl2('busy')), 'busy');
assert.strictEqual(ctx.radioChipState(hl2('lost')), 'streamlost', 'lost is red, like CAT lost');
assert.strictEqual(ctx.radioChipState(hl2('found')), 'found');
assert.strictEqual(ctx.radioChipState(hl2('streaming', { audio_rx: '1' })), 'rxonly');
// Firmware built to transmit on an HL2 says the radio can be keyed (cat_ready): ready, as a QMX is.
assert.strictEqual(ctx.radioChipState(hl2('streaming', { audio_rx: '1', cat_ready: '1' })), 'ready');
assert.strictEqual(ctx.radioChipState(hl2('streaming', { audio_rx: '1', cat_ready: '1', decode_failed: '1' })), 'nodecode');
assert.strictEqual(ctx.radioChipState(hl2('streaming', { cat_ready: '1' })), 'found', 'no audio yet');
assert.strictEqual(ctx.radioChipState(hl2('lost', { cat_ready: '1' })), 'streamlost', 'a stale cat_ready does not outrank a lost stream');

// The QMX: no audio, and why, from its USB presence and CAT.
const qmx = (extra) => Object.assign({ radio: '2', cat_ready: '1', audio_rx: '1', decode_failed: '0' }, extra || {});
assert.strictEqual(ctx.rxCue(qmx()), '', 'the QMX decoding: nothing to say');
assert.strictEqual(ctx.rxCue(qmx({ cat_ready: '0', audio_rx: '0' }), { present: false }), 'No audio · QMX not connected');
assert.strictEqual(ctx.rxCue(qmx({ audio_rx: '0' }), { present: true }), 'No audio · QMX audio down');
assert.strictEqual(ctx.rxCue(qmx({ cat_ready: '0', audio_rx: '0' }), { present: true }), 'No audio · QMX connecting');
// Nothing known of the USB port: the main board reports it only when it changes, so a sidekick
// that restarted has no word of it. With no CAT and no audio that reads as no radio, as the radio
// bar does, never "connecting" with nothing attached.
assert.strictEqual(ctx.rxCue(qmx({ cat_ready: '0', audio_rx: '0' }), null), 'No audio · QMX not connected');
assert.strictEqual(ctx.rxCue(qmx({ cat_ready: '0', audio_rx: '0' })), 'No audio · QMX not connected');
assert.strictEqual(ctx.rxCue(qmx({ audio_rx: '0' }), null), 'No audio · QMX audio down', 'CAT up says a radio is there, whatever the port said');
assert.strictEqual(ctx.rxCue(qmx({ decode_failed: '1' })), 'Not decoding · decoder could not start');
console.log('rx cue: all checks passed');
