#!/usr/bin/env node
// listen_cw.js (docs/architecture/listen.md, The page): Morse keyed here at a speed, a pitch and a level in
// noise, read back as text; and noise alone, read as nothing.
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const ctx = {};
vm.createContext(ctx);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'listen_cw.js'), 'utf8'), ctx);
const C = vm.runInContext('ListenCw', ctx);

let failed = false;
function check(ok, msg) {
  if (!ok) { console.error('FAIL: ' + msg); failed = true; }
}
function same(a, b, msg) {
  check(JSON.stringify(a) === JSON.stringify(b), msg + ' (got ' + JSON.stringify(a) + ', want ' + JSON.stringify(b) + ')');
}

// The same noise every run.
let seed = 7;
const rnd = () => (seed = (seed * 1664525 + 1013904223) >>> 0) / 4294967296;
const gauss = () => Math.sqrt(-2 * Math.log(rnd() + 1e-12)) * Math.cos(2 * Math.PI * rnd());

const RATE = 6000;
const KEYS = {};
for (const k in C.CODE) if (C.CODE[k].length === 1) KEYS[C.CODE[k]] = k;

// `text` keyed at o.wpm on a tone of o.hz, 0.3 of full scale (o.amp), half a second of nothing before it and a
// second after: 4 ms edges, a dash three dots (times o.weight), a dot between marks, three between letters
// (times o.letterGap) and seven between words (times o.wordGap), each length off by up to o.jitter of itself.
function keyed(text, o) {
  const dot = 1.2 / o.wpm * RATE, jitter = o.jitter || 0, out = [], edge = 0.004 * RATE;
  let phase = 0;
  const off = (len) => Math.round(len * (1 + jitter * (rnd() * 2 - 1)));
  const tone = (len) => {
    len = off(len);
    for (let i = 0; i < len; i++) {
      phase += 2 * Math.PI * o.hz / RATE;
      out.push(Math.min(1, i / edge, (len - i) / edge) * Math.sin(phase));
    }
  };
  const gap = (len) => { len = off(len); for (let i = 0; i < len; i++) out.push(0); };
  gap(RATE / 2);
  for (const word of text.split(' ')) {
    for (const letter of word) {
      const marks = KEYS[letter];
      for (let i = 0; i < marks.length; i++) {
        tone(marks[i] === '.' ? dot : 3 * dot * (o.weight || 1));
        if (i < marks.length - 1) gap(dot);
      }
      gap(3 * dot * (o.letterGap || 1));
    }
    gap(4 * dot * (o.wordGap || 1));
  }
  gap(RATE);
  return Float32Array.from(out, (x) => x * (o.amp === undefined ? 0.3 : o.amp));
}

// Noise of `rms` added; `fade` seconds a cycle of fading between 0.3 and 0.9; then, with `levelled`, a gain
// that follows the peak down at once and back up over 1.5 s, as the station's does (listen_dsp.c).
function onAir(x, o) {
  x = Float32Array.from(x);
  for (let i = 0; i < x.length; i++) x[i] += (o.noise || 0) * gauss();
  if (o.fade) for (let i = 0; i < x.length; i++) x[i] *= 0.6 + 0.3 * Math.sin(2 * Math.PI * i / RATE / o.fade);
  if (o.levelled) {
    let envelope = 0.01;
    for (let i = 0; i < x.length; i++) {
      const size = Math.abs(x[i]);
      envelope = size > envelope ? size : envelope * (1 - 1 / (1.5 * RATE));
      x[i] *= 0.5 / envelope;
    }
  }
  return x;
}

// Read 42 ms at a time, as the audio arrives.
function read(x) {
  const d = C.newDecoder(RATE);
  let text = '';
  for (let i = 0; i < x.length; i += 252) text += C.push(d, x.subarray(i, i + 252));
  return { text: text.trim(), state: C.state(d) };
}
const heard = (text, o) => read(onAir(keyed(text, o), o));

const TEXT = 'CQ CQ DE KB2SLO KB2SLO K';

// ---- Speed
for (const wpm of [5, 12, 20, 35]) {
  const r = heard(TEXT, { wpm: wpm, hz: 600 });
  same(r.text, TEXT, wpm + ' words a minute is read');
  check(Math.abs(r.state.wpm - wpm) <= Math.max(1, wpm * 0.08), 'and its speed found: ' + r.state.wpm);
}
same(heard(TEXT, { wpm: 38, hz: 600 }).text, TEXT, '38 words a minute, near the fastest read');

// ---- Pitch: a signal not quite tuned in
for (const hz of [430, 712, 850]) {
  const r = heard(TEXT, { wpm: 20, hz: hz });
  same(r.text, TEXT, 'a tone at ' + hz + ' Hz is read');
  check(Math.abs(r.state.pitch - hz) <= 13, 'and found there: ' + r.state.pitch);
}

// ---- A station well off the pitch, heard through the skirts of the page's filter, is read too
for (const hz of [1425, 2100]) {
  const r = heard(TEXT, { wpm: 13, hz: hz, noise: 0.03 });
  same(r.text, TEXT, 'a tone at ' + hz + ' Hz is read');
  check(Math.abs(r.state.pitch - hz) <= 13, 'and found there: ' + r.state.pitch);
}
// but not in place of the one tuned in: a weaker station on the pitch is the one read, through its pauses,
{
  const tuned = keyed('CQ CQ DE KB2SLO K CQ CQ DE KB2SLO K CQ CQ DE KB2SLO K', { wpm: 20, hz: 600, amp: 0.1, wordGap: 8 });
  const other = keyed('W1AW W1AW W1AW W1AW W1AW W1AW W1AW W1AW', { wpm: 15, hz: 1425, amp: 0.4 });
  const both = new Float32Array(Math.max(tuned.length, other.length));
  for (let i = 0; i < both.length; i++) both[i] = (tuned[i] || 0) + (other[i] || 0);
  const r = read(onAir(both, { noise: 0.01 }));
  check(tuned.length > other.length && r.text === 'CQ CQ DE KB2SLO K CQ CQ DE KB2SLO K CQ CQ DE KB2SLO K', 'the station on the pitch is read, not a stronger one further off: ' + r.text);
}
// and the decoder comes back to the pitch when a station starts there.
{
  const other = keyed('W1AW W1AW', { wpm: 15, hz: 1425 }), tuned = keyed(TEXT, { wpm: 20, hz: 600, amp: 0.1 });
  const both = new Float32Array(other.length + tuned.length);
  both.set(other);
  both.set(tuned, other.length);
  for (let i = other.length; i < both.length; i++) both[i] += 0.3 * Math.sin(2 * Math.PI * 1425 * i / RATE) * (Math.floor(i / 900) % 2);
  const r = read(onAir(both, { noise: 0.01 }));
  check(r.text.indexOf('W1AW W1AW') === 0 && r.text.indexOf('KB2SLO KB2SLO K') > 0, 'a station on the pitch takes over from one further off: ' + r.text);
}

// ---- A hand's sending
same(heard(TEXT, { wpm: 25, hz: 600, jitter: 0.2 }).text, TEXT, 'lengths a fifth off are read');
same(heard(TEXT, { wpm: 18, hz: 600, weight: 1.3, letterGap: 1.5, wordGap: 1.5 }).text, TEXT, 'and long dashes and wide spacing');
same(heard('TU 73 ES HNY DE KB2SLO', { wpm: 15, hz: 600, weight: 0.75, jitter: 0.08 }).text, 'TU 73 ES HNY DE KB2SLO', 'dashes short of three dots are still dashes: a 3 is not read as a 4');
{
  const long = 'THE BAND HAS BEEN BAD FOR SURE BUT U GOT THAT PADDLE MASTERED NOW';
  same(heard(long, { wpm: 20, hz: 600, letterGap: 1.8, wordGap: 1.8, jitter: 0.1 }).text.slice(-40), long.slice(-40), 'letters spaced nearly twice as wide are not read as words, once a few have been heard');
  same(heard(long, { wpm: 20, hz: 600, jitter: 0.1 }).text, long, 'and letters spaced as they should be are words as sent');
}
same(heard('5NN TU 73 = KB2SLO/P ?', { wpm: 22, hz: 600 }).text, '5NN TU 73 = KB2SLO/P ?', 'figures and punctuation');

// ---- Noise. 0.1 against a tone of 0.3 is 3.5 dB of signal over noise in the audio's 3 kHz.
same(heard(TEXT, { wpm: 20, hz: 600, noise: 0.05 }).text, TEXT, 'read in a little noise');
same(heard(TEXT, { wpm: 20, hz: 600, noise: 0.1 }).text, TEXT, 'and in more');
// A weak one: 0.4 against a tone of 0.3 is the tone 12 dB over the noise in 50 Hz, 8.5 dB under it in the
// audio's 3 kHz, read whole through the lane as long as its dot.
for (const wpm of [13, 20]) same(heard(TEXT, { wpm: wpm, hz: 600, noise: 0.4 }).text, TEXT, 'read 12 dB over the noise in 50 Hz, at ' + wpm + ' words a minute');
// Levelled, the noise before the first letter is as loud as the signal, and may leave a mark in front of it.
check(heard(TEXT, { wpm: 22, hz: 650, noise: 0.03, levelled: true }).text.endsWith('Q CQ DE KB2SLO KB2SLO K'), 'read through the station\'s levelling, which brings the noise up between words: ' + heard(TEXT, { wpm: 22, hz: 650, noise: 0.03, levelled: true }).text);
check(heard(TEXT, { wpm: 22, hz: 600, noise: 0.03, fade: 3 }).text.endsWith('Q CQ DE KB2SLO KB2SLO K'), 'and through a fade of 10 dB every 3 s: ' + heard(TEXT, { wpm: 22, hz: 600, noise: 0.03, fade: 3 }).text);

// ---- Nothing is made of noise
const noise = new Float32Array(RATE * 120);
same(read(onAir(noise, { noise: 0.1 })).text, '', 'two minutes of noise read as nothing');
same(read(onAir(noise, { noise: 0.1, levelled: true })).text, '', 'levelled too');
same(read(onAir(noise, { noise: 0.1 })).state.signal, false, 'and the decoder says there is no signal');
same(heard(TEXT, { wpm: 20, hz: 600, noise: 1.2 }).text, '', 'a signal too far under the noise is left unread, not guessed at');

// ---- Another station answers, faster
{
  const first = keyed('CQ CQ DE KB2SLO KB2SLO K', { wpm: 13, hz: 600 }), second = keyed('KB2SLO DE W1AW W1AW UR 5NN 5NN TX BK', { wpm: 26, hz: 600 });
  const both = new Float32Array(first.length + second.length);
  both.set(first);
  both.set(second, first.length);
  const r = read(both);
  check(r.text.startsWith('CQ CQ DE KB2SLO KB2SLO K') && r.text.endsWith('W1AW UR 5NN 5NN TX BK'), 'a reply at twice the speed is read within a few letters: ' + r.text);
  check(Math.abs(r.state.wpm - 26) <= 2, 'and its speed found: ' + r.state.wpm);
}

// ---- The dot's length
same(C.dotOf([30, 30, 30, 30]), 0, 'marks all of one length say nothing of a dot\'s');
check(Math.abs(C.dotOf([30, 90, 30, 90, 90]) - 30) < 1e-9, 'dots and dashes give it');
check(Math.abs(C.dotOf([30, 90, 31, 88, 29, 92, 4, 5, 3]) - 30) < 1.5, 'and a few false marks out of noise do not move it');

if (failed) process.exit(1);
console.log('listen_cw: all passed');
