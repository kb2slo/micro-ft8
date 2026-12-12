// A new phone opening the app while others have it open: OPEN pages on the sidekick's app (2), left polling, then
// LOADS cold loads of app.html (20), each in a browser with nothing cached, one after another. Before each, the
// open pages reload and settle for 8 s, as the failure was seen: right after they loaded, they hold the most of
// the sidekick's connections, and once a cold load has made room among them they hold fewer. A load counts as
// failed when any of its requests fails (a reset, an empty reply, a reply cut short) or the page throws, as the
// app does when one of its scripts did not arrive. TOKEN_FILE pairs every page, as an operator's phone is: a
// paired page polls more, and holds more of the sidekick's connections. README.md says how it is used.
//   TOKEN_FILE=webapp/tools/.sidekick_token node tools/sidekick_load/cold_load.js http://192.168.50.128 [LOADS] [OPEN]
// Needs Playwright (`npm i playwright` and `npx playwright install chromium`); CHROME=<path> uses an installed
// Chrome instead of Playwright's own.
const { chromium } = require('playwright');
const HOST = (process.argv[2] || 'http://micro-ft8.local').replace(/\/$/, '');
const LOADS = Number(process.argv[3] || 20);
const OPEN = Number(process.argv[4] || 2);
const now = () => new Date().toISOString().slice(11, 19) + 'Z';
// The pairing token, put where the app keeps it (sidekick/main/web/pairing.js) before any page loads.
const TOKEN = process.env.TOKEN_FILE ? require('fs').readFileSync(process.env.TOKEN_FILE, 'utf8').trim() : '';
(async () => {
  const b = await chromium.launch(process.env.CHROME ? { executablePath: process.env.CHROME } : {});
  // Each in its own context: its own cache and its own connections, as another phone's are.
  const context = async () => {
    const ctx = await b.newContext({ viewport: { width: 390, height: 844 }, isMobile: true, hasTouch: true });
    if (TOKEN) await ctx.addInitScript((t) => localStorage.setItem('microft8_token', t), TOKEN);
    return ctx;
  };
  const open = [];
  for (let i = 0; i < OPEN; i++) open.push(await (await context()).newPage());
  console.log(now(), OPEN, TOKEN ? 'paired' : 'unpaired', 'pages open');
  let failed = 0;
  for (let i = 0; i < LOADS; i++) {
    for (const [j, o] of open.entries()) {
      await o.goto(HOST + '/app.html').catch((e) => console.log(now(), 'open page', j, 'load failed', e.message));
    }
    await new Promise((r) => setTimeout(r, 8000));
    const ctx = await context();
    const p = await ctx.newPage();
    const bad = [];
    // An aborted request is the page's own doing (a poll it cancelled), not the sidekick's.
    p.on('requestfailed', (r) => { const e = (r.failure() || {}).errorText || ''; if (!/ERR_ABORTED/.test(e)) bad.push(r.url().replace(HOST, '').replace(/\?.*/, '') + ' ' + e); });
    p.on('pageerror', (e) => bad.push('page: ' + e.message));
    const t0 = Date.now();
    await p.goto(HOST + '/app.html', { waitUntil: 'load', timeout: 30000 }).catch((e) => bad.push('load: ' + e.message.split('\n')[0]));
    const ms = Date.now() - t0;
    await p.waitForTimeout(1500);  // its first polls, which a script that never ran would fail
    if (bad.length) failed++;
    console.log(now(), 'cold load', i + 1, ms, 'ms', bad.length ? 'FAILED ' + bad.join(', ') : 'ok');
    await ctx.close();
  }
  console.log(now(), 'done', LOADS, 'cold loads beside', OPEN, 'open,', failed, 'failed'); await b.close();
})();
