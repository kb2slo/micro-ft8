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
  var HOP_S = 0.002;             // the tone's size is looked at this often: a dot at 40 words a minute is 30 ms
  // The tone's size is the audio mixed down from the pitch and averaged, and how long the average is decides
  // how weak a signal is read: over a whole dot it holds the least noise a dot can be told through (the
  // filter matched to it), 6 dB less than over a third of one, and a mark's length still comes out true when
  // the key is taken as down over half the signal's size. The speed is not known beforehand, so the audio is
  // read through every one of these lengths at once, each a lane with its own marks, dot and text, and the
  // text given is the lane's whose length is nearest the dot it finds (choose()).
  var LANE_S = [0.02, 0.03, 0.045, 0.068, 0.1, 0.15];
  var LANE_DOT_LEAST = 0.7, LANE_DOT_MOST = 2.2;   // a lane reads dots of this many of its lengths
  var LANE_BEST = 1.0;           // and is the best of them for a dot of this many,
  var LANE_OFF_MOST = 0.15;      // a lane whose marks are further than this from dots and dashes is not given: marks run together fit a dot of their own, loosely
  var LANE_STAY = 0.03;          // another lane is gone to only when it is this much the better: each change can cost a letter
  var LANE_PULL = 0.15;          // which counts this much beside how well its marks fit (choose())
  var AHEAD = 3, BEHIND = 3;     // the signal's size is its greatest over this many lane lengths ahead of the
                                 // moment being read and behind it: it rides a fade, and a word's gap is spanned
  var SIDE_HZ = 250;             // the noise's size is read this far each side of the pitch, keyed or not,
  var FLOOR_S = 0.5;             // averaged over this, and the quieter side is taken: the other may hold a signal
  var KEY_DOWN = 0.45, KEY_UP = 0.35;   // of the way from the noise's size to the signal's: the key is down over the first and up under the second
  var OVER_BURST = 1.6;          // and down only this many times what is each side of the pitch at that moment
  var READ_OVER = 2.2;           // text is given only while the signal is over the noise by this many times
                                 // the noise's own spread through the lane (readOver()): 3.2 times the noise's
                                 // size through the shortest lane, 1.7 through the longest
  var LEVEL_S = 0.3, LEVEL_OVER = 1.15;
  var HIGH_FALL_S = 5, HIGH_SHARE = 0.25;
  var TONE_S = 0.016;            // the tone is summed as a wave over this, 60 Hz wide, so one a little off the
                                 // pitch, or sliding, is all there, and its sizes averaged over the lane's length
  var WARM_UP = 100;             // looks before anything is read: 0.2 s
  var MARKS_LATE = 8;            // a change of sender is seen from this many marks
  var MARKS_KEPT = 24;           // the dot's length is found from this many of the last marks
  var DOT_LEAST_S = 0.026, DOT_MOST_S = 0.3;   // 40 to 4 words a minute: what static leaves is shorter than a dot at 40
  var SWITCH_LOOKS = 250;        // another lane is gone to once it has been the better for this long: half a second
  var KEPT_LOOKS = 10000;        // a lane's text is kept this long for the lane that takes over: 20 s

  function newDecoder(rate) {
    var freqs = [], f;
    for (f = PITCH_LOW_HZ; f <= PITCH_HIGH_HZ; f += PITCH_STEP_HZ) freqs.push(f);
    var hop = Math.max(1, Math.round(HOP_S * rate)), tone = Math.max(1, Math.round(TONE_S * rate / hop));
    var lanes = LANE_S.map(function (seconds) {
      var w = Math.max(2, Math.round(seconds * rate / hop));
      return {
        w: w,                      // the average's length, in looks
        sum: new Float64Array(3),  // the sizes summed over it: each side's and, between them, the pitch's
        over: 1 + READ_OVER / Math.sqrt(Math.max(1, w / tone)),   // times the noise a signal is, to be read
        sides: [0, 0], floor: 0,   // the noise's size through this length
        delay: AHEAD * w,          // the moment read is this many looks back
        held: new Float64Array(2 * (AHEAD * w + 1)), heldPos: 0,   // the size and the burst, kept until read
        tops: new Float64Array(AHEAD + BEHIND), topPos: 0, topAt: 0, top: 0, peak: 0,   // the greatest in each length, and of them
        high: 0, level: 0, looks: 0, down: false, run: 0,
        heldFor: 0,      // looks since the key last moved
        marks: [],       // the last marks' lengths, in looks
        gaps: [],        // and the last gaps' between letters and words
        keyed: false,    // those marks are dots and dashes (fits()), of a length this lane reads
        dot: 0,          // a dot's length, in looks; 0 until two lengths of mark have been seen
        short: 0,        // and this sender's dots' own
        split: 0,        // a mark shorter than this is a dot: midway, as ratios go, between this sender's dots and dashes
        waiting: [],     // marks and gaps not yet read, while the dot's length is not known: [down, looks, when]
        cold: true,      // and they are not the rest of something this lane was reading
        letter: '',      // the marks of the letter being sent
        spaced: true,    // nothing has been read since the last space
        gapRead: 0,      // 0: in a letter; 1: the letter was given; 2: and the word's space
        inner: 0,        // the gap between the marks of a letter, in looks, averaged
        text: []         // what it has read: [when, text], `when` in looks of the audio itself
      };
    });
    var ring = lanes[lanes.length - 1].w + 1;
    var d = {
      rate: rate, freqs: freqs,
      near: freqs.map(function (hz) { return hz >= PITCH_NEAR_LOW_HZ && hz <= PITCH_NEAR_HIGH_HZ; }),
      // the pitch: a Goertzel filter a frequency, run over a block
      coeff: freqs.map(function (hz) { return 2 * Math.cos(2 * Math.PI * hz / rate); }),
      s1: new Float64Array(freqs.length), s2: new Float64Array(freqs.length), power: new Float64Array(freqs.length),
      block: Math.round(PITCH_BLOCK_S * rate), blockAt: 0, pitch: -1, nearAgo: 1e9, nearFor: 0,
      // the audio mixed down from the pitch and from each side of it, summed over each look and kept for the lanes
      hop: hop, hopAt: 0, phases: new Float64Array(3), steps: new Float64Array(3), acc: new Float64Array(6),
      tone: tone, wave: new Float64Array(6 * tone), wavePos: 0, waveSum: new Float64Array(6),   // the last TONE_S of it
      ring: new Float64Array(3 * ring), ringLen: ring, ringPos: 0,   // and its sizes, a look each
      lanes: lanes, now: 0,
      lane: -1,          // the lane whose text is given
      rival: -1, rivalFor: 0,
      given: -1,         // text up to this moment has been given
      spaced: true       // and the last of it was a space, or nothing
    };
    setPitch(d, nearest(freqs, 600));
    return d;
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
    var best = 0, split = 0, short = 0, least = Infinity, i, j;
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
        short = sumDot / dots;
      }
    }
    if (out) {
      out.split = best ? split : 0;
      out.short = best ? short : 0;   // this sender's own dots, which a hand may send lighter than a third of its dashes
      out.off = best ? least / marks.length : Infinity;   // how far the marks are from that dot's dots and dashes
    }
    return best;
  }

  // Whether the marks are sending: nearly all of them a dot or a dash of this dot's length, within FIT_NEAR
  // times, and a few of each. What noise and static leave over the threshold is any length, about half of
  // them fitting, and nearly all short.
  var FIT_NEAR = 1.3, FIT_LEAST = 0.8, FIT_MARKS = 6, FIT_EACH = 2;
  var FIT_DASHES = 0.2;   // of the marks: what noise leaves through a lane is about the lane's length, a dot's, and seldom three times it
  function fits(marks, dot) {
    var dots = 0, dashes = 0;
    if (!dot || marks.length < FIT_MARKS) return false;
    for (var i = 0; i < marks.length; i++) {
      var r = marks[i] / dot;
      if (r > 1 / FIT_NEAR && r < FIT_NEAR) dots++;
      else if (r > 3 / FIT_NEAR && r < 3 * FIT_NEAR) dashes++;
    }
    return dots >= FIT_EACH && dashes >= Math.max(FIT_EACH, FIT_DASHES * marks.length) && dots + dashes >= FIT_LEAST * marks.length;
  }

  // A mark or a gap of lane `d` that has ended at `when`, `looks` long; `hop` is a look in seconds. What it
  // adds to the lane's text goes into d.text.
  function ended(d, down, looks, when, hop) {
    if (down) {
      d.marks.push(looks);
      if (d.marks.length > MARKS_KEPT) d.marks.shift();
      // Another station answering is at another speed: when the last few marks alone give a dot's length a
      // quarter off the one in use, the older marks are another sender's and are let go.
      var late = d.marks.length > MARKS_LATE ? dotOf(d.marks.slice(-MARKS_LATE)) : 0;
      if (late && d.dot && (late > 1.25 * d.dot || late < d.dot / 1.25)) {
        d.marks = d.marks.slice(-MARKS_LATE);
        d.gaps = [];
        d.inner = 0;
      }
      var found = {}, dot = dotOf(d.marks, found);
      d.off = found.off;
      if (dot && dot * hop >= DOT_LEAST_S && dot * hop <= DOT_MOST_S) {
        d.dot = dot;
        d.split = found.split;
        d.short = found.short;
      }
      // Sending, and at a speed this lane's length reads: through one too long the marks run together, and
      // one too short hears more noise than it need.
      d.keyed = fits(d.marks, dot) && dot === d.dot && d.short >= LANE_DOT_LEAST * d.w && d.short <= LANE_DOT_MOST * d.w;
    }
    // Not yet known to be sending: kept, and read once it is.
    if (!d.dot || !d.keyed) {
      d.waiting.push([down, looks, when]);
      if (d.waiting.length > 2 * MARKS_KEPT) {
        d.waiting.shift();
        d.cold = true;   // too long unread to be the same sending
      }
      return;
    }
    if (d.waiting.length) {
      // Read from where the sending began: the earliest word's gap after which the marks are this dot's dots
      // and dashes, FIT_LEAST of them, so the first words are not lost while the dot is being found; and
      // failing one, the last word's gap that still has the marks that showed it after it. What is before
      // was not sending, or was a word already half gone.
      var w = d.waiting, from = -1, marksAfter = 0, good = 0, i;
      d.waiting = [];
      var near = function (looks) {
        var r = looks / d.dot;
        return (r > 1 / FIT_NEAR && r < FIT_NEAR) || (r > 3 / FIT_NEAR && r < 3 * FIT_NEAR);
      };
      for (i = w.length - 1; i >= 0; i--) {
        if (w[i][0]) {
          marksAfter++;
          if (near(w[i][1])) good++;
        } else if (w[i][1] >= 5 * d.dot && marksAfter >= FIT_MARKS - 1) {
          if (from < 0 || good >= FIT_LEAST * marksAfter) from = i;
        }
      }
      // A lane that was reading until these, and lost its hold for a few marks, reads them all.
      if (from < 0 || !d.cold) from = 0;
      for (i = from; i < w.length; i++) say(d, w[i][2], read(d, w[i][0], w[i][1]));
    }
    d.cold = false;
    say(d, when, read(d, down, looks));
  }

  function say(d, when, text) {
    if (text) d.text.push([when, text]);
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
    var least = 2.5 * unit2(d);
    if (d.gaps.length < GAPS_KEPT / 2) return least;
    var s = d.gaps.slice().sort(function (a, b) { return a - b; });
    return Math.max(least, WORD_OVER * s[s.length >> 2]);
  }

  // Two dots' length, which parts a gap inside a letter from one between letters: a dot's mark and the gap
  // after it together. Where the key is taken to move shortens the one as much as it lengthens the other, so
  // the pair is true when neither is; the gap is no more than 1.6 dots, so that a letter's is never taken in.
  function unit2(d) {
    return d.dot + Math.min(d.inner || d.dot, 1.6 * d.dot);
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
    if (looks < unit2(d)) d.inner = d.inner ? d.inner + (looks - d.inner) * 0.2 : looks;   // the gap inside a letter
    if (looks >= unit2(d) && d.gapRead < 1) out += letterOf(d);
    if (looks >= wordGap(d) && d.gapRead < 2) out += space(d);
    if (looks >= unit2(d) && looks < GAP_MOST * d.dot) {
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
    if (d.gapRead < 1 && looks >= unit2(d)) {
      out += letterOf(d);
      d.gapRead = 1;
    }
    if (d.gapRead < 2 && looks >= wordGap(d)) {
      out += space(d);
      d.gapRead = 2;
    }
    return out;
  }

  // One look of lane `d`: the tone's size `e` and what is each side of the pitch `burst`, at look `now`.
  function look(d, e, burst, now, hop) {
    // The greatest size in each of the lane's lengths, and the greatest of those: the signal's size about the
    // moment read, which is AHEAD lengths back.
    if (e > d.top) d.top = e;
    if (++d.topAt >= d.w) {
      d.tops[d.topPos] = d.top;
      d.topPos = (d.topPos + 1) % d.tops.length;
      d.top = 0;
      d.topAt = 0;
    }
    var peak = d.top, i;
    for (i = 0; i < d.tops.length; i++) if (d.tops[i] > peak) peak = d.tops[i];
    d.peak = peak;
    // The signal's size over the last seconds: what is left of it when it stops, a twentieth of it or less,
    // is not a signal of its own.
    d.high = Math.max(peak, d.high * (1 - hop / HIGH_FALL_S));
    var at = 2 * d.heldPos, was = d.held[at], wasBurst = d.held[at + 1];
    d.held[at] = e;
    d.held[at + 1] = burst;
    d.heldPos = (d.heldPos + 1) % (d.delay + 1);
    if (d.looks < WARM_UP + d.delay) {   // the first looks are of filters still filling, and the noise's size not yet known
      d.looks++;
      return;
    }
    var when = now - d.delay - (d.w >> 1);   // the lane's average is of the half length before, too: lanes agree on when
    // Down, it is over half the signal's size, well over the noise's, and at the pitch alone: a crash of
    // static is as loud each side of it at that moment.
    // The signal's size is its average while the key is down, once there is one, and no more than the
    // greatest about this moment: a mark's first milliseconds stand over the rest of it where the station's
    // levelling has opened up in the gap before, and half of that is over the rest of the mark.
    if (d.down) d.level = d.level ? d.level + (was - d.level) * Math.min(1, hop / LEVEL_S) : peak;
    var size = d.level ? Math.min(peak, LEVEL_OVER * d.level) : peak;
    var want = peak > d.over * d.floor && peak > HIGH_SHARE * d.high && was > d.floor + (d.down ? KEY_UP : KEY_DOWN) * (size - d.floor) && was > OVER_BURST * wasBurst;
    d.heldFor++;
    if (want !== d.down) {
      // A move is taken once it has lasted a sixth of the lane's length.
      if (++d.run >= Math.max(2, Math.round(d.w / 6))) {
        ended(d, d.down, d.heldFor - d.run, when - d.run, hop);   // it moved that many looks ago
        d.down = want;
        d.heldFor = d.run;
        d.run = 0;
      }
    } else {
      d.run = 0;
    }
    if (!d.down) say(d, when, silence(d, d.heldFor - d.run));
  }

  // The lane to give the text of: of those reading a signal, the one whose marks are nearest its dot's dots
  // and dashes (dotOf()'s `off`: through a lane too long the marks run together and fit badly), and then
  // whose length is nearest LANE_BEST of its dot; and the one already given unless another has been the
  // better for SWITCH_LOOKS.
  function choose(d) {
    var best = -1, bestOff = Infinity, k;
    for (k = 0; k < d.lanes.length; k++) {
      var l = d.lanes[k];
      if (!l.keyed || !l.dot || l.peak < l.over * l.floor || l.off > LANE_OFF_MOST) continue;
      var off = l.off + LANE_PULL * Math.abs(Math.log(l.short / (LANE_BEST * l.w)));
      if (off < bestOff) { bestOff = off; best = k; }
    }
    if (best < 0) return;   // none reading: the one given stays, for when it reads again
    var cur = d.lane >= 0 ? d.lanes[d.lane] : null;
    if (!cur || !cur.keyed) { take(d, best); return; }
    if (best === d.lane) { d.rival = -1; return; }
    // One that reads worse than the lane given did is not gone to because that lane's signal has stopped:
    // what a longer lane makes of the last of it is not text.
    if (bestOff >= cur.off + LANE_PULL * Math.abs(Math.log(cur.short / (LANE_BEST * cur.w))) - LANE_STAY) { d.rival = -1; return; }
    if (best !== d.rival) { d.rival = best; d.rivalFor = 0; }
    if (++d.rivalFor >= SWITCH_LOOKS) take(d, best);
  }

  function take(d, lane) {
    if (d.lane >= 0 && d.lane !== lane) d.given += d.lanes[lane].dot / 2;
    d.lane = lane;
    d.rival = -1;
  }

  // What the lane given has read since the last that was given, and a lane's dot past it: two lanes time the
  // same letter a few looks apart.
  function give(d) {
    var out = '', k;
    for (k = 0; k < d.lanes.length; k++) {
      var l = d.lanes[k];
      if (k === d.lane) {
        for (var i = 0; i < l.text.length; i++) {
          if (l.text[i][0] > d.given) out += l.text[i][1];   // (a space twice over, from two lanes, is one: below)
        }
        if (l.text.length) d.given = Math.max(d.given, l.text[l.text.length - 1][0]);
        l.text = [];
        if (d.spaced) out = out.replace(/^ +/, '');
        out = out.replace(/ {2,}/g, ' ');
        if (out) d.spaced = out[out.length - 1] === ' ';
      } else {
        while (l.text.length && l.text[0][0] < d.now - KEPT_LOOKS) l.text.shift();
      }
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
      // The audio mixed down from the pitch and from each side of it, summed over a look.
      for (var c = 0; c < 3; c++) {
        d.phases[c] += d.steps[c];
        if (d.phases[c] > Math.PI) d.phases[c] -= 2 * Math.PI;
        d.acc[2 * c] += x * Math.cos(d.phases[c]);
        d.acc[2 * c + 1] -= x * Math.sin(d.phases[c]);
      }
      if (++d.hopAt >= d.hop) {
        d.hopAt = 0;
        var hop = d.hop / d.rate, j, wave = 6 * d.wavePos, at = 3 * d.ringPos, per = 2 / (d.tone * d.hop);
        for (j = 0; j < 6; j++) {
          d.waveSum[j] += d.acc[j] - d.wave[wave + j];
          d.wave[wave + j] = d.acc[j];
          d.acc[j] = 0;
        }
        d.wavePos = (d.wavePos + 1) % d.tone;
        for (j = 0; j < 3; j++) d.ring[at + j] = per * Math.sqrt(d.waveSum[2 * j] * d.waveSum[2 * j] + d.waveSum[2 * j + 1] * d.waveSum[2 * j + 1]);
        for (k = 0; k < d.lanes.length; k++) {
          var l = d.lanes[k], span = Math.max(1, l.w - d.tone + 1), old = 3 * ((d.ringPos - span + d.ringLen) % d.ringLen);
          for (j = 0; j < 3; j++) l.sum[j] += d.ring[at + j] - d.ring[old + j];
          var lo = l.sum[0] / span, e = l.sum[1] / span, hi = l.sum[2] / span;
          // A plain average while the decoder warms up, so the noise's size is known when reading starts.
          var share = Math.max(hop / FLOOR_S, l.looks < WARM_UP ? 1 / (l.looks + 1) : 0);
          l.sides[0] += (lo - l.sides[0]) * share;
          l.sides[1] += (hi - l.sides[1]) * share;
          l.floor = Math.min(l.sides[0], l.sides[1]);
          look(l, e, Math.min(lo, hi), d.now, hop);
        }
        d.ringPos = (d.ringPos + 1) % d.ringLen;
        d.now++;
        choose(d);
        out += give(d);
      }
    }
    return out;
  }

  // What the decoder holds of the signal: its speed in words a minute (0 until it is known), its pitch, and
  // whether there is a signal to read.
  function state(d) {
    var l = d.lane >= 0 ? d.lanes[d.lane] : null;
    return {
      // The speed is from a dot and the gap after it together, two dots long however the key's edges are shaped.
      wpm: l && l.dot ? Math.round(1.2 / ((l.dot + (l.inner || l.dot)) / 2 * d.hop / d.rate)) : 0,
      pitch: d.freqs[d.pitch],
      signal: !!l && l.keyed && l.peak > l.over * l.floor
    };
  }

  return { CODE: CODE, UNKNOWN: UNKNOWN, newDecoder: newDecoder, push: push, state: state, dotOf: dotOf };
})();
