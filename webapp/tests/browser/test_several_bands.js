#!/usr/bin/env node
// The radio drawer with more than one band listened to, as an HL2's may be (docs/architecture/webapp.md, Band and
// frequency), in two browsers on one simulated station, the first 320 px wide. The same drawer as one band's: a tap on
// a band with room adds it, asking nothing, and the drawer stays open on a line per band, its name, its chips, its +
// and its TX chip, on one row at 320 px, with no frequency rows; seen in the other browser. 10 m's FT4 is added
// beside its FT8, a receiver each; with no room for another band the unlit bands are dimmed and say why. Call CQ's drop-down calls on any channel, and the radio bar, in the
// other browser too, names the channel on the air as the station does, a QSO tapped on 20 m then sent ahead of the
// CQ. A band turned off ends what was queued there and nothing else. Chips per band: a lit chip's channel goes, an unlit one is added. A band's + adds a channel on
// another frequency beside the others; one the station refuses keeps the box open with the station's reason and a
// Replace for the band's channel in that mode. Tune opens a pick list of the channels that transmit and tunes the one
// picked. A band's TX chip makes it RX only: it leaves both lists, and with one band transmitting the CQ row is CQ FT8
// again and Tune tunes at once. node webapp/tests/test_channels.js holds the model; this holds the wiring.
'use strict';
const { run, check, until, sleep, CYCLE_MS } = require('./harness');

const channels = async (st) => (await st.station()).channels;
const drawerOpen = (p) => p.evaluate(() => document.getElementById('opDrawer').classList.contains('open'));
const bandIdx = (p, n) => p.evaluate((m) => BANDS.filter((b) => b.n === m)[0].i, n);
const bandBtn = async (p, n) => '#opBandGrid .bandbtn[data-i="' + (await bandIdx(p, n)) + '"]';
const lit = (p) => p.evaluate(() => [...document.querySelectorAll('#opBandGrid .bandbtn.on')].map((b) => b.textContent).join(' '));
const dimmed = (p) => p.evaluate(() => [...document.querySelectorAll('#opBandGrid .bandbtn.dim')].map((b) => b.textContent + (b.disabled ? '' : '!')).join(' '));
// Listening to's lines: "40: FT8 7.074*, FT4 7.0475 | 20: ...", a lit chip starred, an RX only band marked.
const lines = (p) => p.evaluate(() => [...document.querySelectorAll('#opListenChips .lsnline')].map((l) => l.dataset.n +
  (l.querySelector('.lsntx').textContent === 'RX only' ? '(rx)' : '') + ': ' +
  [...l.querySelectorAll('.lsnchip')].map((b) => b.querySelector('b').textContent + ' ' + b.querySelector('span').textContent +
    (b.getAttribute('aria-pressed') === 'true' ? '*' : '')).join(', ')).join(' | '));
const line = (n) => '#opListenChips .lsnline[data-n="' + n + '"]';
// Every element in `sel` inside the viewport, and none wider than what holds it.
const inside = (p, sel) => p.evaluate((s) => [...document.querySelectorAll(s + ', ' + s + ' *')].filter((e) => e.offsetParent !== null)
  .every((e) => { const r = e.getBoundingClientRect(); return r.left >= -0.5 && r.right <= window.innerWidth + 0.5 && e.scrollWidth <= e.clientWidth + 1; }), sel);
// Every child of `sel` on one row: each starts above where every other ends.
const oneRow = (p, sel) => p.evaluate((s) => {
  const rs = [...document.querySelector(s).children].map((e) => e.getBoundingClientRect());
  const bottom = Math.min(...rs.map((r) => r.bottom));
  return rs.every((r) => r.top < bottom);
}, sel);
const logged = async (st) => (await (await fetch(st.origin + '/api/log/entries?take=10')).json()).total;
const queued = (p) => p.evaluate(() => Object.keys(queue).map((id) => queue[id].dxcall + '@' + queue[id].dial_hz).join(' '));
const cqButtons = (p) => p.evaluate(() => ['cqCallFt8', 'cqCallFt4', 'cqCallBtn']
  .filter((id) => document.getElementById(id).offsetParent !== null).join(' '));
const menuRows = (p, id) => p.evaluate((s) => [...document.querySelectorAll('#' + s + ' .cqchan')]
  .map((b) => [...b.children].map((x) => x.textContent).join(' ')).join(', '), id);

run(async (st) => {
  // An HL2 streaming, on firmware that transmits, so it is Ready and has Tune.
  await st.put('tries=20\ncq_tries=99\nradio=6\nchannels=FT8@14074\nactive_bands=40 20 15 10\n');
  await st.put('hl2_tx_max_mw=1000\n');
  await st.put('hl2=streaming\n');
  const A = await st.browser('A');
  await A.setViewportSize({ width: 320, height: 640 });
  const B = await st.browser('B');
  for (const p of [A, B]) await p.evaluate(() => { showView('operate'); setDrawerOpen(true); });
  const puts = [];
  const posts = [];
  const alerts = [];
  A.on('dialog', (d) => { alerts.push(d.message()); d.dismiss(); });
  A.on('request', (r) => {
    const path = new URL(r.url()).pathname;
    if (path === '/api/config' && r.method() === 'PUT') puts.push(r.postData().trim());
    if ((path === '/api/cq' || path === '/api/radio/tune') && r.method() === 'POST') posts.push(path + ' ' + r.postData());
  });

  // One band on an HL2: the same drawer a QMX has.
  check('an HL2 on one band has the band chips and its two chips', await until(async () => (await lit(A)) === '20m', 5000)
    && (await A.isVisible('#opListenChips .lsnchip[data-mode=FT4]')) && !(await lines(A)), [await lit(A), await lines(A)]);
  check('and a frequency row', await A.isVisible('#opFreqRow'));

  // A band with room: added, asking nothing, in one write; the drawer stays open on a line per band.
  await A.click(await bandBtn(A, 40));
  check('a tap on 40 m adds it', await until(async () => (await channels(st)) === 'FT8@14074 FT8@7074', 5000), await channels(st));
  check('asking nothing, in one write', puts.length === 1 && puts[0] === 'channels=FT8@14074 FT8@7074' && !(await A.isVisible('#askSheet')), puts);
  check('the drawer stays open, both bands lit', (await drawerOpen(A)) && await until(async () => (await lit(A)) === '40m 20m', 3000), await lit(A));
  check('a line per band, its chips', await until(async () => (await lines(A)) === '40: FT8 7.074*, FT4 7.0475 | 20: FT8 14.074*, FT4 14.080', 3000),
    await lines(A));
  check('each with its + and its TX chip, lit', (await A.isVisible(line(40) + ' .lsnplus')) && (await A.textContent(line(20) + ' .lsntx')) === 'TX'
    && (await A.getAttribute(line(20) + ' .lsntx', 'aria-pressed')) === 'true');
  check('a line on one row at 320 px', (await oneRow(A, line(40))) && (await oneRow(A, line(20))));
  check('and no frequency rows', !(await A.isVisible('#opFreqRow')) && !(await A.isVisible('#opFt4FreqRow')));
  check('the drawer is inside the screen at 320 px', await inside(A, '#opDrawer'));
  await B.evaluate(() => ConfigUi.loadConfig());
  check('the other browser shows both', await until(async () => (await lines(B)) === '40: FT8 7.074*, FT4 7.0475 | 20: FT8 14.074*, FT4 14.080', 5000),
    await lines(B));

  // A chip per band: 20 m's FT4 added beside its FT8.
  await A.click(line(20) + ' .lsnchip[data-mode=FT4]');
  check("20 m's FT4 chip adds it", await until(async () => (await channels(st)) === 'FT8@14074 FT4@14080 FT8@7074', 5000), await channels(st));

  // Three channels on two of an HL2's three receivers: there is room for a third band, so nothing is dimmed.
  await sleep(500);
  check('room for a third band: 15 m and 10 m are not dimmed', (await dimmed(A)) === '', await dimmed(A));

  // Two bands that transmit: Call CQ's drop-down calls on any. A CQ on 40 m, and a QSO on 20 m from a decode. The
  // script's own QSO (host_mock/test_qso.json, on 20 m FT8) is over first, logged and gone from the queue, so the CQ
  // goes out at its next slot and a tap on the script's station queues a QSO rather than finding one in progress.
  check("the script's QSO is logged and over", await until(async () => (await logged(st)) === 1 && (await queued(A)) === '', 30000),
    [await logged(st), await queued(A)]);
  await A.evaluate(() => setDrawerOpen(false));
  check('two bands: Call CQ, not the per-mode buttons', await until(async () => (await cqButtons(A)) === 'cqCallBtn', 3000), await cqButtons(A));
  await A.click('#cqCallBtn');
  await A.waitForSelector('#cqCallSheet.open');
  check('the drop-down lists each channel, in band order', (await menuRows(A, 'cqCallRows')) === '40m FT8 7.074, 20m FT8 14.074, 20m FT4 14.080',
    await menuRows(A, 'cqCallRows'));
  await A.click('#cqCallRows .cqchan:nth-child(1)');
  check('40 m FT8 posts its channel', await until(() => posts.includes('/api/cq FT8 7074000'), 3000), posts);
  check('and the CQ is queued there', await until(async () => /CQ@7074000/.test(await queued(A)), 5000), await queued(A));
  // On the air, the bar names the channel the station names, in the other browser too: no page works it out.
  check('the other browser\'s bar names 40 m FT8 while the CQ is sent', await until(async () =>
    (await B.textContent('#rbMain')) === '40m \u00b7 FT8 7.074 MHz', CYCLE_MS), await B.textContent('#rbMain'));
  // A tap on a CQ the script decoded on 20 m. A QSO opens with a few tries (AUTOSEQ_OPENING_TRIES), a few seconds
  // here, so it is given the most, as the queue's tries control can, to outlast the steps that need it.
  const reply = await A.evaluate(async () => {
    const d = [].concat(...decodeSlots).filter((x) => x.id && x.cq && Math.round(x.fq) === 14074).pop();
    if (!d) return 'no CQ decoded on 20 m';
    const r = await MicroFT8Pairing.authFetch('/api/queue/reply', { method: 'POST', body: String(d.id) });
    return r.ok ? '' : await r.text();
  });
  check('a tap on a 20 m CQ queues a QSO', reply === '' && await until(async () => /(^| )N6HAN@14074000/.test(await queued(A)), 5000),
    [reply, await queued(A)]);
  const tries = await A.evaluate(async () => {
    const id = Object.keys(queue).filter((k) => queue[k].dial_hz === 14074000)[0];
    const r = await MicroFT8Pairing.authFetch('/api/queue/tries', { method: 'POST', body: id + ' 20' });
    return r.ok ? '' : await r.text();
  });
  check('given 20 tries', tries === '', tries);
  // The QSO, tapped, goes ahead of the CQ and is sent each period from the next, so the CQ is no longer on the air.
  check('the other browser\'s bar names 20 m FT8 while the QSO is sent', await until(async () =>
    (await B.textContent('#rbMain')) === '20m \u00b7 FT8 14.074 MHz', CYCLE_MS), await B.textContent('#rbMain'));

  // 40 m turned off: asks, naming the CQ there and nothing on 20 m, and ends only it. The CQ's last transmission
  // may still be on the air on 40 m when the QSO is queued, and the sheet would then say it stops that too.
  check('nothing is on the air on 40 m', await until(() => A.evaluate(() => {
    const air = onAirChannel();
    return !air || air.dial_hz !== 7074000;
  }), 20000));
  await A.evaluate(() => setDrawerOpen(true));
  await A.click(await bandBtn(A, 40));
  check('turning 40 m off asks first', await until(() => A.isVisible('#askSheet'), 3000)
    && (await A.textContent('#askTitle')) === 'Turn 40m off?' && (await A.textContent('#askText')) === 'This ends your CQ.',
    [await A.textContent('#askTitle'), await A.textContent('#askText')]);
  await A.click('#askOk');
  check('the list loses 40 m', await until(async () => (await channels(st)) === 'FT8@14074 FT4@14080', 5000), await channels(st));
  check('the CQ is gone and the 20 m QSO stays', await until(async () => !/CQ@/.test(await queued(A)), 5000)
    && /@14074000/.test(await queued(A)), await queued(A));
  check('the drawer stays open', await drawerOpen(A));
  check('one band again: its chips and frequency rows, nothing dimmed', await until(async () => !(await lines(A)) && (await A.isVisible('#opFreqRow'))
    && !(await dimmed(A)), 3000), [await lines(A), await dimmed(A)]);

  // 10 m beside 20 m, and FT4 beside FT8 on it: 10 m's two dials are 106 kHz apart, so each has a receiver, and
  // with 20 m's pair on one that is all three. Then no band has room: the unlit ones are dimmed, and one line says why.
  await A.click(await bandBtn(A, 10));
  check('a tap on 10 m adds it', await until(async () => (await channels(st)) === 'FT8@14074 FT4@14080 FT8@28074', 5000), await channels(st));
  check('with its FT4 chip unlit', await until(async () => (await lines(A)) === '20: FT8 14.074*, FT4 14.080* | 10: FT8 28.074*, FT4 28.180', 3000),
    await lines(A));
  await A.click(line(10) + ' .lsnchip[data-mode=FT4]');
  check("10 m's FT4 chip adds it beside FT8", await until(async () => (await channels(st)) === 'FT8@14074 FT4@14080 FT8@28074 FT4@28180', 5000),
    await channels(st));
  check('both lit, in the other browser too', await until(async () => (await lines(A)) === '20: FT8 14.074*, FT4 14.080* | 10: FT8 28.074*, FT4 28.180*', 3000)
    && await until(async () => (await lines(B)) === '20: FT8 14.074*, FT4 14.080* | 10: FT8 28.074*, FT4 28.180*', 5000), [await lines(A), await lines(B)]);
  check('no room for another band: 40 m and 15 m dimmed, and disabled', await until(async () => (await dimmed(A)) === '40m 15m', 3000), await dimmed(A));
  check('with why under the grid', (await A.textContent('#opBandWhy')) === 'The station has no room for another band: turn a band off to add one.',
    await A.textContent('#opBandWhy'));
  await A.click(await bandBtn(A, 10));
  if (await A.isVisible('#askSheet')) await A.click('#askOk');
  check('10 m turned off: 20 m alone again', await until(async () => (await channels(st)) === 'FT8@14074 FT4@14080', 5000)
    && await until(async () => !(await lines(A)) && !(await dimmed(A)), 3000), [await channels(st), await lines(A), await dimmed(A)]);

  // Back to two bands, and a lit chip's channel goes, the band with its last.
  await st.put('channels=FT8@14074 FT4@14080 FT8@7074\n');
  for (const p of [A, B]) await p.evaluate(() => ConfigUi.loadConfig());
  await until(async () => (await lines(A)) === '40: FT8 7.074*, FT4 7.0475 | 20: FT8 14.074*, FT4 14.080*', 5000);
  await A.click(line(20) + ' .lsnchip[data-mode=FT4]');
  check("20 m's lit FT4 chip drops it", await until(async () => (await channels(st)) === 'FT8@14074 FT8@7074', 5000), await channels(st));

  // A band's +: a box under its line, adding a channel beside what is there.
  await A.click(line(20) + ' .lsnplus');
  check("20 m's + opens its box under its line, in focus", await until(() => A.isVisible('#opPlusBox'), 2000)
    && await until(() => A.evaluate(() => document.getElementById('opPlusBox').previousElementSibling.dataset.n === '20'
      && document.activeElement === document.getElementById('opPlusInput')), 2000),
    await A.evaluate(() => [document.getElementById('opPlusBox').previousElementSibling.outerHTML.slice(0, 80), document.activeElement.id]));
  check('the box is inside the screen at 320 px', await inside(A, '#opPlusBox'));
  check('with no note and no Replace before Set', (await A.textContent('#opPlusNote')) === '' && !(await A.isVisible('#opPlusReplace')));
  await A.click('#opPlusFT4');
  await A.fill('#opPlusInput', '7.050');
  await A.click('#opPlusSet');
  check('a frequency on another band is refused', await until(() => alerts.length === 1, 3000) && alerts[0] === '7.050 MHz is on 40m, not 20m.', alerts);
  await A.fill('#opPlusInput', '14.082');
  await A.keyboard.press('Enter');
  check('FT4 at 14.082 is added on 20 m', await until(async () => (await channels(st)) === 'FT8@14074 FT4@14082 FT8@7074', 5000), await channels(st));
  check('the box closes and the drawer stays open', await until(async () => !(await A.isVisible('#opPlusBox')), 3000) && await drawerOpen(A));
  await A.evaluate(() => setDrawerOpen(true));
  check('its chip reads its frequency, lit, beside the standard FT4 chip', await until(async () =>
    (await lines(A)) === '40: FT8 7.074*, FT4 7.0475 | 20: FT8 14.074*, FT4 14.080, FT4 14.082*', 3000), await lines(A));
  // An FT8 too near the one on 20 m: tried beside it, and the station's refusal shown in the box, in its words.
  puts.length = 0;
  await A.click(line(20) + ' .lsnplus');
  await A.fill('#opPlusInput', '14.076');
  await A.keyboard.press('Enter');
  check('a second FT8 is tried beside the first', await until(() => puts.includes('channels=FT8@14074 FT8@14076 FT4@14082 FT8@7074'), 3000), puts);
  check("the box stays open with the station's reason", await until(async () =>
    (await A.textContent('#opPlusNote')) === 'Two FT8 channels on 20m are at least 3 kHz apart', 5000)
    && (await A.isVisible('#opPlusBox')) && alerts.length === 1, [await A.textContent('#opPlusNote'), alerts]);
  check('and offers to replace the FT8 there', (await A.isVisible('#opPlusReplace')) && (await A.textContent('#opPlusReplace')) === 'Replace FT8 14.074',
    await A.textContent('#opPlusReplace'));
  check('inside the screen at 320 px', await inside(A, '#opPlusBox'));
  check('the list unchanged', (await channels(st)) === 'FT8@14074 FT4@14082 FT8@7074');
  await A.click('#opPlusReplace');
  // The QSO queued on 20 m FT8 earlier, given its 20 tries, is on the channel replaced: that asks first. It is sent each
  // period, so the question may also say it stops the transmission, by when the tap lands in the period: both are right.
  check('replacing the channel the 20 m QSO is on asks first', await until(() => A.isVisible('#askSheet'), 3000)
    && /^This ends your QSO with N6HAN( and stops the transmission on the air)?\.$/.test(await A.textContent('#askText')),
    await A.textContent('#askText'));
  await A.click('#askOk');
  check('Replace puts FT8 14.076 in its place', await until(async () => (await channels(st)) === 'FT8@14076 FT4@14082 FT8@7074', 5000), await channels(st));
  check('and closes the box, the drawer still open', await until(async () => !(await A.isVisible('#opPlusBox')), 3000) && await drawerOpen(A));
  await A.evaluate(() => setDrawerOpen(true));
  // A second FT8 far enough from the first is a channel beside it, with its own chip, which turns it off.
  await A.click(line(20) + ' .lsnplus');
  await A.fill('#opPlusInput', '14.090');
  await A.keyboard.press('Enter');
  check('a second FT8 is added beside the first', await until(async () => (await channels(st)) === 'FT8@14076 FT8@14090 FT4@14082 FT8@7074', 5000), await channels(st));
  check('each has its chip, lit', await until(async () => /FT8 14\.076\*.*FT8 14\.090\*/.test((await lines(A)).split(' | ')[1]), 3000), await lines(A));
  await A.evaluate(() => setDrawerOpen(true));
  await A.click(line(20) + ' .lsnplus');
  check('the line inside the screen at 320 px', await inside(A, line(20)));
  await A.click('#opPlusCancel');
  await A.locator(line(20) + ' button', { hasText: '14.090' }).click();
  check('its chip turns it off, and only it', await until(async () => (await channels(st)) === 'FT8@14076 FT4@14082 FT8@7074', 5000), await channels(st));
  await A.evaluate(() => setDrawerOpen(true));
  await A.click(line(40) + ' .lsnplus');
  await A.click('#opPlusCancel');
  check('Cancel closes the box, writing nothing', !(await A.isVisible('#opPlusBox')) && (await channels(st)) === 'FT8@14076 FT4@14082 FT8@7074');

  // Tune: a pick list of the channels that transmit, the one picked tuned; Tune: On stops it.
  check('Tune is on Ready\'s line', await until(() => A.isVisible('#opRadioMore #opTune'), 5000));
  await A.click('#opTune');
  check('Tune opens a pick list', await until(() => A.isVisible('#tuneSheet.open'), 3000)
    && (await menuRows(A, 'tuneRows')) === '40m FT8 7.074, 20m FT8 14.076, 20m FT4 14.082', await menuRows(A, 'tuneRows'));
  check('inside the screen at 320 px', await inside(A, '#tuneSheet .dvpcard'));
  await A.click('#tuneRows .cqchan:nth-child(3)');
  check('a row tunes its channel', await until(() => posts.includes('/api/radio/tune 1 14082000'), 3000) && !(await A.isVisible('#tuneSheet')), posts);
  check('Tune reads On', await until(async () => (await A.textContent('#opTune')) === 'Tune: On', 5000), await A.textContent('#opTune'));
  await A.click('#opTune');
  check('Tune: On stops it, no list', await until(async () => posts.includes('/api/radio/tune 0') && (await st.station()).tune === '0', 3000)
    && !(await A.isVisible('#tuneSheet')), posts);

  // 40 m RX only, by its line's TX chip: it leaves both lists, one band transmits, and Tune tunes there at once.
  await A.click(line(40) + ' .lsntx');
  check('40 m RX only writes rx_only_bands', await until(async () => (await st.station()).rx_only_bands === '40', 5000),
    (await st.station()).rx_only_bands);
  check('its chip reads RX only, unlit, with the note', await until(async () => (await A.textContent(line(40) + ' .lsntx')) === 'RX only', 3000)
    && (await A.getAttribute(line(40) + ' .lsntx', 'aria-pressed')) === 'false'
    && (await A.textContent(line(40) + ' + .lsnrx')) === 'Listened to and never keyed: a tap on a 40m decode is refused.');
  check('its line still one row at 320 px', await oneRow(A, line(40)));
  posts.length = 0;
  await A.click('#opTune');
  check('one band transmits: Tune tunes its first channel at once', await until(() => posts.includes('/api/radio/tune 1 14076000'), 3000)
    && !(await A.isVisible('#tuneSheet')), posts);
  await A.click('#opTune');
  await until(async () => (await st.station()).tune === '0', 3000);
  await A.evaluate(() => setDrawerOpen(false));
  check('and the CQ row is CQ FT8 and CQ FT4, no Call CQ', await until(async () => (await cqButtons(A)) === 'cqCallFt8 cqCallFt4', 3000), await cqButtons(A));
  await A.evaluate(() => setDrawerOpen(true));
  await A.click(line(40) + ' .lsntx');
  check('TX again asks nothing', await until(async () => (await st.station()).rx_only_bands === '', 5000) && !(await A.isVisible('#askSheet')),
    (await st.station()).rx_only_bands);
  await sleep(200);
});
