#!/usr/bin/env node
// A soak of Listen's slow-scan (SSTV) receive: the real Listen page, headless, against a station, for a time.
//
//   node tools/listen_sstv_soak/soak.js <minutes> <outdir> [<kHz>,voice:<band>,...]
//   HOST=http://micro-ft8.local   the station (the default)
//   DWELL_MIN=8                   minutes on each place before the next
//
// It presses Start, goes to each place in turn (a frequency in kHz, or "voice:40 m" for a voice the page
// lists in use on that band, to see that speech draws no picture), and Stop: receive only, and Listen's
// audio is the station's while it runs. Every reply the page reads is kept in <outdir>, one file a dwell,
// so replay.js can put the same audio through another build's decoder, and each picture the page keeps is
// saved as a PNG. It stays up to two more dwells where a picture came. Needs the pairing token
// webapp/tools/sidekick.py caches, Chrome, and `npm ci --prefix webapp/tools`. What it found:
// docs/architecture/listen.md, Measured. Recordings are not kept in the tree.
'use strict';
const fs = require('fs'), path = require('path'), { spawnSync } = require('child_process');
const ROOT = path.join(__dirname, '..', '..');
const { chromium } = require(path.join(ROOT, 'webapp/tools/node_modules/playwright-core'));
const HOST = process.env.HOST || 'http://micro-ft8.local';
const minutes = +process.argv[2] || 30, out = process.argv[3], freqs = (process.argv[4] || '7171,14230,3845').split(',');
const DWELL_MS = (+process.env.DWELL_MIN || 8) * 60000;
fs.mkdirSync(out, { recursive: true });
const log = (...a) => { const l = new Date().toISOString().slice(11, 19) + ' ' + a.join(' '); console.log(l); fs.appendFileSync(path.join(out, 'log.txt'), l + '\n'); };
const chrome = ['google-chrome', 'google-chrome-stable', 'chromium', 'chromium-browser'].map((n) => spawnSync('which', [n], { encoding: 'utf8' }).stdout.trim()).find(Boolean);
(async () => {
  const token = fs.readFileSync(path.join(ROOT, 'webapp/tools/.sidekick_token'), 'utf8').trim();
  const b = await chromium.launch({ executablePath: chrome, args: ['--headless=new', '--autoplay-policy=no-user-gesture-required'] });
  const ctx = await b.newContext({ viewport: { width: 420, height: 900 } });
  await ctx.addInitScript((t) => { try { localStorage.setItem('microft8_token', t); } catch (e) {} }, token);
  const page = await ctx.newPage();
  page.on('pageerror', (e) => log('PAGEERROR', String(e).slice(0, 300)));
  let rec = null, nrec = 0;
  await page.exposeBinding('soakRec', (src, b64) => { if (rec) { fs.writeSync(rec, JSON.stringify({ t: Date.now(), b: b64 }) + '\n'); nrec++; } });
  await page.goto(HOST + '/listen.html');
  await page.waitForFunction(() => !document.getElementById('start').disabled, null, { timeout: 30000 });
  await page.evaluate(() => {
    const o = ListenCore.readReply;
    ListenCore.readReply = function (r, bytes) {
      let s = ''; for (let i = 0; i < bytes.length; i += 8192) s += String.fromCharCode.apply(null, bytes.subarray(i, i + 8192));
      window.soakRec(btoa(s));
      return o(r, bytes);
    };
  });
  await page.click('#start');
  log('started');
  const seen = new Set();
  const dump = async () => {
    const pics = await page.evaluate(() => new Promise((res) => {
      const q = indexedDB.open('microft8_listen_sstv_v1', 1);
      q.onerror = () => res([]);
      q.onupgradeneeded = () => { try { q.result.createObjectStore('pics', { keyPath: 'at' }); } catch (e) {} };
      q.onsuccess = () => { try { q.result.transaction('pics').objectStore('pics').getAll().onsuccess = (ev) => res(ev.target.result.map((r) => {
        const c = document.createElement('canvas'); c.width = r.pic.width; c.height = r.pic.height;
        c.getContext('2d').putImageData(new ImageData(r.pic.rgba, r.pic.width, r.pic.height), 0, 0);
        return { at: r.at, hz: r.hz, name: r.pic.name, lines: r.pic.lines, lost: r.pic.lost, joined: !!r.pic.joined, png: c.toDataURL('image/png') };
      })); } catch (e) { res([]); } };
    }));
    for (const p of pics) {
      if (seen.has(p.at)) continue;
      seen.add(p.at);
      const name = 'pic-' + new Date(p.at).toISOString().slice(11, 19).replace(/:/g, '') + '-' + (p.hz / 1000) + '-' + p.name.replace(' ', '') + '-' + p.lines + (p.joined ? 'j' : '') + (p.lost ? 'l' : '') + '.png';
      fs.writeFileSync(path.join(out, name), Buffer.from(p.png.split(',')[1], 'base64'));
      log('PICTURE', name);
    }
    return pics.length;
  };
  const end = Date.now() + minutes * 60000;
  let k = 0, n = 0, stay = 0;
  while (Date.now() < end) {
    const khz = freqs[k % freqs.length];
    if (rec) fs.closeSync(rec);
    rec = fs.openSync(path.join(out, 'dwell-' + String(n++).padStart(2, '0') + '-' + khz + '.jsonl'), 'w');
    nrec = 0;
    if (/^voice:/.test(khz)) {
      // A voice in use on that band: the strongest the page lists, a different one each visit.
      await page.locator('#groups button', { hasText: 'Ham' }).click().catch(() => {});
      await page.locator('#bands button', { hasText: khz.slice(6) }).first().click();
      await page.waitForTimeout(12000);
      const voices = page.locator('#signals button', { hasText: 'Voice' });
      const have = await voices.count();
      if (!have) { log('no voice listed on', khz.slice(6)); k++; continue; }
      await voices.nth(n % have).click();
    } else {
      await page.click('#gotoOpen'); await page.fill('#gotoInput', khz); await page.press('#gotoInput', 'Enter');
    }
    await page.waitForTimeout(1500);
    log('tuned', khz, (await page.textContent('#freq')).replace(/\s+/g, ' ').trim(), await page.evaluate(() => [...document.querySelectorAll('#modes button[aria-pressed=true]')].map((x) => x.textContent).join()));
    const before = seen.size, until = Math.min(end, Date.now() + DWELL_MS);
    let lastNote = '';
    while (Date.now() < until) {
      await page.waitForTimeout(20000);
      await dump();
      const st = await page.evaluate(() => ({ note: document.getElementById('sstv').hidden ? '' : [...document.querySelectorAll('#sstvKept button')].slice(0, 1).map((x) => x.getAttribute('aria-label')).join(), status: document.getElementById('status').textContent, meter: document.getElementById('meterS').textContent, running: !document.getElementById('stop').hidden }));
      if (st.note !== lastNote && /line|lines/.test(st.note)) { lastNote = st.note; log('  ', st.meter, st.note); }
      if (st.status) log('   status:', st.status);
      if (!st.running) { log('NOT RUNNING: pressing Start'); await page.click('#start').catch(() => {}); }
    }
    const got = seen.size - before;
    log('dwell', khz, 'replies', nrec, 'pictures', got);
    if (got > 0 && stay < 2) stay++; else { stay = 0; k++; }
  }
  await page.click('#stop').catch(() => {});
  await page.waitForTimeout(1500);
  await dump();
  if (rec) fs.closeSync(rec);
  log('stopped');
  await b.close();
})().catch((e) => { log('FATAL', String(e && e.stack || e).slice(0, 600)); process.exit(1); });
