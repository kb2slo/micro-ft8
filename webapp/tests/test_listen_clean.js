#!/usr/bin/env node
// listen_clean.js (docs/architecture/listen.md, The page): AM's de-emphasis against NRSC-1's curve, and noise
// reduction on noise, on a signal that comes and goes in noise, and on a steady whistle.
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const app = path.join(__dirname, '..', 'app');
const ctx = {};
vm.createContext(ctx);
vm.runInContext(fs.readFileSync(path.join(app, 'listen_clean.js'), 'utf8'), ctx);
const C = vm.runInContext('ListenClean', ctx);

let failed = false;
function check(ok, msg) {
  if (!ok) { console.error('FAIL: ' + msg); failed = true; }
}
const db = (x) => 10 * Math.log10(x + 1e-30);
function power(x, from, to) {
  let s = 0;
  for (let i = from; i < to; i++) s += x[i] * x[i];
  return s / (to - from);
}
// Noise the same every run: a linear congruential generator, twelve of its numbers summed for a bell curve.
function noiseMaker(seed) {
  let state = seed >>> 0;
  const next = () => { state = (Math.imul(state, 1664525) + 1013904223) >>> 0; return state / 4294967296; };
  return () => { let s = -6; for (let i = 0; i < 12; i++) s += next(); return s; };
}

// ---- De-emphasis
{
  check(Math.abs(C.deemphasisCurve(0) - 1) < 1e-9, 'the curve is 1 at DC');
  check(Math.abs(20 * Math.log10(C.deemphasisCurve(2122)) + 2.76) < 0.05, 'about 3 dB down at 2,122 Hz, less the little its zero gives back');
  check(Math.abs(20 * Math.log10(C.deemphasisCurve(10000)) + 10) < 0.3, 'and 10 dB down at 10 kHz, as NRSC-1 lifts it');
  let worst = 0;
  for (const hz of [50, 100, 400, 1000, 2122, 3000, 4000, 4500]) {
    const d = C.newDeemphasis(12000), y = new Float64Array(12000);
    for (let i = 0; i < 12000; i++) y[i] = C.deemphasis(d, Math.sin(2 * Math.PI * hz * i / 12000));
    const got = Math.sqrt(2 * power(y, 6000, 12000));
    worst = Math.max(worst, Math.abs(20 * Math.log10(got / C.deemphasisCurve(hz))));
  }
  check(worst < 0.5, 'at 12 kHz the filter is within half a dB of the curve from 50 Hz to 4.5 kHz (' + worst.toFixed(2) + ' dB)');
}

// ---- The transform
{
  const n = 256, re = new Float32Array(n), im = new Float32Array(n), was = new Float32Array(n);
  for (let i = 0; i < n; i++) was[i] = re[i] = Math.cos(2 * Math.PI * 10 * i / n) + 0.25 * Math.sin(2 * Math.PI * 33 * i / n);
  C.fft(re, im, false);
  check(Math.abs(re[10] - n / 2) < 1e-2 && Math.abs(im[33] + n / 8) < 1e-2 && Math.abs(re[11]) < 1e-2, 'a tone lands in its bin, at half its length times its amplitude');
  C.fft(re, im, true);
  let off = 0;
  for (let i = 0; i < n; i++) off = Math.max(off, Math.abs(re[i] - was[i]), Math.abs(im[i]));
  check(off < 1e-4, 'and there and back is where it began');
}

// ---- Noise reduction
function through(rate, x, opts) {
  const s = C.newDenoiser(rate, opts), y = new Float32Array(x.length);
  for (let i = 0; i < x.length; i++) y[i] = C.denoise(s, x[i]);
  return { y, s };
}
{
  check(C.newDenoiser(12000).n === 256 && C.newDenoiser(6000).n === 128, 'a piece is 21 ms: 256 samples at 12 kHz and 128 at 6 kHz');
  // With no noise there is nothing to take out: what went in comes out, one piece later.
  const rate = 12000, n = 256, x = new Float32Array(3 * rate);
  for (let i = 0; i < x.length; i++) x[i] = (Math.floor(i / 4800) % 2 ? 0 : 0.4) * Math.sin(2 * Math.PI * (500 + 700 * Math.floor(i / 9600)) * i / rate);
  const clean = through(rate, x).y;
  let off = 0;
  for (let i = rate; i < x.length - n; i++) off = Math.max(off, Math.abs(clean[i + n] - x[i]));
  check(off < 0.02, 'tones that come and go, with no noise, come out as they went in, 256 samples later (off by ' + off.toFixed(4) + ')');
  let nan = false;
  const quiet = through(rate, new Float32Array(rate)).y;
  for (let i = 0; i < quiet.length; i++) if (!(quiet[i] === 0)) nan = true;
  check(!nan, 'silence in is silence out');

  // Noise alone comes down by nearly the depth, and what it is taken to be is what it is.
  for (const r of [12000, 6000]) {
    const g = noiseMaker(7), nz = new Float32Array(8 * r);
    for (let i = 0; i < nz.length; i++) nz[i] = 0.05 * g();
    const out = through(r, nz);
    const less = db(power(nz, 3 * r, 8 * r)) - db(power(out.y, 3 * r, 8 * r));
    check(less > C.NR_DEPTH_DB - 2 && less <= C.NR_DEPTH_DB + 0.5, 'at ' + r + ' Hz noise alone is ' + less.toFixed(1) + ' dB quieter: nearly the depth of ' + C.NR_DEPTH_DB + ' dB');
    // A bin's power of white noise of power p, through this window: p times the sum of the window's squares.
    let w2 = 0, est = 0;
    for (let i = 0; i < out.s.n; i++) w2 += out.s.win[i] * out.s.win[i];
    for (let k = 4; k < out.s.bins - 4; k++) est += out.s.noise[k];
    est /= out.s.bins - 8;
    const miss = db(est) - db(power(nz, 0, nz.length) * w2);
    check(Math.abs(miss) < 1.0, 'and its estimate of the noise is within 1 dB of the noise (' + miss.toFixed(2) + ' dB): NR_BIAS holds');
    const deep = through(r, nz, { depthDb: 20 });
    const more = db(power(nz, 3 * r, 8 * r)) - db(power(deep.y, 3 * r, 8 * r));
    check(more > less + 4, 'a greater depth asked for is a greater depth (' + more.toFixed(1) + ' dB)');
  }

  // A signal that comes and goes in noise: the signal kept, the noise between it turned down.
  {
    const g = noiseMaker(11), len = 8 * rate, sig = new Float32Array(len), mix = new Float32Array(len);
    for (let i = 0; i < len; i++) {
      const on = Math.floor(i / 3600) % 2 === 0;   // 0.3 s on, 0.3 s off
      sig[i] = on ? 0.3 * Math.sin(2 * Math.PI * 700 * i / rate) + 0.15 * Math.sin(2 * Math.PI * 1900 * i / rate) : 0;
      mix[i] = sig[i] + 0.03 * g();
    }
    const out = through(rate, mix).y;
    let onIn = 0, onOut = 0, offIn = 0, offOut = 0, errIn = 0, errOut = 0, nOn = 0, nOff = 0;
    for (let i = 3 * rate; i < len - n; i++) {
      const at = i % 7200, d = out[i + n] - sig[i], e = mix[i] - sig[i];
      if (at > 600 && at < 3000) { onIn += mix[i] * mix[i]; onOut += out[i + n] * out[i + n]; errIn += e * e; errOut += d * d; nOn++; }
      if (at > 4200 && at < 6600) { offIn += mix[i] * mix[i]; offOut += out[i + n] * out[i + n]; nOff++; }
    }
    check(Math.abs(db(onOut / nOn) - db(onIn / nOn)) < 0.7, 'a signal in noise comes through at its level (' + (db(onOut / nOn) - db(onIn / nOn)).toFixed(2) + ' dB)');
    check(db(offIn / nOff) - db(offOut / nOff) > 9, 'the noise between is ' + (db(offIn / nOff) - db(offOut / nOff)).toFixed(1) + ' dB quieter');
    check(db(errIn / nOn) - db(errOut / nOn) > 3, 'and under the signal what is not the signal is ' + (db(errIn / nOn) - db(errOut / nOn)).toFixed(1) + ' dB less');
  }

  // A steady whistle is noise: learnt in a couple of seconds and turned down.
  {
    const g = noiseMaker(3), len = 6 * rate, x2 = new Float32Array(len);
    for (let i = 0; i < len; i++) x2[i] = 0.2 * Math.sin(2 * Math.PI * 3000 * i / rate) + 0.01 * g();
    const out = through(rate, x2).y;
    const less = db(power(x2, 4 * rate, 6 * rate)) - db(power(out, 4 * rate, 6 * rate));
    check(less > 8, 'a steady whistle is ' + less.toFixed(1) + ' dB quieter after four seconds');
  }
}

// ---- Hum
{
  const RATE = 12000;
  // A tone's level in x from `from` on, dB, by a windowed look at its frequency alone.
  const level = (x, hz, from) => {
    let re = 0, im = 0;
    const m = x.length - from;
    for (let i = 0; i < m; i++) {
      const w = 0.5 - 0.5 * Math.cos(2 * Math.PI * i / m);
      re += x[from + i] * w * Math.cos(2 * Math.PI * hz * i / RATE);
      im += x[from + i] * w * Math.sin(2 * Math.PI * hz * i / RATE);
    }
    return db((re * re + im * im) / m / m);
  };
  // `seconds` of programme (noise) with tones over it: [hz, amplitude, from second, to second] each.
  const made = (seconds, tones, seed) => {
    const noise = noiseMaker(seed), x = new Float64Array(seconds * RATE);
    for (let i = 0; i < x.length; i++) {
      x[i] = 0.02 * noise();
      for (const [hz, amp, from, to] of tones) if (i >= (from || 0) * RATE && i < (to || seconds) * RATE) x[i] += amp * Math.sin(2 * Math.PI * hz * i / RATE);
    }
    return x;
  };
  const run = (x) => {
    const h = C.newHum(RATE), y = new Float64Array(x.length), found = [];
    for (let i = 0; i < x.length; i++) {
      y[i] = C.hum(h, x[i]);
      if ((i + 1) % RATE === 0) found.push(C.humLines(h).join(','));
    }
    return { y, found, lines: C.humLines(h) };
  };

  // A transmitter's hum: twice the mains and its multiples, and a programme tone between two of them.
  let x = made(16, [[120, 0.05], [240, 0.02], [360, 0.01], [180, 0.02], [135, 0.02]], 7);
  let got = run(x);
  check(got.lines.join(',') === '120,180,240,360', 'hum at 120 Hz and its multiples is found, got ' + got.lines);
  check(got.found[1] === '' && got.found[5] === '120,180,240,360', 'not on one block\'s word, and within six seconds: ' + got.found.slice(0, 6).join(' | '));
  for (const hz of [120, 180, 240, 360]) {
    const down = level(x, hz, 8 * RATE) - level(got.y, hz, 8 * RATE);
    check(down > 25, hz + ' Hz comes down by 25 dB or more, got ' + down.toFixed(1));
  }
  let moved = Math.abs(level(x, 135, 8 * RATE) - level(got.y, 135, 8 * RATE));
  check(moved < 0.5, 'a tone 15 Hz from a line is left within half a dB, moved ' + moved.toFixed(2));
  moved = Math.abs(db(power(x, 8 * RATE, 16 * RATE) - (0.05 * 0.05 + 0.02 * 0.02 + 0.01 * 0.01 + 0.02 * 0.02) / 2) - db(power(got.y, 8 * RATE, 16 * RATE)));
  check(moved < 0.3, 'and the programme is as loud as it was, moved ' + moved.toFixed(2));

  // The other mains: 50 Hz and twice it.
  got = run(made(10, [[50, 0.03], [100, 0.05], [150, 0.02]], 8));
  check(got.lines.join(',') === '50,100,150', '50 Hz hum is found too, got ' + got.lines);

  // No hum, nothing done: the samples themselves come back.
  x = made(10, [], 9);
  got = run(x);
  check(got.lines.length === 0 && got.y.every((v, i) => v === x[i]), 'programme with no hum is not touched');

  // A steady tone alone on a multiple is programme (a time station's 500 Hz is over the top line; 300 Hz is not).
  x = made(12, [[300, 0.05], [350, 0.05]], 10);
  got = run(x);
  check(got.found.every((f) => f === '') && got.y.every((v, i) => v === x[i]), 'a tone alone on a multiple, with no mains line, is not hum');

  // A bass note on a line for under two seconds is not hum either.
  got = run(made(12, [[120, 0.05, 2, 3.9]], 11));
  check(got.found.every((f) => f === ''), 'a note that lasts under two seconds is not hum: ' + got.found.join('|'));

  // Hum that stops is let go, and its multiples with it.
  got = run(made(24, [[120, 0.05, 0, 10], [240, 0.02]], 12));
  check(got.found[9] === '120,240' && got.lines.length === 0, 'when the line at twice the mains goes, the notches go: ' + got.found.join('|'));
}

// ---- The two together
{
  const plain = C.newCleaner(6000, {}), am = C.newCleaner(12000, { am: true }), both = C.newCleaner(12000, { am: true, nr: true });
  check(C.clean(plain, 0.25) === 0.25, 'a sideband with noise reduction off is left as it is');
  check(am.de && !am.dn && both.de && both.dn && !plain.de && !plain.dn, 'AM has its de-emphasis, and noise reduction is there when asked for');
  check(am.hum && both.hum && !plain.hum, 'and only AM is looked over for hum');
  let y = 0;
  for (let i = 0; i < 2000; i++) y = C.clean(am, 0.25);
  check(Math.abs(y - 0.25) < 1e-3, 'de-emphasis leaves a steady level where it was');
}

if (failed) process.exit(1);
console.log('listen_clean: all passed');
