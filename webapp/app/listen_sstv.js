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
  // samples all over the audio. (At 5 dB over the noise in 3 kHz a pulse averages within 40 Hz of 1,200 with
  // its samples 160 from it; noise's lowest stretch is seldom under 1,370, its samples 240 to 430 from it.)
  // The first found sets the time; after it each moves the time PULL of the way and the line's length
  // RATE_PULL, which follows a sender's clock up to RATE_MOST off ours: a picture drawn to our clock alone
  // slants. A line whose pulse is not found is drawn where the lines before put it, so a fade costs its lines
  // and not the picture's shape; LOST_S' worth not found is the end of it, a second found in a row taking
  // FOUND_WORTH misses off the count, since noise passes for one pulse now and then and seldom for two running.
  // What was drawn after the last two found in a row is then taken back: it was drawn from noise.
  var SEARCH_MS = 4, SYNC_SLACK_HZ = 80, SYNC_SPREAD_HZ = 200, PULL = 0.5, RATE_PULL = 0.03, RATE_MOST = 0.005, LOST_S = 15, FOUND_WORTH = 4;
  // A line whose pulse is not where it was looked for may have moved: samples lost that nobody counted (a
  // recording off the air, 2026-12-24: a picture's pulses gone from one line to the next with its tone still
  // there, the picture given up and then joined again as another), or a sender's own stumble. So the whole
  // line each side is then looked through for a pulse (`wide()`), by the joining's test against this picture's
  // own frequency, and one found a line after the last, within JOIN_TOL_MS, is where the lines now are.
  // And a picture is still being sent while its tone is there, pulses found or not: a tone's frequency moves
  // little from one sample to the next (under ALIVE_HZ for more than half of a picture's samples, 40 to 110 Hz
  // in the middle off the air) and noise's a great deal (170 to 220 Hz). Such a line counts as found for
  // LOST_S, and is kept when the picture is cut.
  var ALIVE_HZ = 130, OFF_PULL = 0.1;
  // A picture already going when it is tuned in has no header to name it, and is known by its lines: their
  // pulses come a line apart, and the four modes' lines are four lengths. A pulse is a stretch of its family's
  // length (JOIN) whose frequency is within OFF_MOST_HZ of 1,200, steady as a line's pulse is, and JOIN_DIP_HZ
  // under the JOIN_FLANK_MS each side of it beyond JOIN_GUARD_MS, since everything else in a picture is 300 Hz
  // or more above its pulses. JOIN_PULSES of them a mode's line apart within JOIN_TOL_MS (and what a clock
  // RATE_MOST off adds), each within JOIN_SAME_HZ of the last, are that mode: the picture is drawn from the
  // last of them, and how far they are from 1,200 Hz is how far off the dial the sender is. A stretch of black
  // in a picture sent low of the dial looks the same, a line apart as well, and is told by the true pulses
  // JOIN_UNDER_HZ or more below it: nothing in a picture is lower than its pulses.
  var JOIN = [{ ms: 4.862, codes: [44, 40] }, { ms: 9, codes: [60, 56] }];
  var JOIN_DIP_HZ = 200, JOIN_GUARD_MS = 1, JOIN_FLANK_MS = 3, JOIN_PULSES = 4, JOIN_TOL_MS = 1, JOIN_SAME_HZ = 50, JOIN_UNDER_HZ = 150, JOIN_UNDER_S = 0.5, JOIN_HELD_S = 2.2;
  // Samples the station says went missing are counted in, so the lines after them are still on time (a hole
  // of an eighth of a second is part of one line, not a shear); more than GAP_MOST_S, or an unknown number,
  // ends the picture.
  var GAP_MOST_S = 5;
  // A weak picture's pulses do not pass that test one at a time, let alone four running: at S6 in noise a
  // picture went on for 43 s unjoined. Laid over each other a line apart they add up: the last FOLD_S of
  // frequencies, cut into a mode's lines, the middle value taken down each column (noise is as often above
  // as below; every FOLD_STEP-th sample is enough), and the lowest stretch a pulse long looked at. It is the
  // picture's pulse if it is near 1,200 Hz (noise pulls a weak tone's reading toward the middle, so
  // FOLD_HIGH_HZ further up is allowed), FOLD_DIP_HZ under both its flanks, FOLD_MARGIN_HZ under everything
  // else in the line, and each half of the lines alone shows it within FOLD_TOL_MS of the same place. Looked
  // for every FOLD_EVERY_S with no picture going; the picture is drawn from the first of those lines. A
  // picture going whose line's pulse is not found alone is held the same way: every FOLD_LINES lines, the
  // lines before laid over each other, and the pulse within FOLD_NEAR_MS of where it should be says the
  // picture is still there, when the later half of them alone shows it too (but for the last few lines, which
  // may be past its end), and where.
  // A picture found only this way is not shown until SURE_ROWS lines have had their pulse found alone, the
  // second running or later: what is under the noise altogether draws snow, and is nobody's picture (off the
  // air, 2026-12-25, the weakest pictures that could be made out had 14 such lines or more, and snow 6 or
  // fewer). One joined by four pulses needs JOIN_SURE_ROWS: a keyed tone near 1,200 Hz gave the four once,
  // and none after.
  var FOLD_S = 3.3, FOLD_STEP = 2, FOLD_EVERY_S = 1, FOLD_HIGH_HZ = 150, FOLD_DIP_HZ = 150, FOLD_MARGIN_HZ = 80, FOLD_TOL_MS = 1;
  var FOLD_LINES = 4, FOLD_NEAR_MS = 2.5, SURE_ROWS = 8, JOIN_SURE_ROWS = 2;
  // A weak signal's picture is speckled: where noise outweighs the tone for a sample the frequency read is
  // anywhere, a dot of any colour, and a fade's worth of them is a streak. Both are taken out where they stand
  // out, and nothing else is touched, so a strong picture keeps its detail: a sample CLICK_HZ or more from the
  // middle one of it and its two neighbours is read as that middle one (`steady()`), and a pixel's colour
  // SPECK or more from the middle one of it and those above and below is drawn as that middle one (`mend()`).
  // (40 m, 2026-12-25 UTC, a Martin 2 picture at S6: flat colour came out flat and its callsign could be read.)
  var CLICK_HZ = 150, SPECK = 48;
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
      next: 0, found: null, pic: null,
      scan: 0, runs: [null, null], pulses: [[], []],   // joining: how far it has looked, and each family's pulses
      foldNext: 0, scan0: 0, shown: null                        // when the lines are next laid over each other; the last picture shown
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
  // Sample k's frequency, or the middle one of it and its neighbours' when it is far from that: a click.
  function steady(d, k) {
    var b = d.f[k], a, c, m;
    if (k < 1 || k + 1 >= d.n) return b;
    a = d.f[k - 1];
    c = d.f[k + 1];
    m = Math.max(Math.min(a, b), Math.min(Math.max(a, b), c));
    return Math.abs(b - m) >= CLICK_HZ ? m : b;
  }
  // The frequency at a moment between samples.
  function at(d, x) {
    var i = Math.floor(x), k = i - d.base, a;
    if (k < 0) return d.f[0];
    if (k + 1 >= d.n) return d.f[d.n - 1];
    a = steady(d, k);
    return a + (steady(d, k + 1) - a) * (x - i);
  }
  // Line y as it is shown: as it was read, but for a colour far from the middle one of it and the lines' above
  // and below, which is drawn as that. The first and last lines drawn are shown as read.
  function mend(p, y) {
    var w = WIDTH * 4, o = y * w, i, a, b, c, m;
    if (y < 0 || y >= p.lines) return;
    for (i = 0; i < w; i++) {
      b = p.read[o + i];
      if (i % 4 !== 3 && y > 0 && y + 1 < p.lines) {
        a = p.read[o - w + i];
        c = p.read[o + w + i];
        m = Math.max(Math.min(a, b), Math.min(Math.max(a, b), c));
        if (Math.abs(b - m) >= SPECK) b = m;
      }
      p.rgba[o + i] = b;
    }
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

  // A picture cut short: its sender gone, another begun over it, or the listener gone elsewhere. What was drawn
  // after the last two pulses found in a row was drawn from noise, and is taken back.
  function cut(p) {
    p.done = p.lost = true;
    p.rgba.fill(0, p.good * WIDTH * 4);
    p.read.fill(0, p.good * WIDTH * 4);
    p.lines = p.good;
    mend(p, p.lines - 1);   // the last line kept has nothing below it now
  }

  // h: a header ({ end, code, off }), or a picture joined at a line's pulse ({ at, code, off }).
  function begin(d, h) {
    var m = MODES[h.code], r = d.rate / 1000, joined = h.at !== undefined;
    if (d.pic && !d.pic.done) cut(d.pic);
    if (d.pic && d.pic.sure) d.shown = d.pic;
    d.pic = {
      code: h.code, name: m.name, width: WIDTH, height: LINES, rgba: new Uint8ClampedArray(WIDTH * LINES * 4),
      read: new Uint8ClampedArray(WIDTH * LINES * 4),   // the lines as read; rgba is them mended
      lines: 0, done: false, lost: false, joined: joined,
      m: m, off: h.off, s: joined ? h.at : h.end + m.first * r, T: m.line * r, locked: joined, miss: 0, good: 0, row: 0,
      maybe: -1, clean: 0, need: h.folded ? SURE_ROWS : joined ? JOIN_SURE_ROWS : 0, sure: !joined
    };
    d.runs = [null, null];
    d.pulses = [[], []];
  }

  // A pulse of family k found at sample x, its frequency hz: the mode it makes with the pulses before it, begun.
  function pulse(d, k, x, hz) {
    var list = d.pulses[k], r = d.rate / 1000, tol = JOIN_TOL_MS * r, c, T, n, i, want, sum, last, got;
    for (c = 0; c < d.pulses.length; c++) {
      while (d.pulses[c].length && d.pulses[c][0].x < x - JOIN_HELD_S * d.rate) d.pulses[c].shift();
      for (i = 0; i < d.pulses[c].length; i++) {
        if (d.pulses[c][i].x > x - JOIN_UNDER_S * d.rate && d.pulses[c][i].hz < hz - JOIN_UNDER_HZ) return false;
      }
    }
    for (c = 0; c < JOIN[k].codes.length; c++) {
      T = MODES[JOIN[k].codes[c]].line * r;
      sum = last = hz;
      for (n = 1; n < JOIN_PULSES; n++) {
        want = x - n * T;
        got = null;
        for (i = 0; i < list.length; i++) {
          if (Math.abs(list[i].x - want) <= tol + RATE_MOST * n * T && Math.abs(list[i].hz - last) < JOIN_SAME_HZ) got = list[i];
        }
        if (!got) break;
        sum += last = got.hz;
      }
      if (n === JOIN_PULSES) { begin(d, { at: x, code: JOIN[k].codes[c], off: sum / JOIN_PULSES - SYNC_HZ }); return true; }
    }
    list.push({ x: x, hz: hz });
    return false;
  }

  // `lines` lines of T samples from sample `from`, laid over each other: the lowest stretch a pulse long,
  // { phase (samples into the line), hz }, with `other` (the lowest elsewhere) when it passes for a pulse;
  // null when it does not, unless `loose`.
  function foldOne(d, code, from, lines, T, loose) {
    var r = d.rate / 1000 / FOLD_STEP, bins = Math.ceil(T / FOLD_STEP), n = Math.max(2, Math.round(MODES[code].sync * r));
    var guard = Math.max(1, Math.round(JOIN_GUARD_MS * r)), flank = Math.max(2, Math.round(JOIN_FLANK_MS * r));
    var acc = new Float32Array(bins), col = new Float32Array(lines), i, j, k, q, v, s, best = -1, low = Infinity, a, b, other = Infinity, dj;
    for (j = 0; j < bins; j++) {
      for (q = 0, k = 0; k < lines; k++) {
        i = Math.floor(from + k * T + j * FOLD_STEP) - d.base;
        if (i < 0 || i >= d.n) continue;
        v = d.f[i];
        for (s = q++; s > 0 && col[s - 1] > v; s--) col[s] = col[s - 1];   // kept in order: a dozen values
        col[s] = v;
      }
      acc[j] = !q ? MID_HZ : q % 2 ? col[(q - 1) / 2] : (col[q / 2 - 1] + col[q / 2]) / 2;
    }
    var box = new Float32Array(bins);
    for (s = 0, k = 0; k < n; k++) s += acc[k];
    for (j = 0; j < bins; j++) {
      box[j] = s / n;
      if (box[j] < low) { low = box[j]; best = j; }
      s += acc[(j + n) % bins] - acc[j];
    }
    if (loose) return { phase: best * FOLD_STEP, hz: low };
    if (low < SYNC_HZ - OFF_MOST_HZ || low > SYNC_HZ + OFF_MOST_HZ + FOLD_HIGH_HZ) return null;
    for (a = 0, b = 0, k = 0; k < flank; k++) { a += acc[(best - guard - 1 - k + 2 * bins) % bins]; b += acc[(best + n + guard + k) % bins]; }
    if (a / flank < low + FOLD_DIP_HZ || b / flank < low + FOLD_DIP_HZ) return null;
    for (j = 0; j < bins; j++) {
      dj = Math.abs(j - best);
      if (Math.min(dj, bins - dj) > n + guard && box[j] < other) other = box[j];
    }
    if (other < low + FOLD_MARGIN_HZ) return null;
    return { phase: best * FOLD_STEP, hz: low, other: other };
  }
  // How far phase a is from phase b in a line of T samples, the short way round.
  function apart(a, b, T) {
    var e = Math.abs(a - b) % T;
    return Math.min(e, T - e);
  }

  // With no picture going and no pulses found alone: the last FOLD_S looked through for a weak one's.
  function fold(d) {
    var end = d.base + d.n, span = Math.round(FOLD_S * d.rate), r = d.rate / 1000, tol = FOLD_TOL_MS * r + FOLD_STEP;
    var code, T, N, half, from, o, h, pick = null;
    if (d.n < span || end < d.foldNext || end - span < d.scan0) return false;
    d.foldNext = end + Math.round(FOLD_EVERY_S * d.rate);
    for (code in MODES) {
      T = MODES[code].line * r;
      N = Math.floor(span / T);
      half = N >> 1;
      from = end - Math.round(N * T);
      o = foldOne(d, code, from, N, T);
      if (!o) continue;
      h = foldOne(d, code, from, half, T);
      if (!h || apart(h.phase, o.phase, T) > tol) continue;
      h = foldOne(d, code, from + half * T, N - half, T);
      if (!h || apart(h.phase, o.phase, T) > tol) continue;
      if (!pick || o.other - o.hz > pick.depth) pick = { at: Math.round(from + o.phase + T), code: +code, off: o.hz - SYNC_HZ, depth: o.other - o.hz };
    }
    if (!pick) return false;
    begin(d, { at: pick.at, code: pick.code, off: Math.max(-OFF_MOST_HZ, Math.min(OFF_MOST_HZ, pick.off)), folded: true });
    return true;
  }

  // The picture going, its line's pulse not found alone where S says: how far from S the lines before show
  // it, { by (samples), back (the lines it does not speak for) }, or null if they do not show it there.
  function refold(d, p, S) {
    var r = d.rate / 1000, tail = Math.round((p.m.sync + JOIN_GUARD_MS + JOIN_FLANK_MS) * r);
    var N = Math.min(Math.floor(FOLD_S * d.rate / p.T), Math.floor((S + tail - d.base) / p.T)), from, o, e, half, h;
    if (N < 6) return null;
    from = S + tail - N * p.T;
    o = foldOne(d, p.code, from, N, p.T);
    if (!o) return null;
    e = (o.phase - (S - from)) % p.T;
    if (e > p.T / 2) e -= p.T; else if (e < -p.T / 2) e += p.T;
    if (Math.abs(e) > FOLD_NEAR_MS * r) return null;
    // The later half alone must show it too: lines past the picture's end are noise, and soon outnumber it there.
    half = N >> 1;
    h = foldOne(d, p.code, from + (N - half) * p.T, half, p.T);
    if (!h || apart(h.phase, o.phase, p.T) > FOLD_NEAR_MS * r) return null;
    return { by: e, back: Math.max(2, half >> 1) };
  }

  // With no picture going, the new samples looked through for the pulses of one already under way.
  function seek(d) {
    var r = d.rate / 1000, guard = Math.round(JOIN_GUARD_MS * r), flank = Math.round(JOIN_FLANK_MS * r), end = d.base + d.n;
    var k, n, x, m, i, dev, run;
    if (d.scan < d.base + guard + flank) d.scan = d.base + guard + flank;
    for (x = d.scan; x + Math.round(JOIN[1].ms * r) + guard + flank <= end; x++) {
      d.scan = x + 1;
      for (k = 0; k < JOIN.length; k++) {
        n = Math.round(JOIN[k].ms * r);
        run = d.runs[k];
        m = mean(d, x, x + n);
        if (Math.abs(m - SYNC_HZ) <= OFF_MOST_HZ && mean(d, x - guard - flank, x - guard) >= m + JOIN_DIP_HZ &&
            mean(d, x + n + guard, x + n + guard + flank) >= m + JOIN_DIP_HZ) {
          for (i = x - d.base, dev = 0; i < x - d.base + n; i++) dev += Math.abs(d.f[i] - m);
          if (dev / n < SYNC_SPREAD_HZ) {
            if (!run || m < run.hz) d.runs[k] = run = { x: x, hz: m, last: x };
            run.last = x;
            continue;
          }
        }
        if (run && x - run.last > n) {
          d.runs[k] = null;
          if (pulse(d, k, run.x, run.hz)) return true;
        }
      }
    }
    return false;
  }

  // A pulse of the picture's, looked for through half a line each side of where one was expected: where the
  // lowest that passes starts, or -1.
  function wide(d, p) {
    var r = d.rate / 1000, n = Math.round(p.m.sync * r), guard = Math.round(JOIN_GUARD_MS * r), flank = Math.round(JOIN_FLANK_MS * r);
    var half = Math.round(p.T / 2), lo = Math.max(Math.round(p.s) - half, d.base + guard + flank), hi = Math.min(Math.round(p.s) + half, d.base + d.n - n - guard - flank);
    var x, m, i, dev, best = Infinity, where = -1;
    for (x = lo; x < hi; x++) {
      m = mean(d, x, x + n);
      if (m >= best || Math.abs(m - SYNC_HZ - p.off) > SYNC_SLACK_HZ) continue;
      if (mean(d, x - guard - flank, x - guard) < m + JOIN_DIP_HZ || mean(d, x + n + guard, x + n + guard + flank) < m + JOIN_DIP_HZ) continue;
      for (i = x - d.base, dev = 0; i < x - d.base + n; i++) dev += Math.abs(d.f[i] - m);
      if (dev / n < SYNC_SPREAD_HZ) { best = m; where = x; }
    }
    return where;
  }
  // Whether a tone is there through the line starting at sample a: its frequency moving little, sample to sample.
  function alive(d, a, n) {
    var i = Math.max(1, Math.round(a) - d.base), end = Math.min(d.n, i + n), still = 0, all = end - i;
    for (; i < end; i++) if (Math.abs(d.f[i] - d.f[i - 1]) < ALIVE_HZ) still++;
    return all > 0 && still * 2 > all;
  }

  // The picture's next line, once all of it has been heard. False while it has not.
  function line(d) {
    var p = d.pic, m = p.m, r = d.rate / 1000, W = Math.round(SEARCH_MS * r), n = Math.round(m.sync * r);
    var last = Math.max(m.at[0], m.at[1], m.at[2]) + m.scan, lo = Math.round(p.s) - W, x, sum, best = Infinity, where = lo;
    var S = p.s, px = m.scan * r / WIDTH, c, i, a, v, o = p.lines * WIDTH * 4, nominal = m.line * r;
    var far, there;
    if (d.base + d.n < Math.ceil(p.s + Math.max(last * r, nominal * 0.55 + 2 * n)) + 2) return false;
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
      p.row++;
      p.maybe = -1;
      // A picture joined has only four pulses' word for how far off the dial it is, and their edges, which
      // are not all pulse, read high. Each pulse found after moves it OFF_PULL of the way to what the pulse's
      // middle half says; a header's leader is sixty times as long, and is left as it was.
      if (p.joined && p.row >= 2) p.off += OFF_PULL * (mean(d, where + (n >> 2), where + n - (n >> 2)) - SYNC_HZ - p.off);
    } else {
      p.row = 0;
      far = wide(d, p);
      if (far >= 0 && p.maybe >= 0 && Math.abs(far - p.maybe - p.T) <= JOIN_TOL_MS * r) { S = far; p.row = 2; far = -1; }
      p.maybe = far;
    }
    // Two pulses in a row count, since noise passes for one now and then, more often the higher the sender is
    // of the dial; and so does a tone through the line.
    there = alive(d, S, Math.round(nominal * 0.9));
    if (p.row >= 2 && ++p.clean >= p.need) p.sure = true;
    if (p.row >= 2 || there) { p.good = p.lines + 1; p.miss = Math.max(0, p.miss - (p.row >= 2 ? FOUND_WORTH : 1)); }
    else {
      p.miss++;
      if (p.lines % FOLD_LINES === 0 && (far = refold(d, p, S)) !== null) {
        p.good = Math.max(p.good, p.lines + 1 - far.back);
        p.miss = Math.max(0, p.miss - 2 * FOLD_LINES);
        S += PULL * far.by;
      }
    }
    for (c = 0; c < 3; c++) {
      a = S + m.at[c] * r;
      for (i = 0; i < WIDTH; i++) {
        // A pixel is a little under two to three samples: the frequency a quarter and three quarters through it.
        v = (at(d, a + (i + 0.25) * px) + at(d, a + (i + 0.75) * px)) / 2;
        p.read[o + i * 4 + c] = (v - p.off - BLACK_HZ) * 255 / (WHITE_HZ - BLACK_HZ);
      }
    }
    for (i = 0; i < WIDTH; i++) p.read[o + i * 4 + 3] = 255;
    p.lines++;
    mend(p, p.lines - 1);
    mend(p, p.lines - 2);   // the line above now has one below it
    p.s = S + p.T;
    // Lost; or one joined part way that ran on past its sender's end to the full height, and is whole only if
    // its last lines were found.
    if (p.lines >= LINES) {
      p.done = true;
      if (p.joined && p.good < p.lines) cut(p);
    } else if (p.miss * m.line > LOST_S * 1000) cut(p);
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
    if (d.pic && !d.pic.done) {
      while (!d.pic.done && line(d)) changed = true;
      d.scan = d.scan0 = d.base + d.n;   // what was heard of a picture is not looked through for another
    } else if (seek(d) || fold(d)) {
      changed = true;
      while (!d.pic.done && line(d)) { /* the lines already heard */ }
    }
    return changed && d.pic.sure;   // one not yet shown changes nothing anyone sees
  }

  // Room for more: what neither a header still arriving nor the line being drawn needs is let go.
  function room(d, more) {
    var p = d.pic, keep = d.base + d.n - (d.leader + 12 * d.bit), drop;
    if (d.n + more <= d.f.length) return;
    keep = Math.min(keep, d.base + d.n - Math.round((FOLD_S + 0.1) * d.rate));   // what is laid over itself
    if (p && !p.done) keep = Math.min(keep, Math.floor(p.s - p.T) - 2);   // a line back: a Scottie line's first colours, and wide()
    drop = Math.max(0, Math.min(d.n, keep - d.base));
    d.f.copyWithin(0, drop, d.n);
    d.base += drop;
    d.n -= drop;
    if (d.n + more > d.f.length) { d.base += d.n; d.n = 0; }   // never, at the sizes above: but never write past the end
  }

  // The picture is over, whole or not: the frequency changed, or the audio stopped. True if there was one going.
  function end(d) {
    var going = !!d.pic && !d.pic.done;
    if (going) cut(d.pic);
    d.found = null;
    return going && d.pic.sure;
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

  // The picture going or last finished, or null: { name, width, height, rgba, lines, done, lost, joined }.
  // One found by its lines laid over each other is not that until it is sure, and push() says nothing of it.
  // Lines not yet drawn are clear; `joined` is one begun part way, its first line the first heard.
  function picture(d) { return d.pic && d.pic.sure ? d.pic : d.shown; }

  return { MODES: MODES, WIDTH: WIDTH, LINES: LINES, newDecoder: newDecoder, push: push, end: end, picture: picture };
})();
