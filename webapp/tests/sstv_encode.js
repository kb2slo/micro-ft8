// An SSTV sender for the tests (test_listen_sstv.js): a picture as the audio of one of the four modes
// listen_sstv.js reads, written from the same published timings and kept apart from the decoder so that one
// is a check on the other.
'use strict';

const WIDTH = 320, LINES = 256;
const MODES = {
  60: { kind: 's', scan: 138.240 }, 56: { kind: 's', scan: 88.064 },
  44: { kind: 'm', scan: 146.432 }, 40: { kind: 'm', scan: 73.216 },
};

// What is sent, in order: { hz, ms }, or a colour's scan { ms, y, c }.
function parts(code, lines) {
  const m = MODES[code], out = [];
  const tone = (hz, ms) => out.push({ hz, ms });
  tone(1900, 300); tone(1200, 10); tone(1900, 300); tone(1200, 30);
  let ones = 0;
  for (let i = 0; i < 7; i++) { const b = (code >> i) & 1; ones += b; tone(b ? 1100 : 1300, 30); }
  tone(ones & 1 ? 1100 : 1300, 30);
  tone(1200, 30);
  if (m.kind === 's') tone(1200, 9);
  for (let y = 0; y < lines; y++) {
    if (m.kind === 's') {
      tone(1500, 1.5); out.push({ ms: m.scan, y, c: 1 });
      tone(1500, 1.5); out.push({ ms: m.scan, y, c: 2 });
      tone(1200, 9); tone(1500, 1.5); out.push({ ms: m.scan, y, c: 0 });
    } else {
      tone(1200, 4.862); tone(1500, 0.572);
      for (const c of [1, 2, 0]) { out.push({ ms: m.scan, y, c }); tone(1500, 0.572); }
    }
  }
  return out;
}

// pixel(x, y) gives [r, g, b]. opts: rate (6000), off (Hz the sender is off the dial), clock (the sender's
// clock over ours: 1.001 sends a tenth of a percent slow), lines (256), lead and tail (seconds of silence).
function encode(code, pixel, opts) {
  opts = opts || {};
  const rate = opts.rate || 6000, off = opts.off || 0, clock = opts.clock || 1;
  const list = parts(code, opts.lines || LINES);
  let total = 0;
  for (const p of list) total += p.ms;
  const lead = Math.round((opts.lead || 0) * rate), tail = Math.round((opts.tail || 0) * rate);
  const n = Math.round(total / 1000 * clock * rate), out = new Float32Array(lead + n + tail);
  let k = 0, from = 0, phase = 0, row = null, rowY = -1;
  for (let i = 0; i < n; i++) {
    const t = i / rate / clock * 1000;
    while (k < list.length - 1 && t >= from + list[k].ms) from += list[k++].ms;
    const p = list[k];
    let hz = p.hz;
    if (hz === undefined) {
      if (p.y !== rowY) { rowY = p.y; row = []; for (let x = 0; x < WIDTH; x++) row.push(pixel(x, p.y)); }
      hz = 1500 + 800 * row[Math.min(WIDTH - 1, Math.floor((t - from) / p.ms * WIDTH))][p.c] / 255;
    }
    phase += 2 * Math.PI * (hz + off) / rate;
    out[lead + i] = 0.5 * Math.sin(phase);
  }
  return out;
}

module.exports = { WIDTH, LINES, MODES, encode };
