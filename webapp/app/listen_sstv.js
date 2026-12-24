// Listen's SSTV decoder (docs/architecture/listen.md, The page): slow-scan pictures read from the audio the
// station sends, in the page, like the CW decoder beside it. listen.html feeds it a sideband's samples and
// draws what it holds; webapp/tests/test_listen_sstv.js runs this file under node.
//
// Written from how the modes are sent, as their published timings give them, not from another decoder: one
// tone whose frequency is the brightness, 1,500 Hz black to 2,300 Hz white, with a 1,200 Hz pulse a line to
// keep time by, after a header that names the mode in eight bits of 1,100 and 1,300 Hz.
//
// Plain global, like listen_core.js: no module system.
var ListenSstv = (function () {
  'use strict';

  var WIDTH = 320, LINES = 256;
  var BLACK_HZ = 1500, WHITE_HZ = 2300, SYNC_HZ = 1200, LEADER_HZ = 1900, ONE_HZ = 1100, ZERO_HZ = 1300;

  // The modes read, by the header's code: nearly all of what is sent on HF. A colour's scan in ms; `sync` the
  // line's pulse; `line` the whole line; `first` from the header's end to the first line's pulse; and where
  // each colour's scan starts from its line's pulse (red, green, blue). A Scottie line's pulse is before its
  // red, after its green and blue; a Martin line starts with it.
  function scottie(name, scan) {
    return { name: name, scan: scan, sync: 9, line: 3 * scan + 13.5, first: 12 + 2 * scan,
             at: [10.5, -(2 * scan + 1.5), -scan] };
  }
  function martin(name, scan) {
    return { name: name, scan: scan, sync: 4.862, line: 4.862 + 4 * 0.572 + 3 * scan, first: 0,
             at: [5.434 + 2 * (scan + 0.572), 5.434, 5.434 + scan + 0.572] };
  }
  var MODES = { 60: scottie('Scottie 1', 138.240), 56: scottie('Scottie 2', 88.064),
                44: martin('Martin 1', 146.432), 40: martin('Martin 2', 73.216) };

  // The tone's frequency, a sample at a time: the audio turned down by MID_HZ, the middle of what a picture
  // uses, and kept to CUT_HZ each side of it, is a turning arrow whose turn from one sample to the next is the
  // frequency. A sender OFF_MOST_HZ off the dial is still inside that.
  var MID_HZ = 1700, CUT_HZ = 900, TAPS = 31;
  // The header: LEADER_S of 1,900 Hz (twice, with a break; the second is looked at), then a start bit, seven
  // bits of the code lowest first, a parity bit that makes the ones even, and a stop bit, BIT_S each. How far
  // the leader is from 1,900 Hz is how far off the dial the sender is (`off`), and everything after is read
  // against that. A header is looked for every HOP_S, each bit's whole length averaged, so the fit is best
  // where the bits' edges are: the best of the looks that fit within BEST_HOPS of the first is where it ended.
  var LEADER_S = 0.3, BIT_S = 0.03, HOP_S = 0.0025, BEST_HOPS = 6, LEADER_PARTS = 5;
  var OFF_MOST_HZ = 200, LEADER_SPREAD_HZ = 40, BIT_SLACK_HZ = 80;
  // A line's pulse is looked for SEARCH_MS each side of where the last lines put it, as the stretch of its
  // length with the lowest frequency, and counts when that is within SYNC_SLACK_HZ of 1,200 and its samples
  // within SYNC_SPREAD_HZ of it on average: noise alone averages to any frequency now and then, with its
  // samples all over the audio. The first found
  // sets the time; after it each moves the time PULL of the way and the line's length RATE_PULL, which
  // follows a sender's clock up to RATE_MOST off ours: a picture drawn to our clock alone slants. A line whose
  // pulse is not found is drawn where the lines before put it, so a fade costs its lines and not the
  // picture's shape; LOST_S' worth not found is the end of it, one found taking FOUND_WORTH misses off the
  // count, since noise passes for a pulse once in a few dozen lines. (At 5 dB over the noise in 3 kHz a pulse
  // averages within 40 Hz of 1,200 with its samples 160 from it; noise's lowest stretch is seldom under 1,370,
  // its samples 240 to 430 from it.)
  var SEARCH_MS = 4, SYNC_SLACK_HZ = 100, SYNC_SPREAD_HZ = 250, PULL = 0.5, RATE_PULL = 0.03, RATE_MOST = 0.005, LOST_S = 15, FOUND_WORTH = 4;
  // Samples the station says went missing are counted in, so the lines after them are still on time (a hole
  // of an eighth of a second is part of one line, not a shear); more than GAP_MOST_S, or an unknown number,
  // ends the picture.
  var GAP_MOST_S = 5;
  var HELD_S = 4, BLOCK_S = 0.5;   // frequencies kept, and how many are worked on at a time

  function lowpass(n, cut) {
    var h = new Float32Array(n), sum = 0, i, x;
    for (i = 0; i < n; i++) {
      x = i - (n - 1) / 2;
      h[i] = (x === 0 ? 2 * cut : Math.sin(2 * Math.PI * cut * x) / (Math.PI * x)) * (0.54 - 0.46 * Math.cos(2 * Math.PI * i / (n - 1)));
      sum += h[i];
    }
    for (i = 0; i < n; i++) h[i] /= sum;
    return h;
  }

  function newDecoder(rate) {
    return {
      rate: rate, taps: lowpass(TAPS, CUT_HZ / rate), hr: new Float32Array(TAPS), hi: new Float32Array(TAPS), hp: 0,
      turn: 0, zr: 0, zi: 0, pr: 0, pi: 0,
      f: new Float32Array(Math.round(HELD_S * rate)), base: 0, n: 0,   // f[i] is the frequency at sample base + i
      hop: Math.max(1, Math.round(HOP_S * rate)), bit: Math.round(BIT_S * rate), leader: Math.round(LEADER_S * rate),
      next: 0, found: null, pic: null
    };
  }

  // One sample in: its frequency onto the end of f.
  function hear(d, x) {
    var w = 2 * Math.PI * MID_HZ / d.rate, t = d.taps, n = t.length, k = d.hp, zr = 0, zi = 0, i, pr, pi;
    d.hr[k] = x * Math.cos(d.turn);
    d.hi[k] = -x * Math.sin(d.turn);
    d.turn += w;
    if (d.turn > Math.PI) d.turn -= 2 * Math.PI;
    for (i = 0; i < n; i++) {
      zr += t[i] * d.hr[k];
      zi += t[i] * d.hi[k];
      if (--k < 0) k = n - 1;
    }
    d.hp = (d.hp + 1) % n;
    // This sample's turn from the last, with the turn before it: two samples' worth steadies it in noise.
    pr = zr * d.zr + zi * d.zi;
    pi = zi * d.zr - zr * d.zi;
    d.f[d.n++] = MID_HZ + Math.atan2(pi + d.pi, pr + d.pr) * d.rate / (2 * Math.PI);
    d.zr = zr; d.zi = zi; d.pr = pr; d.pi = pi;
  }

  // The mean frequency of samples a up to b, counted from the stream's start.
  function mean(d, a, b) {
    var s = 0, i;
    for (i = a - d.base; i < b - d.base; i++) s += d.f[i];
    return s / (b - a);
  }
  // The frequency at a moment between samples.
  function at(d, x) {
    var i = Math.floor(x), k = i - d.base;
    if (k < 0) return d.f[0];
    if (k + 1 >= d.n) return d.f[d.n - 1];
    return d.f[k] + (d.f[k + 1] - d.f[k]) * (x - i);
  }

  // A header ending at sample e, or null: its code, how far off the dial it is, and how badly it fits.
  function header(d, e) {
    var bit = d.bit, start = e - 10 * bit, lead = start - d.leader, part = Math.floor(d.leader / LEADER_PARTS);
    var stop, off, m, i, err, code = 0, ones = 0, v, sum = 0, parts = [];
    if (lead < d.base) return null;
    stop = mean(d, e - bit, e);
    if (Math.abs(stop - SYNC_HZ) > OFF_MOST_HZ + BIT_SLACK_HZ) return null;
    for (i = 0; i < LEADER_PARTS; i++) { parts.push(mean(d, lead + i * part, lead + (i + 1) * part)); sum += parts[i]; }
    off = sum / LEADER_PARTS - LEADER_HZ;
    if (Math.abs(off) > OFF_MOST_HZ) return null;
    for (i = 0; i < LEADER_PARTS; i++) if (Math.abs(parts[i] - LEADER_HZ - off) > LEADER_SPREAD_HZ) return null;
    err = Math.abs(stop - SYNC_HZ - off);
    if (err > BIT_SLACK_HZ) return null;
    m = Math.abs(mean(d, start, start + bit) - SYNC_HZ - off);
    if (m > BIT_SLACK_HZ) return null;
    err += m;
    for (i = 0; i < 8; i++) {
      v = mean(d, start + (i + 1) * bit, start + (i + 2) * bit) - off;
      m = Math.min(Math.abs(v - ONE_HZ), Math.abs(v - ZERO_HZ));
      if (m > BIT_SLACK_HZ) return null;
      err += m;
      if (v < (ONE_HZ + ZERO_HZ) / 2) { ones++; if (i < 7) code |= 1 << i; }
    }
    if (ones & 1 || !MODES[code]) return null;
    return { end: e, code: code, off: off, err: err };
  }

  function begin(d, h) {
    var m = MODES[h.code], r = d.rate / 1000;
    d.pic = {
      code: h.code, name: m.name, width: WIDTH, height: LINES, rgba: new Uint8ClampedArray(WIDTH * LINES * 4),
      lines: 0, done: false, lost: false,
      m: m, off: h.off, s: h.end + m.first * r, T: m.line * r, locked: false, miss: 0
    };
  }

  // The picture's next line, once all of it has been heard. False while it has not.
  function line(d) {
    var p = d.pic, m = p.m, r = d.rate / 1000, W = Math.round(SEARCH_MS * r), n = Math.round(m.sync * r);
    var last = Math.max(m.at[0], m.at[1], m.at[2]) + m.scan, lo = Math.round(p.s) - W, x, sum, best = Infinity, where = lo;
    var S = p.s, px = m.scan * r / WIDTH, c, i, a, v, o = p.lines * WIDTH * 4, nominal = m.line * r;
    if (d.base + d.n < Math.ceil(p.s + Math.max(last * r, W + n)) + 2) return false;
    if (lo >= d.base) {
      sum = mean(d, lo, lo + n) * n;
      for (x = lo; x <= lo + 2 * W; x++) {
        if (sum < best) { best = sum; where = x; }
        sum += d.f[x + n - d.base] - d.f[x - d.base];
      }
    }
    best /= n;
    for (x = where, sum = 0; best < Infinity && x < where + n; x++) sum += Math.abs(d.f[x - d.base] - best);
    if (best < SYNC_HZ + p.off + SYNC_SLACK_HZ && sum / n < SYNC_SPREAD_HZ) {
      if (!p.locked) { S = where; p.locked = true; }
      else {
        S = p.s + PULL * (where - p.s);
        p.T = Math.max(nominal * (1 - RATE_MOST), Math.min(nominal * (1 + RATE_MOST), p.T + RATE_PULL * (where - p.s)));
      }
      p.miss = Math.max(0, p.miss - FOUND_WORTH);
    } else p.miss++;
    for (c = 0; c < 3; c++) {
      a = S + m.at[c] * r;
      for (i = 0; i < WIDTH; i++) {
        // A pixel is a little under two to three samples: the frequency a quarter and three quarters through it.
        v = (at(d, a + (i + 0.25) * px) + at(d, a + (i + 0.75) * px)) / 2;
        p.rgba[o + i * 4 + c] = (v - p.off - BLACK_HZ) * 255 / (WHITE_HZ - BLACK_HZ);
      }
    }
    for (i = 0; i < WIDTH; i++) p.rgba[o + i * 4 + 3] = 255;
    p.lines++;
    p.s = S + p.T;
    if (p.lines >= LINES) p.done = true;
    else if (p.miss * m.line > LOST_S * 1000) p.done = p.lost = true;
    return true;
  }

  // What the new samples bring: a header found, lines drawn. True when the picture changed.
  function work(d) {
    var changed = false, h, end = d.base + d.n;
    for (; d.next <= end; d.next += d.hop) {
      h = header(d, d.next);
      if (h && (!d.found || h.err < d.found.err)) { h.until = d.found ? d.found.until : d.next + BEST_HOPS * d.hop; d.found = h; }
      if (d.found && d.next >= d.found.until) { begin(d, d.found); d.found = null; changed = true; }
    }
    while (d.pic && !d.pic.done && line(d)) changed = true;
    return changed;
  }

  // Room for more: what neither a header still arriving nor the line being drawn needs is let go.
  function room(d, more) {
    var p = d.pic, keep = d.base + d.n - (d.leader + 12 * d.bit), drop;
    if (d.n + more <= d.f.length) return;
    if (p && !p.done) keep = Math.min(keep, Math.floor(p.s + Math.min(p.m.at[1], 0) * d.rate / 1000) - Math.round(SEARCH_MS * d.rate / 1000) - 2);
    drop = Math.max(0, Math.min(d.n, keep - d.base));
    d.f.copyWithin(0, drop, d.n);
    d.base += drop;
    d.n -= drop;
    if (d.n + more > d.f.length) { d.base += d.n; d.n = 0; }   // never, at the sizes above: but never write past the end
  }

  // The picture is over, whole or not: the frequency changed, or the audio stopped. True if there was one going.
  function end(d) {
    var going = !!d.pic && !d.pic.done;
    if (going) d.pic.done = d.pic.lost = true;
    d.found = null;
    return going;
  }

  // samples: audio at the decoder's rate. gap: how many went missing before them, or under 0 for unknown.
  // True when the picture changed: one begun, a line drawn, or its end.
  function push(d, samples, gap) {
    var changed = false, block = Math.round(BLOCK_S * d.rate), i = 0, k, n, fill;
    if (gap) {
      if (gap < 0 || gap > GAP_MOST_S * d.rate) {
        changed = end(d);
        d.base += d.n;
        d.n = 0;
        d.next = d.base;
      } else {
        fill = d.pic && !d.pic.done ? BLACK_HZ + d.pic.off : 0;   // black where nothing was heard
        while (gap > 0) {
          n = Math.min(gap, block);
          room(d, n);
          for (k = 0; k < n; k++) d.f[d.n++] = fill;
          gap -= n;
          changed = work(d) || changed;
        }
      }
    }
    while (i < samples.length) {
      n = Math.min(samples.length - i, block);
      room(d, n);
      for (k = 0; k < n; k++) hear(d, samples[i++]);
      changed = work(d) || changed;
    }
    return changed;
  }

  // The picture going or last finished, or null: { name, width, height, rgba, lines, done, lost }. Lines not yet
  // drawn are clear.
  function picture(d) { return d.pic; }

  return { MODES: MODES, WIDTH: WIDTH, LINES: LINES, newDecoder: newDecoder, push: push, end: end, picture: picture };
})();
