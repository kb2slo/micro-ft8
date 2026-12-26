#!/usr/bin/env node
// The replies a soak kept (soak.js), through listen_core's reader and the slow-scan decoder as the page
// feeds it: the pictures a build would have drawn from the same audio, and the gaps in it.
//
//   node tools/listen_sstv_soak/replay.js <dwell.jsonl> <out prefix> [<listen_sstv.js of another build>]
//   WAV=<file>   also keep the audio, gaps as silence
'use strict';
const fs = require('fs'), vm = require('vm'), zlib = require('zlib'), path = require('path'), APP = path.join(__dirname, '..', '..', 'webapp', 'app') + path.sep;
const ctx = { console }; vm.createContext(ctx);
for (const f of ['bands.js', 'helpers.js', 'listen_clean.js', 'listen_cw.js']) { try { vm.runInContext(fs.readFileSync(APP + f, 'utf8'), ctx); } catch (e) {} }
vm.runInContext(fs.readFileSync(APP + 'listen_core.js', 'utf8'), ctx);
vm.runInContext(fs.readFileSync(process.argv[4] || APP + 'listen_sstv.js', 'utf8'), ctx);
const L = vm.runInContext('ListenCore', ctx), S = vm.runInContext('ListenSstv', ctx);
function crc(buf){let c,t=crc.t||(crc.t=Array.from({length:256},(_,n)=>{c=n;for(let k=0;k<8;k++)c=c&1?0xEDB88320^(c>>>1):c>>>1;return c>>>0}));c=0xFFFFFFFF;for(const b of buf)c=t[(c^b)&255]^(c>>>8);return (c^0xFFFFFFFF)>>>0}
function png(p,file){const w=p.width,raw=Buffer.alloc((w*4+1)*p.height);for(let y=0;y<p.height;y++){for(let i=0;i<w*4;i++)raw[y*(w*4+1)+1+i]=i%4===3?255:p.rgba[y*w*4+i];}
 const ch=(t,d)=>{const b=Buffer.concat([Buffer.from(t),d]);const o=Buffer.alloc(8+d.length+4);o.writeUInt32BE(d.length,0);b.copy(o,4);o.writeUInt32BE(crc(b),8+d.length);return o};
 const ih=Buffer.alloc(13);ih.writeUInt32BE(w,0);ih.writeUInt32BE(p.height,4);ih[8]=8;ih[9]=6;
 fs.writeFileSync(file,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),ch('IHDR',ih),ch('IDAT',zlib.deflateSync(raw)),ch('IEND',Buffer.alloc(0))]));}
const lines = fs.readFileSync(process.argv[2], 'utf8').split('\n').filter(Boolean);
const r = L.newReader(), d = S.newDecoder(L.AUDIO_RATE);
let last = null, k = 0, samples = 0, gaps = 0, gapSamples = 0, neg = 0, t0 = 0, wav = [];
const done = (p) => { if (!p || p.lines < 8) return; const f = process.argv[3] + '-' + k++ + '.png'; png(p, f); console.log('  picture', p.name, p.lines + ' lines', 'off', p.off.toFixed(0), p.joined ? 'joined' : 'header', p.lost ? 'lost' : 'whole', '->', f); };
for (const l of lines) {
  const o = JSON.parse(l), got = L.readReply(r, new Uint8Array(Buffer.from(o.b, 'base64')));
  if (!t0) t0 = o.t;
  for (const a of got.audio) {
    if (a.rate !== L.AUDIO_RATE) continue;
    if (a.gap) { gaps++; if (a.gap > 0) gapSamples += a.gap; else neg++; }
    const x = new Float32Array(a.ulaw.length);
    for (let i = 0; i < x.length; i++) x[i] = L.ULAW[a.ulaw[i]];
    samples += x.length;
    if (process.env.WAV) wav.push({ gap: a.gap, x });
    S.push(d, x, a.gap);
    const p = S.picture(d);
    if (p !== last) { done(last); last = p; console.log(((o.t - t0) / 1000).toFixed(0) + ' s:', p.joined ? 'joined' : 'header', p.name, 'off', p.off.toFixed(0)); }
  }
}
done(last);
console.log('replies', lines.length, 'audio', (samples / L.AUDIO_RATE).toFixed(0) + ' s', 'gaps', gaps, '(' + gapSamples + ' samples, ' + neg + ' unknown)');
if (process.env.WAV) { let n = 0; for (const c of wav) n += c.x.length + Math.max(0, c.gap); const b = Buffer.alloc(44 + 2 * n); b.write('RIFF', 0); b.writeUInt32LE(36 + 2 * n, 4); b.write('WAVEfmt ', 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22); b.writeUInt32LE(6000, 24); b.writeUInt32LE(12000, 28); b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(2 * n, 40); let at = 44; for (const c of wav) { at += 2 * Math.max(0, c.gap); for (const v of c.x) { b.writeInt16LE(Math.max(-32768, Math.min(32767, Math.round(v * 32767))), at); at += 2; } } fs.writeFileSync(process.env.WAV, b); }
