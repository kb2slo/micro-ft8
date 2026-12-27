#!/usr/bin/env node
// Listen (docs/architecture/listen.md), in a browser on a simulated station, whose band is made up and
// always the same (host_mock/sim_listen.cpp): Tools offers it; on a QMX Start asks for a 48 kHz stream, on a Hermes-Lite 2 for one as wide as the stretch; Start
// asks the station for the band's phone stretch and a waterfall arrives; the voices in it are found and
// offered with their sideband, and a steady carrier is not; a tap on one, in the list or on the waterfall,
// asks for that signal's audio, which arrives and plays, and is marked on the waterfall; a swipe on the dial tunes it as it goes; Scan steps through the signals and a tap stays; Save downloads what was just heard; a read left
// unanswered is asked again, and so is the request that keeps the station listening; another browser's Tools says Listen has the radio;
// 40 m's voice is the lower sideband and its CW is CW; a broadcast band's chip asks for it, a place's for its frequency and audio, an
// activator spotted is a chip, a frequency typed is gone to and the star keeps it, a slow-scan picture heard is drawn and saved and the ones before it kept, through a reload until cleared, and Ham goes back
// to its band; and Stop gives the
// radio back; and Start cannot be pressed before the page has the station's settings.
// node webapp/tests/test_listen_core.js holds the logic; this holds the wiring, from the page to the station.
'use strict';
const { run, check, until } = require('./harness');

const WAIT = 20000;  // a waterfall's first rows, and three seconds of them to find a signal in

run(async (st) => {
  // The page asks POTA and SOTA who is on the air: here they answer with one activator each, just spotted.
  const spotted = new Date(Date.now() - 60000).toISOString();
  const outside = async (ctx) => {
    await ctx.route('https://api.pota.app/**', (r) => r.fulfill({ contentType: 'application/json', headers: { 'access-control-allow-origin': '*' },
      body: JSON.stringify([{ activator: 'K1ABC', frequency: '14285', mode: 'SSB', reference: 'US-1234', locationDesc: 'US-VA', spotTime: spotted.replace('Z', '') }]) }));
    await ctx.route('https://api-db2.sota.org.uk/**', (r) => r.fulfill({ contentType: 'application/json', headers: { 'access-control-allow-origin': '*' },
      body: JSON.stringify([{ activatorCallsign: 'W7XYZ', frequency: 7.033, mode: 'CW', summitCode: 'W7W/KG-001', timeStamp: spotted }]) }));
  };
  const A = await st.browser('A', { route: outside });
  await A.evaluate(() => showView('tools'));
  const asked = [];
  A.on('request', (r) => { if (new URL(r.url()).pathname === '/api/listen' && r.method() === 'POST') asked.push(r.postData()); });

  // A QMX, which the station starts as: its audio is 48 kHz wide, so the stream is that and holds less of the band.
  await A.click('#toolsListenLink');
  await A.waitForSelector('#sections button');
  await A.click('#start');
  check('on a QMX Start asks for a 48 kHz stream, the low end of 20 m phone',
    await until(() => asked.length >= 1, 5000) && asked[0] === 'on 48000 14172000 14150000 14194160 0 usb', asked[0]);
  check('and a waterfall arrives', await until(async () => (await A.evaluate(() => window.listenDebug())).rows > 0, WAIT));
  // A QMX as shipped stays inside the ham bands. The group it cannot reach keeps its chip, which opens a note with
  // the way out: the radio's own RX outside band, written from here (docs/architecture/radio.md, What a QMX tunes to).
  const texts = (sel) => A.evaluate((q) => [...document.querySelectorAll(q)].map((b) => b.textContent + (b.className === 'out' ? '*' : '')), sel);
  const shown = (id) => A.evaluate((i) => !document.getElementById(i).hidden, id);
  const statusText = () => A.evaluate(() => document.getElementById('status').textContent);
  const typeFreq = async (text) => {
    await A.click('#gotoOpen');
    await A.fill('#gotoInput', text);
    await A.press('#gotoInput', 'Enter');
  };
  // Started with nothing tuned, the page says how to hear something, until something is tuned.
  check('with nothing tuned the page says how to hear something', await until(async () => /^Tap a signal/.test(await statusText()), 5000), await statusText());
  await typeFreq('14.2');
  check('and a frequency typed takes that line away', await until(async () => (await statusText()) === '', 5000), await statusText());
  check('a QMX, whose full scale is not known, shows no signal meter', await A.evaluate(() => document.getElementById('meter').hidden));
  // Utility is in reach: some of its places are inside a ham band (the beacons, the nets).
  check('a QMX kept to the ham bands shows Broadcast as out of reach', (await texts('#groups button')).join() === 'Ham,Broadcast*,Utility,Parks', await texts('#groups button'));
  check('nothing about the radio\'s setting shows until it is asked for', !(await shown('outside')) && !(await shown('outsideBack')));
  await A.click('#groups button.out');
  check('while Listen runs the chip\'s note says to stop first, and its button is off',
    (await shown('outside')) && / Stop Listen to change it\.$/.test(await A.textContent('#outsideNote')) && await A.evaluate(() => document.getElementById('outsideSet').disabled),
    await A.textContent('#outsideNote'));
  await A.click('#outsideNot');
  check('Not now closes it', !(await shown('outside')));
  await A.click('#stop');
  check('Stop gives the QMX back', await until(async () => (await st.station()).listen === '0', 5000));

  check('the bands are those its ranges hold, not 80 m or 10 m', (await texts('#bands button')).join() === '60 m,40 m,30 m,20 m,17 m,15 m', await texts('#bands button'));
  await typeFreq('9500');
  check('a frequency typed outside the ham bands is refused in words',
    await until(async () => /does not tune to 9,500\.0 kHz: it stays inside the ham bands/.test(await statusText()), 5000), await statusText());
  await A.click('#groups button.out');
  check('the chip\'s note says why, and what letting the radio out changes',
    /stays inside the ham bands/.test(await A.textContent('#outsideNote')) && /its own knob then tunes outside the bands too/.test(await A.textContent('#outsideNote'))
      && (await A.textContent('#outsideSet')) === 'Let it tune outside', await A.textContent('#outsideNote'));
  check('nothing is written by opening it', (await st.station()).radio_rx_outside_band === 'OFF');
  await A.click('#outsideSet');
  check('Let it tune outside writes RX outside band ON to the radio', await until(async () => (await st.station()).radio_rx_outside_band === 'ON', 5000));
  check('and the page goes to Broadcast, now in reach', await until(async () => (await texts('#groups button')).join() === 'Ham,Broadcast,Utility,Parks'
    && (await A.evaluate(() => [...document.querySelectorAll('#groups button')].filter((b) => b.getAttribute('aria-pressed') === 'true').map((b) => b.textContent))).join() === 'Broadcast', 10000),
    await texts('#groups button'));
  check('the note is gone, and the way back is a line at the foot of the page', !(await shown('outside')) && (await shown('outsideBack'))
    && (await A.textContent('#outsideKeep')) === 'Keep it inside');
  await typeFreq('9500');
  check('9,500 kHz is then gone to', await until(async () => ((await A.evaluate(() => window.listenDebug())).tune || {}).hz === 9500000, 5000),
    await A.evaluate(() => window.listenDebug().tune));
  await A.click('#outsideKeep');
  check('Keep it inside writes OFF', await until(async () => (await st.station()).radio_rx_outside_band === 'OFF', 5000));
  check('and the page is back on the ham band it left', await until(async () => (await texts('#groups button')).join() === 'Ham,Broadcast*,Utility,Parks'
    && (await A.evaluate(() => [...document.querySelectorAll('#bands button')].filter((b) => b.getAttribute('aria-pressed') === 'true').map((b) => b.textContent))).join() === '20 m', 10000),
    await texts('#bands button'));
  await A.goBack();
  await A.evaluate(() => showView('tools'));
  asked.length = 0;

  await st.put('radio=6');
  check('the station is a Hermes-Lite 2', await until(async () => (await st.station()).radio === '6', 5000));
  await A.click('#toolsListenLink');
  await A.waitForSelector('#sections button');
  const dbg = () => A.evaluate(() => window.listenDebug());
  const pressed = (sel) => A.evaluate((s) => [...document.querySelectorAll(s)].filter((b) => b.getAttribute('aria-pressed') === 'true').map((b) => b.textContent), sel);
  check('it opens on the station\'s band', (await pressed('#bands button')).join() === '20 m', await pressed('#bands button'));
  check('and that band\'s phone stretch', /^Phone/.test((await pressed('#sections button'))[0] || ''), await pressed('#sections button'));
  check('nothing is asked of the station before Start', asked.length === 0, asked);

  await A.click('#start');
  check('Start asks for 20 m phone, and no audio', await until(() => asked.length >= 1, 5000) && asked[0] === 'on 384000 14250000 14150000 14350000 0 usb', asked[0]);
  check('a waterfall arrives', await until(async () => (await dbg()).rows > 0, WAIT), await dbg());
  const tunes = async () => (await dbg()).signals.map((s) => s.tune.hz / 1000 + ' ' + s.tune.mode + ' ' + s.kind);
  check('the strong voice is found, as the upper sideband of 14,200',
    await until(async () => (await tunes()).includes('14200 usb voice'), WAIT), await tunes());
  check('and the weak one, of 14,250', await until(async () => (await tunes()).includes('14250 usb voice'), WAIT), await tunes());
  check('a steady carrier is not offered', !(await tunes()).some((t) => /^14300 /.test(t)), await tunes());
  check('the station says Listen has the radio', await until(async () => (await st.station()).listen === '1', 5000));

  // The list: a tap asks for that signal.
  const row = A.locator('#signals button', { hasText: '14,200.0' });
  check('the list offers 14,200.0 USB', /14,200\.0\s*USB\s*Voice/.test(await row.textContent()), await row.textContent());
  await row.click();
  check('a tap on it asks for its audio', await until(() => asked.some((b) => / 14200000 usb$/.test(b)), 5000), asked);
  check('the page shows what is heard', (await A.textContent('#freq')).replace(/\s+/g, ' ').trim() === '14,200.00 kHz' &&
    (await pressed('#modes button')).join() === 'USB', await A.textContent('#freq'));
  check('and what that frequency is, and who may transmit there in the US', (await A.textContent('#plan')) === '20 m \u00b7 Phone \u00b7 US: Extra, and Advanced',
    await A.textContent('#plan'));
  check('audio arrives', await until(async () => { const d = await dbg(); return d.status && d.status.audio && d.queuedMs > 0; }, WAIT), await dbg());
  check('and plays', await until(async () => (await dbg()).playing, WAIT), await dbg());
  // The sound is played by an <audio> element, which a phone keeps going when it locks, and the lock screen is
  // told what is heard.
  const out = () => A.evaluate(() => { const e = document.getElementById('out'); return { stream: !!e.srcObject, paused: e.paused,
    title: navigator.mediaSession && navigator.mediaSession.metadata ? navigator.mediaSession.metadata.title : null }; });
  check('the sound is played through an audio element, for a locked phone', await until(async () => { const o = await out(); return o.stream && !o.paused; }, 5000), await out());
  check('and the lock screen is told the frequency and mode', /^14,?\d{3}\.\d kHz USB$/.test((await out()).title), await out());
  const meterText = () => A.evaluate(() => document.getElementById('meter').hidden ? '' : document.getElementById('meterS').textContent + ' ' + document.getElementById('meterDbm').textContent);
  check('the signal meter reads the voice in S units and dBm', await until(async () => /^S\d(\+\d+)? -\d+ dBm$/.test(await meterText()), WAIT), await meterText());

  // What is heard is marked on the waterfall: a pointer on the axis at its frequency, and an edge each side of
  // the stretch heard, in the mark's own colour.
  const marked = () => A.evaluate(() => {
    const c = document.getElementById('wf'), dpr = window.devicePixelRatio || 1, g = c.getContext('2d');
    const hb = ListenCore.heardBand(tune), px = (hz) => (hz - view.viewLo) * c.clientWidth / (view.viewHi - view.viewLo);
    const is = (x, y) => { const p = g.getImageData(Math.round(x * dpr), Math.round(y * dpr), 1, 1).data; return p[0] === 0x22 && p[1] === 0xd3 && p[2] === 0xee; };
    const edge = (x) => is(x - 1, c.clientHeight - 20) || is(x, c.clientHeight - 20);
    return { pointer: is(px(tune.hz), AXIS_PX - 8), lo: edge(px(hb.lo)), hi: edge(px(hb.hi)), between: is((px(hb.lo) + px(hb.hi)) / 2, c.clientHeight - 20) };
  });
  check('what is heard is marked on the waterfall: a pointer on the axis, an edge each side, and nothing over the signal',
    await until(async () => { const m = await marked(); return m.pointer && m.lo && m.hi && !m.between; }, 5000), await marked());

  // The dial: a swipe brings a signal in, a little at a time, and what is heard follows it.
  const dial = await A.locator('#dial').boundingBox();
  await A.mouse.move(dial.x + dial.width / 2, dial.y + dial.height / 2);
  await A.mouse.down();
  await A.mouse.move(dial.x + dial.width / 2 - 50, dial.y + dial.height / 2, { steps: 5 });
  await A.mouse.move(dial.x + dial.width / 2 - 100, dial.y + dial.height / 2, { steps: 5 });
  await A.mouse.up();
  check('a swipe of 100 pixels to the left on the dial tunes up 500 Hz', (await dbg()).tune.hz === 14200500 &&
    (await A.textContent('#freq')).replace(/\s+/g, ' ').trim() === '14,200.50 kHz', await A.textContent('#freq'));
  check('and the station is asked for it', await until(() => asked[asked.length - 1] === 'on 384000 14250000 14150000 14350000 14200500 usb', 5000), asked.slice(-3));
  check('on the way there too, not only at the end', asked.some((b) => { const m = / (\d+) usb$/.exec(b); return m && +m[1] > 14200000 && +m[1] < 14200500; }), asked.slice(-6));
  check('the sound did not start again for it', (await dbg()).playing, await dbg());
  await A.click('#stepDown');
  check('the step button goes a kilohertz down', await until(() => asked[asked.length - 1] === 'on 384000 14250000 14150000 14350000 14199500 usb', 5000), asked.slice(-2));

  // AM: a side of its own, whose audio is wider and at 12 kHz. The page learns the rate from the station's status.
  await A.click('#modes button[data-mode=am]');
  check('AM asks for the carrier as AM', await until(() => asked[asked.length - 1] === 'on 384000 14250000 14150000 14350000 14199500 am', 5000), asked.slice(-2));
  check('the station says it is AM, and the player takes its 12 kHz',
    await until(async () => { const d = await dbg(); return d.status && d.status.side === 'am' && d.audioRate === 12000; }, WAIT), await dbg());
  check('and it plays', await until(async () => (await dbg()).playing, WAIT), await dbg());
  await A.click('#modes button[data-mode=usb]');
  check('USB asks for the sideband again', await until(() => asked[asked.length - 1] === 'on 384000 14250000 14150000 14350000 14199500 usb', 5000), asked.slice(-2));
  check('and the player is back at 6 kHz, playing',
    await until(async () => { const d = await dbg(); return d.status && d.status.side === 'usb' && d.audioRate === 6000 && d.playing; }, WAIT), await dbg());
  // On a carrier, AM locks to it, and the page says so.
  await typeFreq('14300');
  await A.click('#modes button[data-mode=am]');
  check('AM on the steady carrier is asked for', await until(() => asked[asked.length - 1] === 'on 384000 14250000 14150000 14350000 14300000 am', 5000), asked.slice(-2));
  check('the station locks to the carrier', await until(async () => { const d = await dbg(); return d.status && d.status.side === 'am' && d.status.locked; }, WAIT), await dbg());
  check('and the page says so', await until(async () => /carrier locked/.test(await A.textContent('#diag')), WAIT), await A.textContent('#diag'));
  // The list holds still: the row tapped is the row that was there.
  const rowWas = await row.elementHandle();
  await A.waitForTimeout(2500);
  check('a row of the list is the same row seconds later', await A.evaluate((el) => el.isConnected, rowWas));

  // Scan: steps through the signals in use by itself, and a tap on one stays there.
  await A.click('#scan');
  const scanFrom = asked.length;
  check('Scan moves to another signal by itself', await until(() => asked.slice(scanFrom).some((b) => / 14250000 usb$/.test(b)) || asked.slice(scanFrom).some((b) => / 14200000 usb$/.test(b)), 10000), asked.slice(-3));
  check('and on to the next after a few seconds', await until(() => new Set(asked.slice(scanFrom).map((b) => b.split(' ')[5])).size >= 2, 15000), asked.slice(-4));
  await A.locator('#signals button', { hasText: '14,200.0' }).click();
  check('a tap on a signal ends the scan there', await until(async () => (await A.getAttribute('#scan', 'aria-pressed')) === 'false' && (await dbg()).tune.hz === 14200000, 5000), await dbg());
  const stayed = asked.length;
  check('and it stays: nothing else is asked for through two dwells', !(await until(() => asked.slice(stayed).some((b) => !/ 14200000 usb$/.test(b)), 13000)), asked.slice(stayed));

  // Save: what was just heard comes down as a sound file named for the frequency.
  // The tape starts over after half a second with no sound from the station (tapePush()), which a busy runner
  // can make at any moment: Save is tapped once the tape holds two seconds, not whenever the checks above end
  // (CI, 2026-12-27: a file of 0.6 s).
  check('the tape holds what was heard', await until(() => A.evaluate(() => ListenCore.tapeSeconds(tape) >= 2), WAIT),
        await A.evaluate(() => ListenCore.tapeSeconds(tape)));
  const [saved] = await Promise.all([A.waitForEvent('download'), A.click('#save')]);
  const wav = require('fs').readFileSync(await saved.path());
  check('Save downloads the last seconds as a WAV named for the frequency',
    /^listen-14200\.0kHz-usb-\d{8}-\d{6}Z\.wav$/.test(saved.suggestedFilename()) && wav.toString('latin1', 0, 4) === 'RIFF' &&
    wav.length > 44 + 2 * 6000 && wav.readUInt32LE(40) === wav.length - 44, [saved.suggestedFilename(), wav.length]);

  // Noise reduction: the listener's choice, kept with the browser, and the sound goes on through the change.
  check('noise reduction is on until turned off', (await A.getAttribute('#nr', 'aria-pressed')) === 'true' && (await dbg()).nr);
  await A.click('#nr');
  check('a tap turns it off, and the sound plays on', await until(async () => { const d = await dbg(); return !d.nr && d.playing && (await A.getAttribute('#nr', 'aria-pressed')) === 'false'; }, 5000), await dbg());
  check('and the browser keeps the choice', (await A.evaluate(() => localStorage.getItem('microft8_listen_nr_v1'))) === '0');
  await A.click('#nr');
  check('a second tap turns it on', await until(async () => (await dbg()).nr && (await A.evaluate(() => localStorage.getItem('microft8_listen_nr_v1'))) === '1', 5000));

  // The waterfall: a tap on the other voice tunes it.
  const box = await A.locator('#wf').boundingBox();
  const v = (await dbg()).view;
  await A.mouse.click(box.x + box.width * (14251300 - v.viewLo) / (v.viewHi - v.viewLo), box.y + box.height * 0.6);
  check('a tap on the waterfall asks for the signal there', await until(() => asked.some((b) => / 14250000 usb$/.test(b)), 5000), asked.slice(-3));

  // A read the station never answers, as one lost on weak WiFi is not for a second or more: the page gives it
  // up and asks again from the same place, and the sound goes on.
  let held = null;
  const again = [];
  await A.route('**/api/listen/data*', (route) => {
    if (!held) { held = route; return; }
    again.push(route.request().url());
    route.continue();
  });
  check('a read that gets no answer is given up, and asked again from the same place',
    await until(() => !!held && again.includes(held.request().url()), 10000), again.slice(0, 3));
  await A.unroute('**/api/listen/data*');
  await held.abort().catch(() => {});
  check('and the sound goes on', await until(async () => (await dbg()).playing, WAIT), await dbg());

  // The request that keeps the station listening, never answered: it too is given up and sent again, and
  // Listen goes on. Unanswered and waited for, the main board would hear none and give the radio back.
  let heldPost = null, heldCount = 0;
  const isPost = (url) => url.pathname === '/api/listen';
  await A.route(isPost, (route) => {
    if (!heldPost) { heldPost = route; heldCount = asked.length; return; }
    route.continue();
  });
  // Two more than were asked when it was held: the held one itself may not be counted yet, and one after it.
  check('a request that gets no answer is given up and sent again',
    await until(() => !!heldPost && asked.length >= heldCount + 2, 12000), [heldCount, asked.length]);
  check('and Listen goes on', (await dbg()).running && await until(async () => (await dbg()).playing, WAIT), await dbg());
  await A.unroute(isPost);
  if (heldPost) await heldPost.abort().catch(() => {});

  // Another browser's Tools says why FT8 has stopped.
  const B = await st.browser('B');
  await B.evaluate(() => showView('tools'));
  check('another browser\'s Tools says Listen is on',
    await until(() => B.evaluate(() => document.querySelector('#toolsListenLink .navtext').textContent === 'Listening · FT8 is stopped'), 15000),
    await B.evaluate(() => document.querySelector('#toolsListenLink .navtext').textContent));

  // 40 m: the lower sideband, and CW in the band's other stretch.
  await A.locator('#bands button', { hasText: '40 m' }).click();
  check('40 m phone is asked for, at a rate that fits it', await until(() => asked.some((b) => /^on 192000 \d+ 7125000 7300000 0 usb$/.test(b)), 5000), asked.slice(-3));
  check('its voice is the lower sideband of 7,200', await until(async () => (await tunes()).includes('7200 lsb voice'), WAIT), await tunes());
  await A.locator('#signals button', { hasText: '7,200.0' }).click();
  check('and is asked for as that', await until(() => asked.some((b) => / 7200000 lsb$/.test(b)), 5000), asked.slice(-3));
  await A.locator('#sections button', { hasText: 'CW' }).click();
  check('in the CW stretch the keyed signal is found as CW',
    await until(async () => (await dbg()).signals.some((s) => s.kind === 'cw' && Math.abs(s.tune.hz - 7030000) < 150), WAIT), await tunes());
  await A.locator('#signals button', { hasText: 'CW' }).first().click();
  check('and asked for as a sideband from a pitch below it',
    await until(() => asked.some((b) => { const m = / (\d+) usb$/.exec(b); return m && Math.abs(+m[1] - (7030000 - 600)) < 150; }), 5000), asked.slice(-3));
  check('the CW decoder reads what it sends, CQ over and over',
    await until(async () => /CQ CQ/.test(await A.textContent('#cwRead')), 30000), await A.textContent('#cwRead'));
  check('and says its speed, 20 words a minute',
    await until(async () => /^CW decoder \u00b7 (19|20|21) wpm$/.test(await A.textContent('#cwNote')), 20000), await A.textContent('#cwNote'));

  // Outside the ham bands: a broadcast band's chip asks for that band.
  await A.locator('#groups button', { hasText: 'Broadcast' }).click();
  check('Broadcast opens on a broadcast band', await until(async () => ['49 m', '25 m'].includes((await pressed('#bands button')).join()), 5000), await pressed('#bands button'));
  await A.locator('#bands button', { hasText: '49 m' }).click();
  check('49 m asks for its first stretch, 5,800 to 6,055', await until(() => asked.some((b) => /^on 384000 5928000 5800000 6055000 0 usb$/.test(b)), 5000), asked.slice(-3));
  check('and the list no longer offers 40 m\'s signals, nor do they come back', await until(async () => (await dbg()).rows > 0 && (await dbg()).view.viewLo === 5800000 && (await dbg()).status && (await dbg()).status.viewLo === 5800000, WAIT) &&
    !(await until(async () => (await dbg()).signals.some((s) => s.tune.hz > 6500000), 3000)), await tunes());
  check('as two stretches, on its first', (await A.locator('#sections button').allTextContents()).join('|') === 'Broadcast \u00b7 5,800\u20136,055|Broadcast \u00b7 6,050\u20136,300' &&
    (await pressed('#sections button')).join() === 'Broadcast \u00b7 5,800\u20136,055', await A.locator('#sections button').allTextContents());

  // A band wider than the receiver is several stretches, so all of it can be opened: the US AM band is four.
  await A.locator('#bands button', { hasText: 'US AM broadcast' }).click();
  check('the US AM band is four stretches, opened on its first',
    await until(async () => (await A.locator('#sections button').allTextContents()).join('|') === 'Broadcast \u00b7 530\u2013830|Broadcast \u00b7 820\u20131,120|Broadcast \u00b7 1,110\u20131,410|Broadcast \u00b7 1,400\u20131,700' &&
      (await pressed('#sections button')).join() === 'Broadcast \u00b7 530\u2013830', 5000), await A.locator('#sections button').allTextContents());
  await A.locator('#sections button', { hasText: '1,110' }).click();
  check('and the third asks for 1,110 to 1,410, where 1,300 kHz is', await until(() => asked.some((b) => /^on 384000 1260000 1110000 1410000 0 usb$/.test(b)), 5000), asked.slice(-3));

  // A place is one frequency: its chip goes there and asks for its audio at once.
  await A.locator('#groups button', { hasText: 'Utility' }).click();
  check('Utility opens on the time signals', await until(async () => (await pressed('#bands button')).join() === 'Time signals', 5000), await pressed('#bands button'));
  await A.locator('#sections button', { hasText: 'WWV 10' }).click();
  check('WWV 10 asks for 24 kHz about 10 MHz, and its audio, as AM', await until(() => asked.some((b) => b === 'on 48000 10000000 9988000 10012000 10000000 am'), 5000), asked.slice(-3));
  check('and shows it tuned', await until(async () => (await A.textContent('#freq')).replace(/\s+/g, ' ').trim() === '10,000.00 kHz', 5000), await A.textContent('#freq'));
  // Parks: the activators spotted, each a chip that goes to it.
  await A.locator('#groups button', { hasText: 'Parks' }).click();
  check('Parks lists the activators spotted, the newest chosen', await until(async () => (await A.locator('#sections button').allTextContents()).join('|') === 'K1ABC 14,285 SSB \u00b7 US-VA|W7XYZ 7,033 CW' ||
    (await A.locator('#sections button').allTextContents()).join('|') === 'W7XYZ 7,033 CW|K1ABC 14,285 SSB \u00b7 US-VA', 10000), await A.locator('#sections button').allTextContents());
  await A.locator('#sections button', { hasText: 'K1ABC' }).click();
  check('a tap on one asks for its frequency, as the upper sideband', await until(() => asked.some((b) => b === 'on 48000 14285000 14273000 14297000 14285000 usb'), 5000), asked.slice(-3));
  await A.locator('#sections button', { hasText: 'W7XYZ' }).click();
  check('and a CW one as CW, from its pitch below', await until(() => asked.some((b) => b === 'on 48000 7033000 7021000 7045000 7032400 usb'), 5000), asked.slice(-3));

  // A frequency typed: megahertz or kilohertz, and the view goes there.
  await A.click('#gotoOpen');
  await A.fill('#gotoInput', '8.992');
  await A.press('#gotoInput', 'Enter');
  check('8.992 typed tunes 8,992 kHz as the upper sideband', await until(() => asked.some((b) => /^on 48000 \d+ 8980000 9004000 8992000 usb$/.test(b)), 5000), asked.slice(-3));
  check('and reads so', await until(async () => (await A.textContent('#freq')).replace(/\s+/g, ' ').trim() === '8,992.00 kHz', 5000), await A.textContent('#freq'));
  check('with no line about a ham band, outside them', await A.isHidden('#plan'));
  check('outside every band, no band chip is lit', await until(async () => (await pressed('#bands button')).length === 0, 5000), await pressed('#bands button'));
  // The star keeps it as a chip, in this browser.
  await A.click('#keep');
  check('the star keeps the frequency as a chip', await until(async () => (await A.locator('#kept button').allTextContents()).join() === '8,992.0 USB' &&
    (await A.getAttribute('#keep', 'aria-pressed')) === 'true', 5000), await A.locator('#kept button').allTextContents());
  check('and the browser holds it', await A.evaluate(() => localStorage.getItem('microft8_listen_kept_v1')) === '[{"hz":8992000,"mode":"usb"}]');
  await A.click('#freq');
  await A.fill('#gotoInput', 'nonsense');
  await A.press('#gotoInput', 'Enter');
  check('what is not a frequency is said to be none, and nothing is asked', await until(async () => /Not a frequency/.test(await A.textContent('#status')), 5000) &&
    asked[asked.length - 1].endsWith(' 8992000 usb'), await A.textContent('#status'));
  // The station's status comes each second, and took the line down with it.
  check('and it is still said three statuses later', !(await until(async () => !/Not a frequency/.test(await A.textContent('#status')), 3500)), await A.textContent('#status'));
  await A.fill('#gotoInput', '14,230');
  await A.press('#gotoInput', 'Enter');
  check('14,230 typed goes to 20 m, and its chips say so', await until(async () => (await dbg()).tune.hz === 14230000, 5000) &&
    await until(async () => (await pressed('#bands button')).join() === '20 m' && (await pressed('#groups button')).join() === 'Ham', 5000), [await pressed('#groups button'), await pressed('#bands button')]);
  const keptFrom = asked.length;
  await A.click('#kept button');
  check('a tap on the kept chip goes back there', await until(() => asked.slice(keptFrom).some((b) => / 8992000 usb$/.test(b)), 5000), asked.slice(-3));
  await A.click('#keep');
  check('and the star again lets it go', await until(async () => (await A.locator('#kept').isHidden()) && (await A.getAttribute('#keep', 'aria-pressed')) === 'false', 5000));

  // A slow-scan picture: on a sideband nothing is switched on, and a header heard starts one. The simulator
  // sends a Martin 2 header and 32 lines of colour bars every ten seconds on 21,340.
  check('no picture shows before one is heard', await A.isHidden('#sstv'));
  await A.click('#freq');
  await A.fill('#gotoInput', '21340');
  await A.press('#gotoInput', 'Enter');
  check('on 21,340 a picture begins, named from its header', await until(async () => /^SSTV \u00b7 Martin 2 \u00b7 line \d+ of 256$/.test(await A.textContent('#sstvNote')), 40000), await A.textContent('#sstvNote'));
  // Its lines as they are drawn: the note's count and the canvas read together, since the next header starts it again.
  const bars = () => A.evaluate(() => {
    const m = /line (\d+) of/.exec(document.getElementById('sstvNote').textContent), c = document.getElementById('sstvPic');
    if (!m || +m[1] < 8) return null;
    const at = (x) => [].slice.call(c.getContext('2d').getImageData(x, 4, 1, 1).data, 0, 3).map((v) => (v > 170 ? 1 : v < 85 ? 0 : '?')).join('');
    return [at(20), at(60), at(100), at(140), at(180), at(220), at(260), at(300)].join(' ');
  });
  check('and its lines are the bars sent: white, yellow, cyan, green, magenta, red, blue, black',
    await until(async () => (await bars()) === '111 110 011 010 101 100 001 000', 40000), await bars());
  const [picture] = await Promise.all([A.waitForEvent('download'), A.click('#sstvSave')]);
  const png = require('fs').readFileSync(await picture.path());
  check('Save picture downloads it as a PNG named for where it was heard',
    /^listen-21340\.0kHz-sstv-\d{8}-\d{6}Z\.png$/.test(picture.suggestedFilename()) && png.toString('latin1', 1, 4) === 'PNG', picture.suggestedFilename());
  // The pictures before it are kept in a strip, newest first, and a tap on one shows it, through the next one's arrival.
  check('a second picture heard, the one before is kept beside it', await until(async () => (await A.locator('#sstvKept button').count()) >= 2 && !(await A.isHidden('#sstvKept')), 40000), await A.locator('#sstvKept button').count());
  check('the newest is the one shown', (await A.locator('#sstvKept button').first().getAttribute('aria-pressed')) === 'true');
  // Picked and tapped in one step: the next picture's arrival moves every one along.
  const older = await A.evaluate(() => { const b = document.querySelectorAll('#sstvKept button')[1]; b.click(); return b.getAttribute('aria-label'); });
  check('a tap on the older one shows it, done and saying where it was heard',
    await until(async () => (await A.textContent('#sstvNote')).startsWith(older) && / 21340\.0 kHz, \d\d:\d\d UTC$/.test(older), 5000), [older, await A.textContent('#sstvNote')]);
  const count = await A.locator('#sstvKept button').count();
  check('and it stays shown when the next picture begins, the note saying another is arriving',
    await until(async () => (await A.locator('#sstvKept button').count()) > count, 30000) &&
    await until(async () => (await A.textContent('#sstvNote')) === older + ' \u00b7 another is arriving: tap the first below', 15000) &&
    (await A.locator('#sstvKept button[aria-pressed=true]').getAttribute('aria-label')) === older, await A.textContent('#sstvNote'));
  // The one arriving goes on being drawn in its own small picture while the older one is looked at.
  const arriving = () => A.evaluate(() => {
    const b = document.querySelector('#sstvKept button.live'), m = b && /line (\d+) of 256$/.exec(b.getAttribute('aria-label'));
    return m ? +m[1] : -1;
  });
  check('and the one arriving is still drawn, its lines counting up', await until(async () => (await arriving()) >= 1, 20000) &&
    await (async () => { const from = await arriving(); return from >= 1 && await until(async () => { const now = await arriving(); return now > from || (now >= 1 && now < from); }, 15000); })(), await arriving());
  await A.locator('#sstvKept button').first().click();

  // Tuned away, the picture stays to be looked at, and is the last one's: it is no longer being drawn.
  await A.click('#freq');
  await A.fill('#gotoInput', '14,230');
  await A.press('#gotoInput', 'Enter');
  check('tuned away, the picture stays and says where it was lost or heard',
    await until(async () => /^SSTV \u00b7 Martin 2 \u00b7 .*21,?340\.0 kHz, \d\d:\d\d UTC$/.test(await A.textContent('#sstvNote')), 10000) && !(await A.isHidden('#sstv')), await A.textContent('#sstvNote'));

  await A.locator('#groups button', { hasText: 'Utility' }).click();
  await A.locator('#bands button', { hasText: 'CB 11 m' }).click();
  check('CB asks for the first of its two stretches', await until(() => asked.some((b) => /^on 384000 27075000 26960000 27190000 0 usb$/.test(b)), 5000), asked.slice(-3));
  check('and offers the second, to channel 40', (await A.locator('#sections button').allTextContents()).join('|') === 'CB \u00b7 26,960\u201327,190|CB \u00b7 27,180\u201327,410', await A.locator('#sections button').allTextContents());
  await A.locator('#groups button', { hasText: 'Ham' }).click();
  check('Ham goes back to the band it was on', await until(async () => (await pressed('#bands button')).join() === '20 m', 5000), await pressed('#bands button'));

  await A.click('#stop');
  check('Stop tells the station', await until(() => asked[asked.length - 1] === 'off', 5000), asked.slice(-2));
  check('and the station has the radio back', await until(async () => (await st.station()).listen === '0', 5000));

  // The pictures are kept with the browser: opened again, the page has them as the strip alone, one shown at a tap,
  // and Clear lets them all go, there too.
  // Those of eight lines or more: a shorter one is not kept.
  const labels = () => A.evaluate(() => [...document.querySelectorAll('#sstvKept button')].map((b) => b.getAttribute('aria-label')));
  const keptBefore = (await labels()).filter((t) => !/(at line|\u00b7) [0-7]( lines)? \u00b7/.test(t));
  await A.reload();
  await A.waitForSelector('#start');
  check('opened again, the page has the pictures it had, as the strip alone', keptBefore.length >= 2 &&
    await until(async () => (await labels()).join('|') === keptBefore.join('|'), 10000) &&
    (await A.isHidden('#sstvPic')) && !(await A.isHidden('#sstvKept')), [keptBefore, await labels()]);
  await A.locator('#sstvKept button').nth(1).click();
  check('a tap shows one, as it was', await until(async () => (await A.textContent('#sstvNote')) === keptBefore[1] && !(await A.isHidden('#sstvPic')), 5000) &&
    await A.evaluate(() => { const d = document.getElementById('sstvPic').getContext('2d').getImageData(20, 4, 1, 1).data; return d[3] === 255; }), await A.textContent('#sstvNote'));
  await A.click('#sstvClear');
  check('Clear takes them all away, and says so once the browser has let them go', await until(() => A.isHidden('#sstv'), 5000) &&
    await until(async () => (await A.textContent('#status')) === 'Cleared the pictures.', 5000), await A.textContent('#status'));
  await A.reload();
  await A.waitForSelector('#start');
  check('and they are gone when the page is opened again', !(await until(async () => !(await A.isHidden('#sstv')), 3000)));

  // A page whose settings are slow to come: Start cannot be pressed until they are in, since there is nothing
  // to ask for before, and then it starts.
  let settingsIn, slow = false;
  const gate = new Promise((go) => { settingsIn = go; });
  const C = await st.browser('C', { route: async (ctx) => {
    await outside(ctx);
    await ctx.route('**/api/config', async (r) => { if (slow) await gate; await r.continue(); });
  } });
  const askedC = [];
  C.on('request', (r) => { if (new URL(r.url()).pathname === '/api/listen' && r.method() === 'POST') askedC.push(r.postData()); });
  await C.evaluate(() => showView('tools'));
  slow = true;
  await C.click('#toolsListenLink');
  await C.waitForSelector('#start');
  check('before the settings are in, Start cannot be pressed', await C.isDisabled('#start'));
  settingsIn();
  check('and once they are it can', await until(() => C.isEnabled('#start'), 5000));
  await C.click('#start');
  check('and it asks the station for the band', await until(() => askedC.some((b) => /^on \d+ \d+ \d+ \d+ 0 usb$/.test(b)), 5000), askedC);
  check('whose waterfall arrives', await until(async () => (await C.evaluate(() => window.listenDebug())).rows > 0, WAIT));
  await C.click('#stop');
  check('and Stop gives the radio back again', await until(async () => (await st.station()).listen === '0', 5000));
  check('no page raised an error', st.errors.length === 0, st.errors);
});
