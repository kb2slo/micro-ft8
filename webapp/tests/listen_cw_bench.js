// Listen's CW decoder, measured (docs/architecture/listen.md, The CW decoder): the share of a text that comes
// out right, by speed and by how far the tone, key down, is over the noise in 50 Hz. Not a test: nothing
// fails. The figures in listen.md are this file's.
//   node webapp/tests/listen_cw_bench.js [decoder.js] [fade seconds] [jitter]
// fade: the signal's size swings between 0.2 and 1 of itself with that period. jitter: every mark and gap is
// off by up to that share of its length. SNRS and WPMS (comma lists) and RUNS choose what is run.
const fs = require('fs'), vm = require('vm');
const ctx = {}; vm.createContext(ctx); vm.runInContext(fs.readFileSync(process.argv[2] || require('path').join(__dirname, '..', 'app', 'listen_cw.js'), 'utf8'), ctx); const C = vm.runInContext('ListenCw', ctx);
const RATE = 6000, KEYS = {}; for (const k in C.CODE) if (C.CODE[k].length === 1) KEYS[C.CODE[k]] = k;
let seed = 1; const rnd = () => (seed = (seed * 1664525 + 1013904223) >>> 0) / 4294967296;
const gauss = () => Math.sqrt(-2 * Math.log(rnd() + 1e-12)) * Math.cos(2 * Math.PI * rnd());
const TEXT = 'CQ CQ DE KB2SLO KB2SLO K W1AW DE KB2SLO UR RST 579 579 NAME BOB QTH NEWINGTON CT HW CPY BK TNX FER CALL 73 ES MERRY XMAS';
function keyed(text, wpm, amp, jitter) {
  const dot = 1.2 / wpm * RATE, out = [], edge = 0.004 * RATE; let phase = 0;
  const off = (len) => Math.round(len * (1 + jitter * (rnd() * 2 - 1)));
  const tone = (len) => { len = off(len); for (let i = 0; i < len; i++) { phase += 2 * Math.PI * 600 / RATE; out.push(amp * Math.min(1, i / edge, (len - i) / edge) * Math.sin(phase)); } };
  const gap = (len) => { len = off(len); for (let i = 0; i < len; i++) out.push(0); };
  gap(RATE);
  for (const word of text.split(' ')) { for (const l of word) { const m = KEYS[l]; for (let i = 0; i < m.length; i++) { tone(m[i] === '.' ? dot : 3 * dot); if (i < m.length - 1) gap(dot); } gap(3 * dot); } gap(4 * dot); }
  gap(RATE); return Float32Array.from(out);
}
// Edit distance, for the share of the text that came through.
function dist(a, b) { const d = []; for (let i = 0; i <= a.length; i++) d[i] = [i]; for (let j = 1; j <= b.length; j++) d[0][j] = j;
  for (let i = 1; i <= a.length; i++) for (let j = 1; j <= b.length; j++) d[i][j] = Math.min(d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] === b[j - 1] ? 0 : 1)); return d[a.length][b.length]; }
const fade = +process.argv[3] || 0, jitter = +process.argv[4] || 0;
const SNRS = (process.env.SNRS || "30,20,16,13,10,7").split(",").map(Number);   // dB of the tone, key down, over the noise in 50 Hz
console.log('wpm  ' + SNRS.map((s) => String(s).padStart(5)).join('') + '   dB over noise in 50 Hz; share of text right, %');
for (const wpm of (process.env.WPMS || "13,20,28,35").split(",").map(Number)) {
  let row = String(wpm).padStart(3) + '  ';
  for (const snr of SNRS) {
    let got = 0, runs = +process.env.RUNS || 2;
    for (let r = 0; r < runs; r++) {
      seed = 1000 * wpm + 10 * snr + r;
      const amp = 0.2, x = keyed(TEXT, wpm, amp, jitter);
      // noise rms over the 3 kHz for that much in 50 Hz
      const rms = Math.sqrt(amp * amp / 2 / Math.pow(10, snr / 10) * (RATE / 2) / 50);
      for (let i = 0; i < x.length; i++) { if (fade) x[i] *= 0.6 + 0.4 * Math.sin(2 * Math.PI * i / RATE / fade); x[i] += rms * gauss(); }
      const d = C.newDecoder(RATE); let text = '';
      for (let i = 0; i < x.length; i += 252) text += C.push(d, x.subarray(i, i + 252));
      text = text.trim(); got += Math.max(0, 1 - dist(text, TEXT) / TEXT.length);
    }
    row += String(Math.round(100 * got / runs)).padStart(5);
  }
  console.log(row);
}
