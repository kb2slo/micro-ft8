#!/usr/bin/env node
// listen_sstv.js (docs/architecture/listen.md, The page): a picture sent here (sstv_encode.js) in each mode,
// off the dial, by a clock that is not ours, in noise and with samples missing, read back as that picture; one
// joined part way, known by its lines, weak or strong; and noise, a voice's tones, Morse and a teleprinter, read as none.
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const enc = require('./sstv_encode.js');

const ctx = {};
vm.createContext(ctx);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'listen_sstv.js'), 'utf8'), ctx);
const S = vm.runInContext('ListenSstv', ctx);

let failed = false;
function check(ok, msg) {
  if (!ok) { console.error('FAIL: ' + msg); failed = true; }
}

const RATE = 6000;
let seed = 11;
const rnd = () => (seed = (seed * 1664525 + 1013904223) >>> 0) / 4294967296;
const gauss = () => Math.sqrt(-2 * Math.log(rnd() + 1e-12)) * Math.cos(2 * Math.PI * rnd());

// Eight bars of colour across, their brightness falling down the picture, and a grey ramp in the top 16 lines:
// flat stretches whose middles say whether a colour is right, and edges that say whether a line is in place.
const BARS = [[255, 255, 255], [255, 255, 0], [0, 255, 255], [0, 255, 0], [255, 0, 255], [255, 0, 0], [0, 0, 255], [40, 40, 40]];
function pixel(x, y) {
  if (y < 16) { const g = Math.round(x * 255 / 319); return [g, g, g]; }
  const k = 1 - 0.6 * y / 255;
  return BARS[Math.floor(x / 40)].map((v) => Math.round(v * k));
}

// The audio in pieces as a page gets it, with `holes` ({ at, n } in samples) taken out and told as gaps.
function read(audio, holes) {
  const d = S.newDecoder(RATE);
  let i = 0, gap = 0, changes = 0, told = 0;
  holes = (holes || []).slice();
  while (i < audio.length) {
    let n = Math.min(audio.length - i, 400 + Math.floor(rnd() * 3000));
    if (holes.length && holes[0].at < i + n) {
      if (holes[0].at > i) n = holes[0].at - i;
      else { gap = holes[0].n; i += gap; holes.shift(); continue; }
    }
    if (S.push(d, audio.subarray(i, i + n), gap)) { changes++; if (!S.picture(d)) told++; }
    gap = 0;
    i += n;
  }
  check(!told, 'a change is never told with no picture to show');
  return { d, pic: S.picture(d), changes };
}

// How far the picture read is from the one sent: the mean difference, 0 to 255, over the middles of the bars
// (a bar's edge is blurred by the channel, and is not what is being asked), and the worst line's.
function off(pic, lines, skip) {
  let sum = 0, n = 0, worst = 0;
  for (let y = 16; y < lines; y++) {
    if (skip && skip(y)) continue;
    let ls = 0, ln = 0;
    for (let x = 0; x < 320; x++) {
      if (x % 40 < 10 || x % 40 >= 30) continue;
      const want = pixel(x, y);
      for (let c = 0; c < 3; c++) { ls += Math.abs(pic.rgba[(y * 320 + x) * 4 + c] - want[c]); ln++; }
    }
    sum += ls; n += ln;
    worst = Math.max(worst, ls / ln);
  }
  return { mean: sum / n, worst };
}
// Where the first edge is about line y (white to yellow, the blue falling at x = 40), in pixels, over nine
// lines so that noise in one does not move it: a slant moves it.
function edge(pic, y) {
  for (let x = 20; x < 60; x++) {
    let sum = 0;
    for (let k = y - 4; k <= y + 4; k++) sum += pic.rgba[(k * 320 + x) * 4 + 2];
    if (sum / 9 < 0.5 * pixel(0, y)[2]) return x;
  }
  return -1;
}

const noisy = (a, sigma) => { const o = new Float32Array(a.length); for (let i = 0; i < a.length; i++) o[i] = a[i] + sigma * gauss(); return o; };

// Each mode, clean and on the dial: named, whole, and the picture sent.
for (const [code, name] of [[60, 'Scottie 1'], [56, 'Scottie 2'], [44, 'Martin 1'], [40, 'Martin 2']]) {
  const r = read(enc.encode(code, pixel, { lead: 0.7, tail: 1 }));
  check(r.pic && r.pic.name === name, name + ': the header names it (got ' + (r.pic && r.pic.name) + ')');
  if (!r.pic) continue;
  check(r.pic.done && !r.pic.lost && r.pic.lines === 256, name + ': all 256 lines, then done (' + r.pic.lines + ')');
  const e = off(r.pic, 256);
  check(e.mean < 6 && e.worst < 14, name + ': the picture sent (mean ' + e.mean.toFixed(1) + ', worst line ' + e.worst.toFixed(1) + ')');
  check(Math.abs(edge(r.pic, 20) - 40) <= 1 && Math.abs(edge(r.pic, 250) - 40) <= 1, name + ': edges in place top and bottom (' + edge(r.pic, 20) + ', ' + edge(r.pic, 250) + ')');
  let ramp = 0;
  for (let x = 20; x < 300; x += 20) ramp = Math.max(ramp, Math.abs(r.pic.rgba[(8 * 320 + x) * 4 + 1] - pixel(x, 8)[1]));
  check(ramp < 12, name + ': the grey ramp is a ramp (worst ' + ramp + ')');
  check(r.changes > 50, name + ': drawn as it arrives, not at the end (' + r.changes + ' changes)');
}

// A sender 120 Hz off the dial (a tap on the waterfall is no nearer) whose clock is a fifth of a percent
// from ours, in noise: the colours are still right and the picture does not slant.
{
  const r = read(noisy(enc.encode(60, pixel, { lead: 0.5, tail: 1, off: 120, clock: 1.002 }), 0.05));
  check(r.pic && r.pic.name === 'Scottie 1' && r.pic.lines === 256, 'off the dial and off the clock: read whole');
  if (r.pic) {
    const e = off(r.pic, 256);
    check(e.mean < 12, 'off the dial: the colours are right (mean ' + e.mean.toFixed(1) + ')');
    check(Math.abs(edge(r.pic, 250) - 40) <= 2, 'off the clock: no slant (the edge at 40 is at ' + edge(r.pic, 250) + ' at the bottom; unfollowed it would be 80 or more pixels along)');
  }
  const low = read(enc.encode(44, pixel, { lead: 0.5, tail: 1, off: -150, clock: 0.9985 }));
  check(low.pic && low.pic.lines === 256 && off(low.pic, 256).mean < 8 && Math.abs(edge(low.pic, 250) - 40) <= 2,
    'the other way, Martin 1: ' + (low.pic && off(low.pic, 256).mean.toFixed(1) + ', edge ' + edge(low.pic, 250)));
}

// Weak: 5 dB over the noise in 3 kHz. Rough, but the picture and in place.
{
  const r = read(noisy(enc.encode(40, pixel, { lead: 0.5, tail: 1 }), 0.2));
  check(r.pic && r.pic.lines === 256 && !r.pic.lost, 'weak: read to the end');
  if (r.pic) {
    const e = off(r.pic, 256);
    check(e.mean < 40, 'weak: still the picture (mean ' + e.mean.toFixed(1) + ')');
    check(Math.abs(edge(r.pic, 250) - 40) <= 3, 'weak: still in place (' + edge(r.pic, 250) + ')');
  }
}

// Speckle: in that noise, what is shown is nearer the picture sent than what was read, by a tenth or more;
// and a clean picture's fine detail, lines two pixels wide and two lines tall, is shown as it was read.
{
  const r = read(noisy(enc.encode(60, pixel, { lead: 0.5, tail: 1 }), 0.2));
  check(!!r.pic && r.pic.lines === 256, 'speckled: read to the end');
  if (r.pic) {
    const shown = off(r.pic, 256).mean, asRead = off({ rgba: r.pic.read }, 256).mean;
    check(shown < 0.9 * asRead, 'speckled: shown nearer the picture than read (' + shown.toFixed(1) + ' against ' + asRead.toFixed(1) + ')');
  }
  const fine = (x, y) => (y < 16 ? pixel(x, y) : (x % 16 < 2) !== (y % 12 < 2) ? [235, 235, 235] : [20, 60, 120]);
  const f = read(enc.encode(60, fine, { lead: 0.5, tail: 1 }));
  check(!!f.pic && f.pic.lines === 256, 'fine detail: read to the end');
  if (f.pic) {
    let changed = 0;
    for (let i = 0; i < f.pic.rgba.length; i++) if (f.pic.rgba[i] !== f.pic.read[i]) changed++;
    check(changed < f.pic.rgba.length * 0.002, 'fine detail: shown as read (' + changed + ' of ' + f.pic.rgba.length + ' values changed)');
  }
}

// Samples missing, as the station's link loses them: 750 at once, and 250 twice. The lines they fell in are
// spoiled and every other line is where it belongs.
{
  const audio = enc.encode(60, pixel, { lead: 0.5, tail: 1 });
  const holes = [{ at: 20 * RATE, n: 750 }, { at: 50 * RATE, n: 250 }, { at: 80 * RATE + 77, n: 250 }];
  const r = read(audio, holes);
  check(r.pic && r.pic.lines === 256 && !r.pic.lost, 'with holes: read to the end');
  if (r.pic) {
    const lineS = 0.42822, first = 0.5 + 0.91;
    const hit = (y) => holes.some((h) => Math.abs(first + (y + 0.5) * lineS - (h.at + h.n / 2) / RATE) < lineS + h.n / RATE);
    const e = off(r.pic, 256, hit);
    check(e.mean < 6 && e.worst < 20, 'with holes: the lines not hit are right (mean ' + e.mean.toFixed(1) + ', worst ' + e.worst.toFixed(1) + ')');
    check(Math.abs(edge(r.pic, 60) - 40) <= 1 && Math.abs(edge(r.pic, 250) - 40) <= 1, 'with holes: no shear after them (' + edge(r.pic, 60) + ', ' + edge(r.pic, 250) + ')');
  }
}

// Samples lost that nobody counted, 700 of them a third of the way down, and 300 put in further on: the lines
// move with them, are found again within a few, and the picture goes on to its end as the one picture.
for (const [code, name, lineS] of [[60, 'Scottie 1', 0.42822], [40, 'Martin 2', 0.226798]]) {
  const whole = enc.encode(code, pixel, { lead: 0.5, tail: 1 });
  const cutAt = Math.round((1.41 + 80.4 * lineS) * RATE), addAt = Math.round((1.41 + 160.6 * lineS) * RATE);
  const audio = new Float32Array(whole.length - 700 + 300);
  audio.set(whole.subarray(0, cutAt));
  audio.set(whole.subarray(cutAt + 700, addAt), cutAt);
  audio.set(whole.subarray(addAt - 300, addAt), addAt - 700);   // 300 samples heard twice
  audio.set(whole.subarray(addAt), addAt - 400);
  const r = read(noisy(audio, 0.02));
  check(r.pic && !r.pic.joined && r.pic.name === name && r.pic.lines === 256 && !r.pic.lost, name + ' slipped: still the one picture, to its end (' + (r.pic && r.pic.lines) + ' lines' + (r.pic && r.pic.joined ? ', joined' : '') + ')');
  if (!r.pic) continue;
  check(Math.abs(edge(r.pic, 70) - 40) <= 1 && Math.abs(edge(r.pic, 90) - 40) <= 2 && Math.abs(edge(r.pic, 150) - 40) <= 2 && Math.abs(edge(r.pic, 172) - 40) <= 2 && Math.abs(edge(r.pic, 250) - 40) <= 2,
    name + ' slipped: in place before, within ten lines after each slip, and at the end (' + [70, 90, 150, 172, 250].map((y) => edge(r.pic, y)).join(', ') + ')');
}

// A fade to nothing for eight seconds in the middle: the lines after it are in place, kept by the lines before.
{
  const audio = enc.encode(60, pixel, { lead: 0.5, tail: 1 });
  for (let i = 40 * RATE; i < 48 * RATE; i++) audio[i] = 0;
  const r = read(noisy(audio, 0.02));
  check(r.pic && r.pic.lines === 256 && !r.pic.lost, 'a fade: read to the end');
  if (r.pic) check(Math.abs(edge(r.pic, 150) - 40) <= 1 && Math.abs(edge(r.pic, 250) - 40) <= 1, 'a fade: in place after it (' + edge(r.pic, 150) + ', ' + edge(r.pic, 250) + ')');
}

// The sender stops a quarter of the way down: the picture ends, marked as lost, and is not drawn on in noise.
{
  const r = read(noisy(enc.encode(40, pixel, { lead: 0.5, tail: 40, lines: 64 }), 0.02));
  check(r.pic && r.pic.done && r.pic.lost, 'the sender stops: the picture ends as lost');
  if (r.pic) check(r.pic.lines >= 64 && r.pic.lines < 64 + 80, 'and not long after (' + r.pic.lines + ' lines)');
}

// A second picture begins before the first is done: it replaces it.
{
  const a = enc.encode(40, pixel, { lead: 0.5, lines: 30 }), b = enc.encode(56, pixel, { lead: 1, tail: 1, lines: 20 });
  const both = new Float32Array(a.length + b.length);
  both.set(a); both.set(b, a.length);
  const r = read(both);
  check(r.pic && r.pic.name === 'Scottie 2' && r.pic.lines >= 20, 'a second header starts a second picture (' + (r.pic && r.pic.name) + ')');
}

// A picture tuned in part way, its header missed: known by its lines' pulses, drawn from where it was joined.
// The picture's lines are nearly alike, so which was drawn first is told by how many were drawn; the colours by fit.
function joinedAt(pic, lines) {
  let best = { k: -1, mean: 1e9 };
  for (let k = 0; k + lines <= 256; k++) {
    let sum = 0, n = 0;
    for (let y = 2; y < lines; y += 7) {
      for (let x = 15; x < 320; x += 40) {
        const want = pixel(x, y + k);
        for (let c = 0; c < 3; c++) { sum += Math.abs(pic.rgba[(y * 320 + x) * 4 + c] - want[c]); n++; }
      }
    }
    if (sum / n < best.mean) best = { k, mean: sum / n };
  }
  return best;
}
for (const [code, name, lineS, opts, sigma] of [[60, 'Scottie 1', 0.42822, {}, 0.02], [56, 'Scottie 2', 0.277692, {}, 0.02],
  [44, 'Martin 1', 0.446446, {}, 0.02], [40, 'Martin 2', 0.226798, {}, 0.02],
  [56, 'Scottie 2', 0.277692, { off: -140, clock: 1.002 }, 0.05], [44, 'Martin 1', 0.446446, { off: 110, clock: 0.9985 }, 0.1]]) {
  const what = name + (opts.off ? ' off the dial' : '') + ' joined';
  const cut = 0.5 + 0.91 + 60.3 * lineS * (opts.clock || 1);   // sixty lines in, and not on a line's edge
  const audio = noisy(enc.encode(code, pixel, Object.assign({ lead: 0.5, tail: 20 }, opts)), sigma);
  const r = read(audio.subarray(Math.round(cut * RATE)));
  check(r.pic && r.pic.joined && r.pic.name === name, what + ': the mode is known from its lines (' + (r.pic && r.pic.name) + ')');
  if (!r.pic || r.pic.name !== name) continue;
  // Joined 60.3 lines in, four pulses make the mode, and the picture is drawn from the fourth: its line 64.
  check(r.pic.done && r.pic.lines >= 256 - 66 && r.pic.lines <= 256 - 63, what + ': drawn from four lines after the join to the picture\'s end, and not into the noise after it (' + r.pic.lines + ' lines)');
  const j = joinedAt(r.pic, Math.min(r.pic.lines, 180));
  check(j.mean < 25, what + ': the picture sent (mean ' + j.mean.toFixed(1) + ')');
  check(Math.abs(edge(r.pic, 20) - 40) <= 2 && Math.abs(edge(r.pic, r.pic.lines - 10) - 40) <= 2, what + ': edges in place (' + edge(r.pic, 20) + ', ' + edge(r.pic, r.pic.lines - 10) + ')');
}

// A joined picture's tuning: four pulses in noise say it roughly, and the pulses after bring it nearer.
{
  let first = 0, last = 0, n = 0;
  for (const sent of [-60, 0, 60, 90]) {
    const audio = noisy(enc.encode(44, pixel, { lead: 0.5, tail: 20, off: sent }), 0.2);
    const cut = Math.round((0.5 + 0.91 + 60.3 * 0.446446) * RATE);
    const d = S.newDecoder(RATE);
    let at0 = null;
    for (let i = cut; i < audio.length; i += 4096) {
      S.push(d, audio.subarray(i, Math.min(audio.length, i + 4096)), 0);
      if (at0 === null && d.pic && d.pic.joined) at0 = d.pic.off;
    }
    if (at0 === null || !d.pic) continue;
    first += Math.abs(at0 - sent); last += Math.abs(d.pic.off - sent); n++;
  }
  check(n === 4, 'joined in noise, four tunings: each joined (' + n + ')');
  check(n > 0 && last / n < 25 && last < 0.8 * first, 'joined in noise: how far off the dial is nearer by the end (' +
    (first / n).toFixed(0) + ' Hz out at the join, ' + (last / n).toFixed(0) + ' at the end)');
}

// Where that edge is through lines y0 up to y1 of a picture too rough for edge(): where the blue falls most,
// from the six pixels before to the six from there.
function step(pic, y0, y1) {
  const col = (x) => { let s = 0; for (let y = y0; y < y1; y++) s += pic.rgba[(y * 320 + x) * 4 + 2]; return s; };
  let best = -1, most = -Infinity;
  for (let x = 20; x < 60; x++) {
    let fall = 0;
    for (let k = 1; k <= 6; k++) fall += col(x - k) - col(x + k - 1);
    if (fall > most) { most = fall; best = x; }
  }
  return best;
}

// A weak one tuned in part way, 1 dB under the noise in 3 kHz: no four pulses running pass alone, and it is
// known by its lines laid over each other, drawn from where it was joined to its end and no further. One
// under the noise altogether is not shown: its lines would be snow.
for (const [code, name, lineS] of [[60, 'Scottie 1', 0.42822], [56, 'Scottie 2', 0.277692], [44, 'Martin 1', 0.446446], [40, 'Martin 2', 0.226798]]) {
  const clean = enc.encode(code, pixel, { lead: 0.5, tail: 20 }).subarray(Math.round((0.5 + 0.91 + 60.3 * lineS) * RATE));
  const r = read(noisy(clean, 0.35));
  check(r.pic && r.pic.joined && r.pic.name === name, name + ' weak, joined: the mode is known from its lines (' + (r.pic && r.pic.name) + ')');
  if (r.pic && r.pic.name === name) {
    check(r.pic.done && r.pic.lines >= 256 - 76 && r.pic.lines <= 256 - 60, name + ' weak, joined: drawn from the join, or a few lines after, to the picture\'s end and not past it (' + r.pic.lines + ' lines)');
    check(Math.abs(step(r.pic, 0, 60) - 40) <= 3 && Math.abs(step(r.pic, r.pic.lines - 60, r.pic.lines) - 40) <= 3, name + ' weak, joined: in place at its top and its end (' + step(r.pic, 0, 60) + ', ' + step(r.pic, r.pic.lines - 60, r.pic.lines) + ')');
  }
  check(!read(noisy(clean, 1)).pic, name + ' under the noise: not shown');
}

// What is not a picture: noise, a voice's tones coming and going, a steady 1,900 Hz carrier, a header whose
// parity is wrong, and one for a mode not read.
{
  const n = 180 * RATE, noise = new Float32Array(n), voice = new Float32Array(n), carrier = new Float32Array(n);
  for (let i = 0; i < n; i++) {
    const t = i / RATE, syl = Math.sin(2 * Math.PI * 3.1 * t);
    noise[i] = 0.3 * gauss();
    let v = 0;
    for (let k = 0; k < 12; k++) v += Math.sin(2 * Math.PI * (300 + 200 * k) * t + k) / (1 + 0.15 * k);
    voice[i] = 0.1 * v * (syl > -0.3 ? 0.35 + 0.5 * (syl + 0.3) : 0) + 0.02 * gauss();
    carrier[i] = 0.5 * Math.sin(2 * Math.PI * 1900 * t) + 0.02 * gauss();
  }
  check(!read(noise).pic, 'noise is no picture');
  // Morse at the pulses' frequency, and a teleprinter's two tones about it: marks and gaps, but not a line apart.
  const cw = new Float32Array(n), rtty = new Float32Array(n);
  let ph = 0, bit = 0;
  for (let i = 0; i < n; i++) {
    const t = i / RATE;
    cw[i] = ('1110101110100011101110101110000000'[Math.floor(t / 0.06) % 34] === '1' ? 0.5 * Math.sin(2 * Math.PI * 1200 * t) : 0) + 0.02 * gauss();
    if (i % 132 === 0) bit = rnd() < 0.5;   // 45.45 baud
    ph += 2 * Math.PI * (bit ? 1200 : 1370) / RATE;
    rtty[i] = 0.5 * Math.sin(ph) + 0.02 * gauss();
  }
  check(!read(cw).pic, 'Morse on 1,200 Hz is no picture');
  check(!read(rtty).pic, 'a teleprinter is no picture');
  check(!read(voice).pic, 'a voice is no picture');
  check(!read(carrier).pic, 'a carrier at the leader\'s frequency is no picture');
  const good = enc.encode(40, pixel, { lead: 0.5, tail: 1, lines: 4 });
  // The parity bit is the ninth 30 ms after the leaders: sent the other way.
  const bad = good.slice(), from = Math.round((0.5 + 0.61 + 0.03 * 8) * RATE), to = from + 0.03 * RATE;
  let turn = 0;
  for (let i = from; i < to; i++) { turn += 2 * Math.PI * 1100 / RATE; bad[i] = 0.5 * Math.sin(turn); }
  check(!!read(good).pic, 'that header, as sent, is read');
  check(!read(bad).pic, 'and with its parity wrong is not');
  enc.MODES[8] = { kind: 'm', scan: 73.216 };   // Robot 36's code: not read
  check(!read(enc.encode(8, pixel, { lead: 0.5, tail: 1, lines: 4 })).pic, 'a mode not read starts no picture');
}

if (failed) process.exit(1);
console.log('test_listen_sstv: all passed');
