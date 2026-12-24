// Listen's CW decoder (docs/architecture/listen.md, The page): Morse read from the audio the station sends, in
// the page, since it costs the station nothing and is one listener's wish. listen.html feeds it the samples it
// plays and shows what it returns; webapp/tests/test_listen_cw.js runs this file under node.
//
// Written from how Morse is sent, not from another decoder: a tone keyed on and off, a dash three dots long,
// a dot's gap between the marks of a letter, three between letters and seven between words.
//
// Plain global, like listen_core.js: no module system.
var ListenCw = (function () {
  'use strict';

  var CODE = {
    '.-': 'A', '-...': 'B', '-.-.': 'C', '-..': 'D', '.': 'E', '..-.': 'F', '--.': 'G', '....': 'H', '..': 'I',
    '.---': 'J', '-.-': 'K', '.-..': 'L', '--': 'M', '-.': 'N', '---': 'O', '.--.': 'P', '--.-': 'Q', '.-.': 'R',
    '...': 'S', '-': 'T', '..-': 'U', '...-': 'V', '.--': 'W', '-..-': 'X', '-.--': 'Y', '--..': 'Z',
    '-----': '0', '.----': '1', '..---': '2', '...--': '3', '....-': '4', '.....': '5', '-....': '6',
    '--...': '7', '---..': '8', '----.': '9',
    '.-.-.-': '.', '--..--': ',', '..--..': '?', '-..-.': '/', '-...-': '=', '.-.-.': '+', '-....-': '-',
    '.--.-.': '@', '-.--.': '(', '-.--.-': ')', '.----.': '\'', '---...': ':', '.-..-.': '"',
    '...-.-': '<SK>', '.-...': '<AS>', '........': '<HH>'
  };
  var UNKNOWN = '\u25a1';   // a letter's worth of marks that is no letter

  // The tone is looked for across the audio the page plays, every PITCH_STEP_HZ: a listener hears a strong
  // signal well off the pitch through the skirts of the page's CW filter, and what is heard is to be read (a
  // tap 825 Hz from a station on 20 m, heard and not read, 2026-12-24). The top stops short of the audio's
  // edge so that the noise each side of a tone (SIDE_HZ) is still inside it. Between PITCH_NEAR_LOW_HZ and
  // PITCH_NEAR_HIGH_HZ is where a tuned signal is, about the pitch the page tunes CW to: a tone there that
  // stands PITCH_STAND times over the middle of all the frequencies is the one read, however strong another
  // is further off, since it is the one the filter passes.
  var PITCH_LOW_HZ = 300, PITCH_HIGH_HZ = 2200, PITCH_STEP_HZ = 25;
  var PITCH_NEAR_LOW_HZ = 350, PITCH_NEAR_HIGH_HZ = 900, PITCH_STAND = 4;
  var PITCH_APART_HZ = 100;
  var PITCH_HELD_BLOCKS = 25;
  var PITCH_HOLD_BLOCKS = 250;   // and for this long after it last did: ten seconds
  var PITCH_BLOCK_S = 0.04;      // each look at the pitch is of this much audio,
  var PITCH_SMOOTH = 0.05;       // averaged over a second or so,
  var PITCH_MOVE = 2;            // and the decoder moves to another pitch only when it holds this much more power
  var ENVELOPE_S = 0.008;        // the tone's size is averaged over this, about 60 Hz each side of the pitch, and
  var ENVELOPE_FIRST = 3;        // times as long before the speed is known: 50 wpm's dots still show, and a weak
                                 // signal is found 5 dB further down than through the narrowest
  var ENVELOPE_MOST = 4;         // over up to this many times as long once the speed is known: a third of a dot,
                                 // so slower sending is read through a narrower filter, 6 dB less noise at 12 wpm
  var HOP_S = 0.002;             // and looked at this often: a dot at 50 words a minute is 24 ms
  var PEAK_FALL_S = 1.5;           // the signal's size is its recent peak, falling this slowly, so it rides a fade
  var SIDE_HZ = 250;             // the noise's size is read this far each side of the pitch, where the envelope's
                                 // average hears nothing of the tone (twice its first null), keyed or not,
  var FLOOR_S = 0.5;             // averaged over this, and the quieter side is taken: the other may hold a signal
  var KEY_DOWN = 0.45, KEY_UP = 0.32;   // of the peak: the key is down over the first and up under the second
  var OVER_NOISE = 4;            // and it is down only this many times over the noise
  var OVER_BURST = 2;            // and this many times what is each side of the pitch at that moment
  var WARM_UP = 100;             // looks before anything is read: 0.2 s
  var LEVEL_S = 0.3, LEVEL_OVER = 1.15;   // the signal's size: its average over this long while down, and this much over
  var READ_OVER = 5;             // text is given only while the signal is this many times the noise
  var DEBOUNCE = 3;              // looks in a row before the key is taken to have moved: 6 ms
  var MARKS_LATE = 8;            // and a change of sender from this many
  var MARKS_KEPT = 24;           // the dot's length is found from this many of the last marks
  var DOT_LEAST_S = 0.03, DOT_MOST_S = 0.3;   // 40 to 4 words a minute: what static leaves is shorter than a dot at 40

  function newDecoder(rate) {
    var freqs = [], f;
    for (f = PITCH_LOW_HZ; f <= PITCH_HIGH_HZ; f += PITCH_STEP_HZ) freqs.push(f);
    var unit = Math.max(1, Math.round(ENVELOPE_S * rate)), cap = unit * ENVELOPE_MOST;
    var d = {
      rate: rate, freqs: freqs,
      near: freqs.map(function (hz) { return hz >= PITCH_NEAR_LOW_HZ && hz <= PITCH_NEAR_HIGH_HZ; }),
      // the pitch: a Goertzel filter a frequency, run over a block
      coeff: freqs.map(function (hz) { return 2 * Math.cos(2 * Math.PI * hz / rate); }),
      s1: new Float64Array(freqs.length), s2: new Float64Array(freqs.length), power: new Float64Array(freqs.length),
      block: Math.round(PITCH_BLOCK_S * rate), blockAt: 0, pitch: -1, nearAgo: 1e9, nearFor: 0,
      // the envelope: the audio mixed down from the pitch and averaged over `win` samples
      unit: unit, units: ENVELOPE_FIRST, win: unit * ENVELOPE_FIRST, cap: cap, line: new Float64Array(6 * cap), linePos: 0, sum: new Float64Array(6), phases: new Float64Array(3), steps: new Float64Array(3),
      sides: new Float64Array(2),
      hop: Math.max(1, Math.round(HOP_S * rate)), hopAt: 0,
      peak: 0, level: 0, floor: 0, burst: 0, looks: 0, down: false, run: 0,
      heldFor: 0,      // looks since the key last moved
      marks: [],       // the last marks' lengths, in looks
      gaps: [],        // and the last gaps' between letters and words
      keyed: false,    // those marks are dots and dashes (fits())
      dot: 0,          // a dot's length, in looks; 0 until two lengths of mark have been seen
      split: 0,        // a mark shorter than this is a dot: midway, as ratios go, between this sender's dots and dashes
      waiting: [],     // marks and gaps not yet read, while the dot's length is not known: [down, looks]
      letter: '',      // the marks of the letter being sent
      spaced: true,    // nothing has been read since the last space
      gapRead: 0       // 0: in a letter; 1: the letter was given; 2: and the word's space
    };
    setPitch(d, nearest(freqs, 600));
    return d;
  }

  // The envelope's average is over `units` of ENVELOPE_S from here on: its sums are made again from what is
  // held, and the noise's size, which was read through the old width, is carried to the new.
  function setWidth(d, units) {
    var win = units * d.unit, c, k;
    if (win === d.win) return;
    for (c = 0; c < 6; c++) d.sum[c] = 0;
    for (k = 1; k <= win; k++) {
      var at = ((d.linePos - k + d.cap) % d.cap) * 6;
      for (c = 0; c < 6; c++) d.sum[c] += d.line[at + c];
    }
    d.sides[0] *= Math.sqrt(d.win / win);
    d.sides[1] *= Math.sqrt(d.win / win);
    d.win = win;
  }

  function nearest(freqs, hz) {
    var best = 0;
    for (var i = 1; i < freqs.length; i++) if (Math.abs(freqs[i] - hz) < Math.abs(freqs[best] - hz)) best = i;
    return best;
  }

  function setPitch(d, at) {
    d.pitch = at;
    for (var c = 0; c < 3; c++) d.steps[c] = 2 * Math.PI * (d.freqs[at] + (c - 1) * SIDE_HZ) / d.rate;
  }

  // The dot's length from the marks kept: the length u for which the most of them are near u or near 3u, a
  // dash being three dots. Each mark's own length, and a third of it, is tried. A mark far from both counts
  // only so much against a length, so a few false marks out of noise do not move it. 0 unless both dots and
  // dashes are among them: marks all of one length say nothing of which they are. `out.split` is set to the
  // length that parts this sender's dots from their dashes: the mean of the two, as ratios go, so a hand
  // whose dashes are short of three dots, or long, is still parted in the middle.
  var DOT_FAR = Math.log(1.5);
  function dotOf(marks, out) {
    var best = 0, split = 0, least = Infinity, i, j;
    for (i = 0; i < 2 * marks.length; i++) {
      var u = i < marks.length ? marks[i] : marks[i - marks.length] / 3, cost = 0, dots = 0, dashes = 0, sumDot = 0, sumDash = 0;
      for (j = 0; j < marks.length; j++) {
        var asDot = Math.abs(Math.log(marks[j] / u)), asDash = Math.abs(Math.log(marks[j] / (3 * u)));
        if (asDot <= asDash) {
          cost += Math.min(asDot, DOT_FAR);
          if (asDot < DOT_FAR) { dots++; sumDot += marks[j]; }
        } else {
          cost += Math.min(asDash, DOT_FAR);
          if (asDash < DOT_FAR) { dashes++; sumDash += marks[j]; }
        }
      }
      if (dots && dashes && cost < least) {
        least = cost;
        best = (sumDot / dots + sumDash / dashes / 3) / 2;
        split = Math.sqrt((sumDot / dots) * (sumDash / dashes));
      }
    }
    if (out) out.split = best ? split : 0;
    return best;
  }

  // Whether the marks are sending: nearly all of them a dot or a dash of this dot's length, within FIT_NEAR
  // times, and a few of each. What noise and static leave over the threshold is any length, about half of
  // them fitting, and nearly all short.
  var FIT_NEAR = 1.3, FIT_LEAST = 0.8, FIT_MARKS = 6, FIT_EACH = 2;
  function fits(marks, dot) {
    var dots = 0, dashes = 0;
    if (!dot || marks.length < FIT_MARKS) return false;
    for (var i = 0; i < marks.length; i++) {
      var r = marks[i] / dot;
      if (r > 1 / FIT_NEAR && r < FIT_NEAR) dots++;
      else if (r > 3 / FIT_NEAR && r < 3 * FIT_NEAR) dashes++;
    }
    return dots >= FIT_EACH && dashes >= FIT_EACH && dots + dashes >= FIT_LEAST * marks.length;
  }

  // A mark or a gap that has ended, `looks` long. Returns what it adds to the text.
  function ended(d, down, looks) {
    if (down) {
      d.marks.push(looks);
      if (d.marks.length > MARKS_KEPT) d.marks.shift();
      // Another station answering is at another speed: when the last few marks alone give a dot's length a
      // quarter off the one in use, the older marks are another sender's and are let go.
      var hop = d.hop / d.rate, late = d.marks.length > MARKS_LATE ? dotOf(d.marks.slice(-MARKS_LATE)) : 0;
      if (late && d.dot && (late > 1.25 * d.dot || late < d.dot / 1.25)) {
        d.marks = d.marks.slice(-MARKS_LATE);
        d.gaps = [];
      }
      var found = {}, dot = dotOf(d.marks, found);
      d.keyed = fits(d.marks, dot);
      if (dot && dot * hop >= DOT_LEAST_S && dot * hop <= DOT_MOST_S) {
        d.dot = dot;
        d.split = found.split;
        d.units = Math.max(1, Math.min(ENVELOPE_MOST, Math.floor(dot * hop / (3 * ENVELOPE_S))));
      }
    }
    // Not yet known to be sending: kept, and read once it is.
    if (!d.dot || !d.keyed) {
      d.waiting.push([down, looks]);
      if (d.waiting.length > 2 * MARKS_KEPT) d.waiting.shift();
      return '';
    }
    var out = '';
    if (d.waiting.length) {
      // Read from where the sending began: the last word's gap that still has the marks that showed it
      // after it. What is before that was not sending, or was a word already half gone.
      var w = d.waiting, from = 0, marksAfter = 0, i;
      d.waiting = [];
      for (i = w.length - 1; i >= 0; i--) {
        if (w[i][0]) marksAfter++;
        else if (w[i][1] >= 5 * d.dot && marksAfter >= FIT_MARKS - 1) { from = i; break; }
      }
      for (i = from; i < w.length; i++) out += read(d, w[i][0], w[i][1]);
    }
    return out + read(d, down, looks);
  }

  function letterOf(d) {
    var c = d.letter ? CODE[d.letter] || UNKNOWN : '';
    d.letter = '';
    if (c) d.spaced = false;
    return c;
  }

  // A word's space, once after a letter.
  function space(d) {
    if (d.spaced) return '';
    d.spaced = true;
    return ' ';
  }

  // The gap that parts two words: five dots as Morse is timed, a letter's gap being three and a word's
  // seven. A hand that spaces its letters wide is read by its own spacing: of the gaps longer than a mark's,
  // the shorter are between letters (the lower quartile, since an exchange of short words is half word gaps),
  // and a word's is one well over those.
  var GAPS_KEPT = 16, GAP_MOST = 20, WORD_OVER = 1.7;
  function wordGap(d) {
    var least = 5 * d.dot;
    if (d.gaps.length < GAPS_KEPT / 2) return least;
    var s = d.gaps.slice().sort(function (a, b) { return a - b; });
    return Math.max(least, WORD_OVER * s[s.length >> 2]);
  }

  // One ended mark or gap, with the dot's length known.
  function read(d, down, looks) {
    if (down) {
      d.letter += looks < d.split ? '.' : '-';
      if (d.letter.length > 8) d.letter = d.letter.slice(-8);
      d.gapRead = 0;
      return '';
    }
    // A gap that ended: what silence() has not already given of it.
    var out = '';
    if (looks >= 2 * d.dot && d.gapRead < 1) out += letterOf(d);
    if (looks >= wordGap(d) && d.gapRead < 2) out += space(d);
    if (looks >= 2 * d.dot && looks < GAP_MOST * d.dot) {
      d.gaps.push(looks);
      if (d.gaps.length > GAPS_KEPT) d.gaps.shift();
    }
    d.gapRead = 0;
    return out;
  }

  // The key has been up for `looks`: a letter is given as soon as its gap is long enough, and a word's space
  // after it, without waiting for the next mark.
  function silence(d, looks) {
    if (!d.dot || !d.keyed || d.waiting.length) return '';
    var out = '';
    if (d.gapRead < 1 && looks >= 2 * d.dot) {
      out += letterOf(d);
      d.gapRead = 1;
    }
    if (d.gapRead < 2 && looks >= wordGap(d)) {
      out += space(d);
      d.gapRead = 2;
    }
    return out;
  }

  // One look at the envelope, `e`. Returns what it adds to the text.
  function look(d, e) {
    var hop = d.hop / d.rate;
    d.peak = e > d.peak ? e : d.peak * (1 - hop / PEAK_FALL_S);
    // Down, it is over a share of the signal's size and well over the noise's: with no signal the first is
    // nothing, and the second is what keeps noise from being read.
    // The signal's size is its average while the key is down, once there is one, and no more than its peak:
    // the peak alone rides the noise's own peaks up, and a weak tone then dips under its share of it.
    if (d.down) d.level += (e - d.level) * (hop / LEVEL_S);
    var size = d.level ? Math.min(d.peak, LEVEL_OVER * d.level) : d.peak;
    // And a tone is at the pitch alone: a crash of static is as loud each side of it at that moment.
    var want = e > (d.down ? KEY_UP : KEY_DOWN) * size && e > OVER_NOISE * d.floor && e > OVER_BURST * d.burst;
    if (d.looks < WARM_UP) {
      d.looks++;   // the first looks are of filters still filling, and the noise's size not yet known
      want = false;
    }
    var out = '';
    d.heldFor++;
    if (want !== d.down) {
      // A move is taken once it has lasted DEBOUNCE looks, or a quarter of a dot when that is longer: noise
      // on a weak tone breaks a mark for a few milliseconds, and each break would be read as a dot.
      if (++d.run >= Math.max(DEBOUNCE, Math.round(d.dot / 4))) {
        // It moved that many looks ago.
        out = ended(d, d.down, d.heldFor - d.run);
        d.down = want;
        d.heldFor = d.run;
        d.run = 0;
      }
    } else {
      d.run = 0;
    }
    // A signal too near the noise is not read at all: what comes out of one is mostly E and I, worse than
    // nothing.
    if (size < READ_OVER * d.floor) {
      d.letter = '';
      out = '';
    }
    if (!d.down) {
      // The envelope's width changes only once the key has been up for longer than the widest: then what the
      // new average holds is all silence, as the old one's was, and the change is not read as a mark.
      if (d.units * d.unit !== d.win && !d.run && d.heldFor * d.hop > d.cap) setWidth(d, d.units);
      out += silence(d, d.heldFor - d.run);
    }
    return out;
  }

  // More of the audio, as samples -1 to 1. Returns the text it adds: letters, a space between words.
  function push(d, samples) {
    var out = '', n = samples.length, k, nf = d.freqs.length;
    for (var i = 0; i < n; i++) {
      var x = samples[i];
      // The pitch: each frequency's power over a block, smoothed; the strongest is where the tone is.
      for (k = 0; k < nf; k++) {
        var s0 = x + d.coeff[k] * d.s1[k] - d.s2[k];
        d.s2[k] = d.s1[k];
        d.s1[k] = s0;
      }
      if (++d.blockAt >= d.block) {
        var best = 0;
        for (k = 0; k < nf; k++) {
          var p = d.s1[k] * d.s1[k] + d.s2[k] * d.s2[k] - d.coeff[k] * d.s1[k] * d.s2[k];
          d.power[k] += (p - d.power[k]) * PITCH_SMOOTH;
          d.s1[k] = d.s2[k] = 0;
          if (d.power[k] > d.power[best]) best = k;
        }
        d.blockAt = 0;
        // A tone stands out when it is PITCH_STAND times over the middle of all the frequencies and over
        // what is PITCH_APART_HZ each side of it: a tone is narrow, and neither a swell in the noise (the
        // audio's own edge stood 8 times over the middle on 20 m) nor what a strong tone spills is.
        var middle = Array.prototype.slice.call(d.power).sort(function (p1, p2) { return p1 - p2; })[nf >> 1];
        var apart = Math.round(PITCH_APART_HZ / PITCH_STEP_HZ), near = -1, nearStands = -1, far = -1;
        for (k = 0; k < nf; k++) {
          var beside = Math.max(k >= apart ? d.power[k - apart] : 0, k + apart < nf ? d.power[k + apart] : 0, middle);
          var clear = d.power[k] > PITCH_STAND * beside;
          if (d.near[k] && (near < 0 || d.power[k] > d.power[near])) near = k;
          if (d.near[k] && clear && (nearStands < 0 || d.power[k] > d.power[nearStands])) nearStands = k;
          if (clear && (far < 0 || d.power[k] > d.power[far])) far = k;
        }
        // One near the pitch is taken before a stronger one further off, and held through its pauses: a
        // station listening for an answer is not left for another's. With none standing anywhere, the
        // strongest near the pitch: noise is no reason to go further.
        var stands = nearStands >= 0;
        d.nearFor = stands ? d.nearFor + 1 : 0;
        d.nearAgo = d.nearFor >= PITCH_HELD_BLOCKS ? 0 : d.nearAgo + 1;   // held only once it has stood a second: noise stands for a moment
        best = stands ? nearStands : d.nearAgo < PITCH_HOLD_BLOCKS || far < 0 ? near : far;
        if (best !== d.pitch && (d.power[best] > PITCH_MOVE * d.power[d.pitch] || (stands && !d.near[d.pitch]))) setPitch(d, best);
      }
      // The envelope at the pitch, and each side of it: the audio mixed down from each and averaged.
      var at = d.linePos * 6, old = ((d.linePos - d.win + d.cap) % d.cap) * 6;
      for (var c = 0; c < 3; c++) {
        d.phases[c] += d.steps[c];
        if (d.phases[c] > Math.PI) d.phases[c] -= 2 * Math.PI;
        var mi = x * Math.cos(d.phases[c]), mq = -x * Math.sin(d.phases[c]);
        d.sum[2 * c] += mi - d.line[old + 2 * c];
        d.sum[2 * c + 1] += mq - d.line[old + 2 * c + 1];
        d.line[at + 2 * c] = mi;
        d.line[at + 2 * c + 1] = mq;
      }
      d.linePos = d.linePos + 1 === d.cap ? 0 : d.linePos + 1;
      if (++d.hopAt >= d.hop) {
        d.hopAt = 0;
        var size = function (c) { return 2 * Math.sqrt(d.sum[2 * c] * d.sum[2 * c] + d.sum[2 * c + 1] * d.sum[2 * c + 1]) / d.win; };
        // A plain average while the decoder warms up, so the noise's size is known when reading starts.
        var share = Math.max(d.hop / d.rate / FLOOR_S, d.looks < WARM_UP ? 1 / (d.looks + 1) : 0);
        d.sides[0] += (size(0) - d.sides[0]) * share;
        d.sides[1] += (size(2) - d.sides[1]) * share;
        d.floor = Math.min(d.sides[0], d.sides[1]);
        d.burst = Math.min(size(0), size(2));
        out += look(d, size(1));
      }
    }
    return out;
  }

  // What the decoder holds of the signal: its speed in words a minute (0 until it is known), its pitch, and
  // whether there is a signal to read.
  function state(d) {
    return {
      wpm: d.dot ? Math.round(1.2 / (d.dot * d.hop / d.rate)) : 0,
      pitch: d.freqs[d.pitch],
      signal: d.keyed && Math.min(d.peak, LEVEL_OVER * (d.level || d.peak)) > READ_OVER * d.floor
    };
  }

  return { CODE: CODE, UNKNOWN: UNKNOWN, newDecoder: newDecoder, push: push, state: state, dotOf: dotOf };
})();
