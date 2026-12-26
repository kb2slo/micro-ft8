#!/usr/bin/env node
// What the browser keeps between loads (docs/architecture/webapp.md, Build; sidekick.md, Web root): the app's
// scripts, stylesheet and data, which a page asks for by their content's tag and the station lets it keep. On
// a copy of the build, so that one script of it can change as the next build's would: a second load of the app
// asks the station for the page and nothing else of the app; the map's code and data, fetched when its tab is
// first opened, are kept the same way; and after a
// build that changed one script, a load fetches that script and no other. Counted from the server's own log,
// since a file the browser kept is one the station was never asked for.
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const zlib = require('zlib');
const crypto = require('crypto');
const { run, check, until } = require('./harness');

const BUILT = path.resolve(__dirname, '..', '..', 'dist', 'app');
const dist = fs.mkdtempSync(path.join(os.tmpdir(), 'microft8-app-'));
fs.cpSync(BUILT, dist, { recursive: true });
process.on('exit', () => fs.rmSync(dist, { recursive: true, force: true }));

const gz = (b) => b[0] === 0x1f && b[1] === 0x8b;
const read = (name) => { const b = fs.readFileSync(path.join(dist, name)); return gz(b) ? zlib.gunzipSync(b).toString() : b.toString(); };
// As the build ships a file (webapp/tools/build.py): gzipped, and tagged by those bytes.
const ship = (name, text) => {
  const b = zlib.gzipSync(Buffer.from(text), { level: 9 });
  fs.writeFileSync(path.join(dist, name), b);
  return crypto.createHash('sha256').update(b).digest('hex').slice(0, 16);
};

// The app's files the server was asked for since `from`: '/app/callinfo.js?v=…' as 'callinfo.js?v=…'.
const asked = (st, from) => st.served.slice(from)
  .map((l) => (/^GET \/app\/(\S+) 200$/.exec(l) || [])[1]).filter(Boolean);
const booted = (p) => p.evaluate(() => typeof lastCfg === 'object' && lastCfg.call !== undefined).catch(() => false);
// Opens a page of the app in a new tab of A's browser and returns what the server was asked for by it.
async function load(st, A, page, ready) {
  const from = st.served.length;
  const p = await A.context().newPage();
  await p.goto(st.origin + '/app/' + page);
  const ok = await until(() => ready(p, asked(st, from)), 15000);
  await p.close();
  return { ok: !!ok, files: asked(st, from) };
}
const notPage = (files) => files.filter((f) => !/^[a-z]+\.html$/.test(f));

run(async (st) => {
  // The first load, by a browser that has nothing: everything is fetched, each script by its tag.
  const from = st.served.length;
  const A = await st.browser('A', { cache: true });
  const first = notPage(asked(st, from));
  const scripts = first.filter((f) => /\.js\?/.test(f));
  check('a first load fetches the app\'s scripts and stylesheet', scripts.length >= 10 && first.some((f) => /^wordmark\.css\?/.test(f)), first);
  check('each by the tag of its content', first.every((f) => /\?v=[0-9a-f]{16}$/.test(f)), first);
  const head = async (f) => (await fetch(st.origin + '/app/' + f)).headers.get('cache-control');
  check('which the station lets the browser keep', await head(scripts[0]) === 'public, max-age=31536000, immutable', await head(scripts[0]));
  check('and the page it does not', await head('app.html') === 'no-store');

  // The second load, as a Home Screen app opened again: the page, and nothing else of the app.
  const second = await load(st, A, 'app.html', booted);
  check('a second load starts the app', second.ok);
  check('it fetches the page again', second.files.includes('app.html'), second.files);
  check('and no script, stylesheet or data', notPage(second.files).length === 0, notPage(second.files));
  check('the sidekick\'s own pairing.js is fetched each load, as before',
    st.served.filter((l) => l === 'GET /pairing.js 200').length >= 2);

  // The Map tab's code is fetched when the tab is first opened, and it draws from six data files. The app has
  // read three of them already, for the card's place names.
  const mapOpened = () => {
    let tapped = false;
    return async (p) => {
      if (!tapped) {
        if (!(await booted(p))) return false;
        await p.click('#tabbar button[data-view=map]');
        tapped = true;
      }
      return p.evaluate(() => !!window.MapUi && MapUi.drawn()).catch(() => false);
    };
  };
  const map1 = await load(st, A, 'app.html', mapOpened());
  check('the map\'s first opening fetches its code and the data the browser does not hold yet',
    map1.ok && notPage(map1.files).map((f) => f.split('?')[0]).sort().join() === 'map_ui.js,ne_110m_lakes.json,ne_110m_land.json,ne_50m_islands.json', map1.files);
  check('each by its tag', notPage(map1.files).every((f) => /\?v=[0-9a-f]{16}$/.test(f)), map1.files);
  const map2 = await load(st, A, 'app.html', mapOpened());
  check('in a later load the tab draws the map', map2.ok);
  check('and fetches none of it', notPage(map2.files).length === 0, notPage(map2.files));

  // The next build changed one script: its bytes, so its tag, so the page's reference to it.
  const old = /app_name\.js\?v=([0-9a-f]{16})/.exec(read('app.html'))[1];
  const tag = ship('app_name.js', read('app_name.js') + '\nwindow.__nextBuild = true;');
  ship('app.html', read('app.html').split('app_name.js?v=' + old).join('app_name.js?v=' + tag));
  check('a changed script has another tag', tag !== old);
  const third = await load(st, A, 'app.html', async (p) => (await booted(p)) && p.evaluate(() => window.__nextBuild === true));
  check('after a build that changed one script, the app starts on the new one', third.ok);
  check('having fetched that script', notPage(third.files).join() === 'app_name.js?v=' + tag, notPage(third.files));

  // A page from before that build, still open, asks by the old tag and is given the new file: not to keep.
  check('the old tag gets the file but not to keep', await head('app_name.js?v=' + old) === 'no-store');
  check('nor does a request with no tag', await head('app_name.js') === 'no-store');
}, { dist });
