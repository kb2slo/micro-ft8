// What Listen's page does to the station's audio before it is played (docs/architecture/listen.md, The page):
// AM's treble brought back down, and noise reduction. Both are the page's because they are a listener's taste,
// cost the station nothing, and change with a reload; the station's audio is the same for every page.
// listen.html plays what this returns; webapp/tests/test_listen_clean.js runs this file under node.
//
// Plain global, like listen_core.js: no module system.
var ListenClean = (function () {
  'use strict';

  // ---- De-emphasis ----------------------------------------------------------------------------------------------
  //
  // A US AM station lifts its treble before it transmits, by NRSC-1's modified 75 us curve: rising from
  // 2,122 Hz (75 us) and levelling off from 8,700 Hz, 10 dB up at 10 kHz. A receiver is to take it back down
  // by the same curve (NRSC-1-C, Standard Deemphasis Curve). Played flat, a station is thin and its hiss is
  // loudest where the ear is keenest. The curve here is the receiver's: 1 at DC, a pole at 2,122 Hz and a zero
  // at 8,700 Hz.
  var DEEMPH_POLE_HZ = 2122, DEEMPH_ZERO_HZ = 8700;

  // What the analogue curve does at f, as a gain.
  function deemphasisCurve(f) {
    return Math.sqrt((1 + Math.pow(f / DEEMPH_ZERO_HZ, 2)) / (1 + Math.pow(f / DEEMPH_POLE_HZ, 2)));
  }

  // One pole and one zero at `rate`. The zero is above half of 12 kHz, where the bilinear transform cannot put
  // it, so the pair is fitted: the pole and zero whose gain is the curve's at DC, at the pole's own frequency
  // and at 0.36 of the rate (4.3 kHz at 12 kHz, the top of what is heard), found by a search that halves its step.
  function newDeemphasis(rate) {
    var f1 = DEEMPH_POLE_HZ, f2 = 0.36 * rate;
    function gainOf(a, b, f) {
      var w = 2 * Math.PI * f / rate, c = Math.cos(w);
      return (1 - a) / (1 - b) * Math.sqrt((1 - 2 * b * c + b * b) / (1 - 2 * a * c + a * a));
    }
    function miss(a, b) {
      var e1 = Math.log(gainOf(a, b, f1) / deemphasisCurve(f1)), e2 = Math.log(gainOf(a, b, f2) / deemphasisCurve(f2));
      return e1 * e1 + e2 * e2;
    }
    var a = Math.exp(-2 * Math.PI * f1 / rate), b = 0, step = 0.25, best = miss(a, b);
    while (step > 1e-7) {
      var moved = false, tries = [[step, 0], [-step, 0], [0, step], [0, -step]];
      for (var i = 0; i < 4; i++) {
        var na = a + tries[i][0], nb = b + tries[i][1];
        if (na <= 0 || na >= 0.999 || nb <= -0.999 || nb >= 0.999) continue;
        var m = miss(na, nb);
        if (m < best) { best = m; a = na; b = nb; moved = true; }
      }
      if (!moved) step /= 2;
    }
    return { a: a, b: b, g: (1 - a) / (1 - b), x1: 0, y1: 0 };
  }

  function deemphasis(d, x) {
    var y = d.g * (x - d.b * d.x1) + d.a * d.y1;
    d.x1 = x;
    d.y1 = y;
    return y;
  }

  // ---- Noise reduction ------------------------------------------------------------------------------------------
  //
  // The audio in short overlapping pieces, each to its spectrum, each bin turned down by how little of it is
  // signal, and back (a Wiener gain, its signal-to-noise estimate carried from piece to piece as Ephraim and
  // Malah's decision-directed rule does, which is what keeps the residue from chirping).
  //
  // The noise in a bin is the least its power has been over the last second and a half, its power smoothed over
  // a few pieces first (minimum statistics): speech and music leave every bin for a moment in that long, a
  // band's hiss does not, and a steady whistle is learnt as noise with it. Where this errs it errs low, on a
  // station whose noise comes up as it fades, and then the hiss is turned down less, never the programme more.
  var NR_SECONDS = 256 / 12000;   // a piece: 256 samples at 12 kHz, 128 at 6 kHz
  var NR_OVERLAP = 4;             // pieces a sample is in
  var NR_DEPTH_DB = 12;           // the most a bin is turned down: more and the residue is heard as an artefact
  var NR_CARRY = 0.97;            // how much of the signal-to-noise estimate is the last piece's
  var NR_SMOOTH_S = 0.05;         // the smoothing a minimum is taken of
  var NR_MIN_S = 1.6, NR_MIN_PARTS = 8;   // the minimum's window, kept as this many shorter ones' minima

  function fft(re, im, inverse) {
    var n = re.length, i, j = 0, k, len;
    for (i = 1; i < n; i++) {
      var bit = n >> 1;
      for (; j & bit; bit >>= 1) j ^= bit;
      j ^= bit;
      if (i < j) { var t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (len = 2; len <= n; len <<= 1) {
      var ang = 2 * Math.PI / len * (inverse ? 1 : -1), wr = Math.cos(ang), wi = Math.sin(ang);
      for (i = 0; i < n; i += len) {
        var cr = 1, ci = 0;
        for (k = 0; k < len / 2; k++) {
          var a = i + k, b = a + len / 2;
          var xr = re[b] * cr - im[b] * ci, xi = re[b] * ci + im[b] * cr;
          re[b] = re[a] - xr; im[b] = im[a] - xi;
          re[a] += xr; im[a] += xi;
          var ncr = cr * wr - ci * wi;
          ci = cr * wi + ci * wr;
          cr = ncr;
        }
      }
    }
    if (inverse) for (i = 0; i < n; i++) { re[i] /= n; im[i] /= n; }
  }

  // opts.depthDb: the most a bin is turned down (NR_DEPTH_DB).
  function newDenoiser(rate, opts) {
    opts = opts || {};
    var n = 1;
    while (n < NR_SECONDS * rate * 0.99) n <<= 1;
    var hop = n / NR_OVERLAP, bins = n / 2 + 1, i;
    var win = new Float32Array(n), sum = 0;
    for (i = 0; i < n; i++) win[i] = 0.5 - 0.5 * Math.cos(2 * Math.PI * i / n);
    for (i = 0; i < n; i += hop) sum += win[i] * win[i];   // what the windows, analysis times synthesis, add up to
    var s = {
      rate: rate, n: n, hop: hop, bins: bins, win: win, scale: 1 / sum,
      floor: Math.pow(10, -(opts.depthDb === undefined ? NR_DEPTH_DB : opts.depthDb) / 20),
      inq: new Float32Array(n), out: new Float32Array(n), at: 0,   // the last n samples in, and the sum being built
      re: new Float32Array(n), im: new Float32Array(n),
      smooth: new Float32Array(bins), frames: 0,
      mins: new Float32Array(bins * NR_MIN_PARTS), part: 0, inPart: 0,
      perPart: Math.max(1, Math.round(NR_MIN_S / NR_MIN_PARTS * rate / hop)),
      gain: new Float32Array(bins), post: new Float32Array(bins), noise: new Float32Array(bins)
    };
    for (i = 0; i < bins; i++) s.gain[i] = 1;
    for (i = 0; i < s.mins.length; i++) s.mins[i] = Infinity;
    return s;
  }

  // A minimum of smoothed noise is below the noise's mean by this: found by running white noise through and
  // dividing (the test does it again and fails if it has drifted).
  var NR_BIAS = 2.19;

  function frame(s) {
    var n = s.n, bins = s.bins, re = s.re, im = s.im, i, k, j;
    for (i = 0; i < n; i++) { re[i] = s.inq[(s.at + i) % n] * s.win[i]; im[i] = 0; }
    fft(re, im, false);
    var first = s.frames === 0, a = Math.min(1, s.hop / s.rate / NR_SMOOTH_S);
    if (s.inPart === s.perPart) {
      s.inPart = 0;
      s.part = (s.part + 1) % NR_MIN_PARTS;
      for (k = 0; k < bins; k++) s.mins[s.part * bins + k] = Infinity;
    }
    s.inPart++;
    for (k = 0; k < bins; k++) {
      var p = re[k] * re[k] + im[k] * im[k];
      var sm = s.smooth[k] = first ? p : s.smooth[k] + (p - s.smooth[k]) * a;
      if (sm < s.mins[s.part * bins + k]) s.mins[s.part * bins + k] = sm;
      var least = Infinity;
      for (j = 0; j < NR_MIN_PARTS; j++) if (s.mins[j * bins + k] < least) least = s.mins[j * bins + k];
      var noise = NR_BIAS * least + 1e-12;
      var gamma = p / noise;
      var before = first ? 0 : s.gain[k] * s.gain[k] * s.post[k];   // the last piece's signal, as a ratio
      var xi = NR_CARRY * before + (1 - NR_CARRY) * Math.max(gamma - 1, 0);
      var g = xi / (1 + xi);
      if (g < s.floor) g = s.floor;
      s.gain[k] = g;
      s.post[k] = gamma;
      s.noise[k] = noise;
      re[k] *= g; im[k] *= g;
      if (k > 0 && k < bins - 1) { re[n - k] *= g; im[n - k] *= g; }
    }
    fft(re, im, true);
    for (i = 0; i < n; i++) s.out[(s.at + i) % n] += re[i] * s.win[i] * s.scale;
    s.frames++;
  }

  // One sample in, one out: what went in n samples ago, cleaned.
  function denoise(s, x) {
    var y = s.out[s.at];
    s.out[s.at] = 0;
    s.inq[s.at] = x;
    s.at = (s.at + 1) % s.n;
    if (s.at % s.hop === 0) frame(s);
    return y;
  }

  // ---- Hum -----------------------------------------------------------------------------------------------------
  //
  // Some broadcast transmitters hum: a line at twice the mains frequency and its multiples, from a power
  // supply, 45 dB over the audio beside it on one tropical-band station and 29 dB on another (120, 240 and
  // 360 Hz; 4,840 and 5,935 kHz, an HL2, 2026-12-24). Locked to the carrier (listen_dsp.c) the audio is at
  // its true pitch, so the lines sit on multiples of 50 or 60 Hz exactly, and each can be found and taken
  // out by itself with a notch a few hertz wide, which costs the programme nothing an ear misses.
  //
  // Each HUM_BLOCK_S of audio, Hann-windowed, is measured at every multiple of 50 and of 60 Hz up to
  // HUM_TOP_HZ and HUM_SIDE_HZ each side of each. A line is hum once it has stood HUM_ON_DB over its sides on
  // average (the average moves HUM_SMOOTH of the way each block and no block counts for more than HUM_MOST_DB: a
  // strong line is found in two blocks, one just over the mark in four or five), and until it is under HUM_OFF_DB: a note of music lands on a
  // multiple for a moment, not for seconds on end, and a notch put in for one costs 5 Hz of bass until it
  // goes. Two seconds and not one: a line stands 3 dB further over programme beside it for each doubling.
  // What is measured is the audio as it came, before the notches, so a line that goes is let go.
  //
  // A multiple is only hum while the mains line or twice it is: a rectifier's hum always has one of the two,
  // and a steady tone alone on a multiple is programme (WWV's 500 Hz tone; a held note at 350 Hz on
  // 7,355 kHz, each taken for hum before this rule). The lines stop at HUM_TOP_HZ because no recording showed
  // one higher, and tones a station sends on purpose start above it. WWV's 100 Hz time code is taken for
  // 50 Hz hum and notched, which costs a listener nothing.
  var HUM_MAINS = [50, 60], HUM_TOP_HZ = 360, HUM_SIDE_HZ = 8, HUM_BLOCK_S = 2;
  var HUM_ON_DB = 12, HUM_OFF_DB = 6, HUM_SMOOTH = 0.4;
  var HUM_MOST_DB = 20;   // the most one block counts for, so that no line is hum on one block's word
  var HUM_WIDTH_HZ = 5;   // a notch's width at 3 dB down: the mains wanders a tenth of a hertz, its sixth multiple six times that

  function newHum(rate) {
    var lines = [], seen = {};
    HUM_MAINS.forEach(function (mains) {
      for (var hz = mains; hz <= HUM_TOP_HZ; hz += mains) {
        if (seen[hz]) continue;   // 300 Hz is a multiple of both
        seen[hz] = true;
        // The notch: a biquad with zeros on the line and poles just inside them.
        var w = 2 * Math.PI * hz / rate, alpha = Math.sin(w) / (2 * hz / HUM_WIDTH_HZ), a0 = 1 + alpha;
        lines.push({
          hz: hz, over: 0, on: false,
          // Goertzel filters on the line and each side of it: [coefficient, s1, s2] each
          probes: [hz, hz - HUM_SIDE_HZ, hz + HUM_SIDE_HZ].map(function (f) { return [2 * Math.cos(2 * Math.PI * f / rate), 0, 0]; }),
          b0: 1 / a0, b1: -2 * Math.cos(w) / a0, a1: -2 * Math.cos(w) / a0, a2: (1 - alpha) / a0,
          x1: 0, x2: 0, y1: 0, y2: 0
        });
      }
    });
    lines.forEach(function (l) {
      l.roots = lines.filter(function (r) { return HUM_MAINS.some(function (m) { return l.hz % m === 0 && (r.hz === m || r.hz === 2 * m); }); });
    });
    return { rate: rate, lines: lines, at: 0, block: Math.round(HUM_BLOCK_S * rate) };
  }

  // One sample through the hum notches, measuring as it goes.
  function hum(h, x) {
    var lines = h.lines, n = lines.length, i, k, y = x;
    var windowed = x * (0.5 - 0.5 * Math.cos(2 * Math.PI * h.at / h.block));
    for (i = 0; i < n; i++) {
      var line = lines[i];
      for (k = 0; k < 3; k++) {
        var g = line.probes[k], s0 = windowed + g[0] * g[1] - g[2];
        g[2] = g[1];
        g[1] = s0;
      }
      if (line.on) {
        var out = line.b0 * y + line.b1 * line.x1 + line.b0 * line.x2 - line.a1 * line.y1 - line.a2 * line.y2;
        line.x2 = line.x1;
        line.x1 = y;
        line.y2 = line.y1;
        line.y1 = out;
        y = out;
      }
    }
    if (++h.at >= h.block) {
      h.at = 0;
      for (i = 0; i < n; i++) {
        var l = lines[i], p = [0, 0, 0];
        for (k = 0; k < 3; k++) {
          var q = l.probes[k];
          p[k] = q[1] * q[1] + q[2] * q[2] - q[0] * q[1] * q[2];
          q[1] = q[2] = 0;
        }
        var sides = (p[1] + p[2]) / 2;
        var db = p[0] > 0 && sides > 0 ? 10 * Math.log10(p[0] / sides) : 0;
        l.over += (Math.min(db, HUM_MOST_DB) - l.over) * HUM_SMOOTH;
      }
      for (i = 0; i < n; i++) {
        l = lines[i];
        var rooted = l.roots.some(function (r) { return r.over >= (r.on ? HUM_OFF_DB : HUM_ON_DB); });
        if (!l.on && rooted && l.over >= HUM_ON_DB) {
          l.on = true;
          l.x1 = l.x2 = l.y1 = l.y2 = 0;
        } else if (l.on && !(rooted && l.over >= HUM_OFF_DB)) {
          l.on = false;
        }
      }
    }
    return y;
  }

  // The lines being taken out, Hz, lowest first.
  function humLines(h) {
    return h.lines.filter(function (l) { return l.on; }).map(function (l) { return l.hz; }).sort(function (a, b) { return a - b; });
  }

  // ---- The two together ----------------------------------------------------------------------------------------
  //
  // opts.am: these samples are an AM station's, so their treble comes down, and a transmitter's hum is taken
  // out where there is any. opts.nr: noise reduction, which also makes what comes out one piece (21 ms) later
  // than what went in. Hum goes first: it is not noise, and the noise's size is better found without it.
  function newCleaner(rate, opts) {
    opts = opts || {};
    return { rate: rate, am: !!opts.am, nr: !!opts.nr,
             hum: opts.am ? newHum(rate) : null, de: opts.am ? newDeemphasis(rate) : null, dn: opts.nr ? newDenoiser(rate) : null };
  }

  function clean(c, x) {
    if (c.hum) x = hum(c.hum, x);
    if (c.dn) x = denoise(c.dn, x);
    if (c.de) x = deemphasis(c.de, x);
    return x;
  }

  return {
    DEEMPH_POLE_HZ: DEEMPH_POLE_HZ, DEEMPH_ZERO_HZ: DEEMPH_ZERO_HZ, deemphasisCurve: deemphasisCurve,
    newDeemphasis: newDeemphasis, deemphasis: deemphasis,
    NR_DEPTH_DB: NR_DEPTH_DB, NR_BIAS: NR_BIAS, newDenoiser: newDenoiser, denoise: denoise, fft: fft,
    newHum: newHum, hum: hum, humLines: humLines,
    newCleaner: newCleaner, clean: clean
  };
})();
