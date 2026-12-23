// The browser harness (docs/TEST_PLAN.md, Automated: browser): the web app as it ships, in headless Chrome,
// against host_mock/sim_station behind tools/serve_webapp_local.py, with the QRZ relay stood in for. Each
// webapp/tests/browser/test_*.js starts one station (start()), opens as many browsers on it as it needs
// (browser()), and reports through check(). tools/check.sh's browser check builds the app and the simulator
// first.
//
// Chrome is the one already installed (playwright-core, from webapp/tools, downloads none): $CHROME, else
// the usual places on macOS, Windows and Linux.
'use strict';
const path = require('path');
const fs = require('fs');
const net = require('net');
const { spawn, spawnSync } = require('child_process');

const ROOT = path.resolve(__dirname, '..', '..', '..');
const { chromium } = require(path.join(ROOT, 'webapp', 'tools', 'node_modules', 'playwright-core'));
const TOKEN = 'sim-station-token';  // host_mock/sim_station.cpp, kToken

function findChrome() {
  if (process.env.CHROME) return process.env.CHROME;
  const places = [
    '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome',
    '/Applications/Chromium.app/Contents/MacOS/Chromium',
    path.join(process.env.PROGRAMFILES || 'C:\\Program Files', 'Google', 'Chrome', 'Application', 'chrome.exe'),
    path.join(process.env['PROGRAMFILES(X86)'] || 'C:\\Program Files (x86)', 'Google', 'Chrome', 'Application', 'chrome.exe'),
    path.join(process.env.LOCALAPPDATA || '', 'Google', 'Chrome', 'Application', 'chrome.exe'),
  ];
  for (const p of places) if (p && fs.existsSync(p)) return p;
  const which = process.platform === 'win32' ? 'where' : 'which';
  for (const name of ['google-chrome', 'google-chrome-stable', 'chromium', 'chromium-browser']) {
    const r = spawnSync(which, [name], { encoding: 'utf8' });
    if (r.status === 0 && r.stdout.trim()) return r.stdout.trim().split(/\r?\n/)[0];
  }
  return null;
}

// A port nothing listens on, from a block that is this test's own. Asking the system for any free port and then
// closing it leaves a gap before the server binds it, and with several tests at once another takes it in that gap:
// its simulator then fails to bind, and this test's server proxies to the other test's station. So each process
// takes its ports from its own hundred, by its pid, below the range a system hands out by itself.
let nextPort = 10000 + (process.pid % 200) * 100;
function freePort() {
  return new Promise((resolve, reject) => {
    const tryNext = (left) => {
      const port = nextPort++;
      const srv = net.createServer();
      srv.once('error', (e) => (left > 0 ? tryNext(left - 1) : reject(e)));
      srv.listen(port, '127.0.0.1', () => srv.close(() => resolve(port)));
    };
    tryNext(50);
  });
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// How long to wait for anything a slot's clock moves: a transmission, a muted slot, a decode. The simulator runs 15
// times real time unless a test asks for real time, but the page times its slots by its own clock, so what a slot's
// end decides (a bar no longer muted, both bars receiving) can be a real 15 s slot away, and at real time a CQ's next
// transmission two. This is two slots and a margin. Such a check is waited for with until(fn, CYCLE_MS), never read
// once, and never asserted after a wait for something else (AGENTS.md, Judge by verifiability).
const CYCLE_MS = 40000;

// Polls fn until it returns something truthy, or ms run out; returns the last value either way.
async function until(fn, ms) {
  const end = Date.now() + ms;
  for (;;) {
    const v = await fn();
    if (v || Date.now() > end) return v;
    await sleep(300);
  }
}

let passed = 0, failed = 0;
function check(name, ok, detail) {
  if (ok) { passed++; console.log('PASS  ' + name); return; }
  failed++;
  console.log('FAIL  ' + name + (detail !== undefined ? '  -- ' + JSON.stringify(detail) : ''));
}

// One station: the preview server serving the built app (webapp/dist/app, or the copy of it at opts.dist) and
// proxying /api/ to the simulator, at `scale` times real time. Returns its origin and helpers to read and write
// it as the sidekick would, and .served, every request the server has answered.
async function start(opts) {
  opts = opts || {};
  const chrome = findChrome();
  if (!chrome) {
    console.log('SKIP: no Chrome found; set CHROME to its path');
    process.exit(3);
  }
  if (!fs.existsSync(path.join(ROOT, 'webapp', 'dist', 'app', 'app.html'))) {
    throw new Error('no webapp/dist/app: run python3 webapp/tools/build.py');
  }
  const port = await freePort();
  const simPort = await freePort();
  const python = process.env.PYTHON || (process.platform === 'win32' ? 'python' : 'python3');
  // -u: its log reaches .served as each request is answered. Its threads' lines can run together, so requests
  // are picked out of the text, each as `GET /app/app.html 200`.
  const server = spawn(python, ['-u', path.join(ROOT, 'tools', 'serve_webapp_local.py'), '--dist', '--sim',
    '--scale', String(opts.scale || 15), '--port', String(port), '--sim-port', String(simPort)]
    .concat(opts.dist ? ['--dist-dir', opts.dist] : []),
  { cwd: ROOT, stdio: ['ignore', 'pipe', 'inherit'] });
  const served = [];
  let logTail = '';
  server.stdout.setEncoding('utf8');
  server.stdout.on('data', (d) => {
    const text = logTail + d;
    const whole = text.lastIndexOf('\n') + 1;
    logTail = text.slice(whole);
    for (const m of text.slice(0, whole).matchAll(/"([A-Z]+) (\S+) HTTP\/[\d.]+" (\d+)/g)) served.push(m[1] + ' ' + m[2] + ' ' + m[3]);
  });
  const origin = 'http://127.0.0.1:' + port;
  const station = async () => (await fetch(origin + '/api/config')).json();
  const up = await until(async () => { try { return (await station()).ok === true; } catch (e) { return false; } }, 15000);
  if (!up) { server.kill(); throw new Error('the simulator did not come up on ' + origin); }

  const b = await chromium.launch({ executablePath: chrome, args: ['--headless=new'] });
  const errors = [];
  const pages = [];
  // SIGINT, not SIGTERM: the server's KeyboardInterrupt runs its atexit, which stops the simulator.
  async function stop() {
    await b.close().catch(() => {});
    if (process.platform === 'win32') server.kill(); else server.kill('SIGINT');
    await new Promise((r) => { server.once('exit', r); setTimeout(r, 3000); });
  }

  // A browser of its own (its own storage, so its own pairing), on app.html. paired false: it never
  // gets the token. relay(path, body) answers the site's /qrz/* and /pskr/* calls, each relayDelay ms late;
  // every call is in .relayCalls. cache true: a browser that keeps what it is allowed to between loads. A
  // route turns Chrome's cache off, so this browser has none: the site's calls fail in the page instead, as with
  // no internet, and paired false, slowConfig and route are not for it.
  async function browser(name, bopts) {
    bopts = bopts || {};
    const ctx = await b.newContext(bopts.context || {});  // bopts.context: Playwright's context options, e.g. hasTouch
    const relayCalls = [];
    if (bopts.cache) {
      await ctx.addInitScript(() => {
        const real = window.fetch;
        window.fetch = (u, o) => (/^https:/.test(String(u && u.url || u)) ? Promise.reject(new TypeError('no internet')) : real(u, o));
      });
    }
    if (!bopts.cache) await ctx.route('https://micro-ft8.kalikstein.com/**', async (route) => {
      const p = new URL(route.request().url()).pathname;
      if (!/^\/(qrz|pskr)\//.test(p) || !bopts.relay) return route.fulfill({ status: 404, body: '' });
      const body = JSON.parse(route.request().postData() || '{}');
      relayCalls.push({ path: p, body });
      if (bopts.relayDelay) await sleep(bopts.relayDelay);  // a relay as slow as QRZ can be, so runs overlap
      return route.fulfill({ contentType: 'application/json', body: JSON.stringify(await bopts.relay(p, body)) });
    });
    if (bopts.paired === false) await ctx.route(origin + '/api/pairing-token', (r) => r.fulfill({ status: 404, body: '' }));
    // slowConfig: ms each GET /api/config waits before it reaches the station, as on a busy main board, so a
    // read already on its way can be overtaken by a write and the read after it.
    if (bopts.slowConfig) {
      await ctx.route(origin + '/api/config', async (r) => {
        if (r.request().method() === 'GET') await sleep(bopts.slowConfig);
        return r.continue();
      });
    }
    // BROWSER_LAG=<ms>: every reply from the station reaches the page that much late, as on a slow link, to find a
    // check that reads the page once after reading the station itself: the station is read from here with no such
    // wait, so the page is then the one behind. With 600 it is the lag run (TEST_PLAN, Browser). Not for a browser
    // that keeps a cache, since a route turns it off, nor one that says lag false: a test that counts the page's
    // redraws in a window, which a late reply adds to.
    if (+process.env.BROWSER_LAG > 0 && !bopts.cache && bopts.lag !== false) {
      await ctx.route(origin + '/api/**', async (r) => { await sleep(+process.env.BROWSER_LAG); return r.fallback(); });
    }
    const configReads = [];
    ctx.on('response', async (r) => {
      if (new URL(r.url()).pathname === '/api/config' && r.request().method() === 'GET') {
        try { configReads.push(await r.text()); } catch (e) { /* the page went */ }
      }
    });
    // init: a script run before each load's own (to stand in for the Home Screen, say); route(ctx): routes of
    // the test's own. wait false: return as soon as the page has started loading, without waiting for it to boot.
    // clock: the page's clock and timers are Playwright's, running as the real ones do until the test moves them on
    // with page.clock.fastForward(ms): a wait the page makes by its own clock (a first post within 30 s, nothing
    // more in the next minutes) is then skipped, not sat through.
    if (bopts.clock) await ctx.clock.install();
    if (bopts.init) await ctx.addInitScript(bopts.init);
    if (bopts.route) await bopts.route(ctx);
    const page = await ctx.newPage();
    page.on('pageerror', (e) => errors.push(name + ': ' + e.message));
    // BROWSER_SLOW=<n>: each page's processor n times slower (Chrome's own throttle), to find a check that only a
    // quick machine passes before a busy runner does. With BROWSER_JOBS=8 it is the stress run (TEST_PLAN, Browser).
    if (+process.env.BROWSER_SLOW > 1) {
      const cdp = await ctx.newCDPSession(page);
      await cdp.send('Emulation.setCPUThrottlingRate', { rate: +process.env.BROWSER_SLOW });
    }
    if (bopts.wait === false) {
      await page.goto(origin + '/app/app.html', { waitUntil: 'commit' });
      pages.push(page);
      return page;
    }
    await page.goto(origin + '/app/app.html');
    await page.waitForFunction(() => typeof lastCfg === 'object' && lastCfg.call !== undefined, null, { timeout: 15000 });
    // Toasts, as the operator would read them.
    await page.evaluate(() => {
      window.__toasts = [];
      var orig = window.failMsg;
      window.failMsg = function (t) { window.__toasts.push(String(t)); return orig(t); };
    });
    page.relayCalls = relayCalls;
    page.configReads = configReads;
    page.toasts = () => page.evaluate(() => window.__toasts.slice());
    page.settings = (pg) => page.evaluate((x) => { SettingsUi.showSetPage(x); showView('settings'); }, pg);
    // The Decodes bar's Rows panel, on Operate once a decode is listed: rowsOn(key) reads a switch, rowsTap(key)
    // taps it; each opens the panel and closes it again with a tap outside, as the operator would.
    const withRows = async (fn) => {
      await page.evaluate(() => showView('operate'));
      await page.waitForSelector('#dvRows', { state: 'visible', timeout: 60000 });
      await page.click('#dvRows');
      await page.waitForSelector('#dvRowsSheet.open');
      const v = await fn();
      await page.click('#dvRowsSheet .dvpback', { position: { x: 5, y: 5 } });
      await page.waitForSelector('#dvRowsSheet', { state: 'hidden' });
      return v;
    };
    page.rowsOn = (key) => withRows(() => page.getAttribute('#dvRowsSheet [data-pref=' + key + ']', 'aria-checked'))
      .then((v) => v === 'true');
    page.rowsTap = (key) => withRows(() => page.click('#dvRowsSheet [data-pref=' + key + ']'));
    pages.push(page);
    return page;
  }

  return {
    origin, browser, stop, errors, pages, station, served,
    put: (body) => fetch(origin + '/api/config', { method: 'PUT', headers: { 'X-MicroFT8-Token': TOKEN }, body }),
  };
}

// Runs a test body against a fresh station, and exits 0 only if every check passed.
function run(body, opts) {
  (async () => {
    const st = await start(opts);
    try {
      await body(st);
      check('no page errors', st.errors.length === 0, st.errors);
    } finally {
      await st.stop();
    }
    console.log(passed + ' passed, ' + failed + ' failed');
    process.exit(failed ? 1 : 0);
  })().catch((e) => { console.error(e); process.exit(2); });
}

module.exports = { run, check, until, sleep, TOKEN, findChrome, CYCLE_MS };
