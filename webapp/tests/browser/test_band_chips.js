#!/usr/bin/env node
// The radio drawer with one band listened to, a QMX's always (docs/architecture/webapp.md, Band and frequency), in two
// browsers on one simulated station, the first 320 px wide: the drawer as it was before the list held several bands,
// and the band's + after its chips. FT4's chip adds FT4 beside FT8 in one write, and the CQ row then has CQ FT8 and
// CQ FT4 and never Call CQ. A tap on another band changes band in one write, carrying FT8 and FT4 across to its
// standard dials where the station's band_alone says it takes both there (40 m), FT8 alone where it says one (15 m),
// and leaves the drawer open, seen lit in the other browser. FT8's chip drops FT8; on 15 m FT4's takes FT8's place and says
// why. FT8's frequency row's + moves it 1 kHz with the drawer open, and a frequency on another band asks "Change band
// to 20m?". The one Tune on Ready's line posts the radio's channel, and the other browser marks that chip alone. No
// band is dimmed, no TX chip is shown. A second FT8, 14.090, puts the radio's dial on 14.084, no channel's: Ready and the
// drawer say so in both browsers, Call CQ calls on it, and the note goes with it. node webapp/tests/test_channels.js holds the model; this holds the wiring.
'use strict';
const { run, check, until, CYCLE_MS } = require('./harness');

const lit = (p) => p.evaluate(() => [...document.querySelectorAll('#opBandGrid .bandbtn.on')].map((b) => b.textContent).join(' '));
const chips = (p) => p.evaluate(() => [...document.querySelectorAll('#opListenChips .lsnchip')]
  .map((b) => b.textContent + (b.getAttribute('aria-pressed') === 'true' ? '*' : '')).join(', '));
const channels = async (st) => (await st.station()).channels;
const drawerOpen = (p) => p.evaluate(() => document.getElementById('opDrawer').classList.contains('open'));
const bandIdx = (p, n) => p.evaluate((m) => BANDS.filter((b) => b.n === m)[0].i, n);
const tapBand = async (p, n) => p.click('#opBandGrid .bandbtn[data-i="' + (await bandIdx(p, n)) + '"]');
// Every element in `sel` inside the viewport, and none wider than what holds it.
const inside = (p, sel) => p.evaluate((s) => [...document.querySelectorAll(s + ', ' + s + ' *')].filter((e) => e.offsetParent !== null)
  .every((e) => { const r = e.getBoundingClientRect(); return r.left >= -0.5 && r.right <= window.innerWidth + 0.5 && e.scrollWidth <= e.clientWidth + 1; }), sel);
// A change that ends something queued asks first; the simulated station may have its scripted QSO queued.
const okIfAsked = async (p) => { if (await until(() => p.isVisible('#askSheet'), 1000)) await p.click('#askOk'); };
const cqButtons = (p) => p.evaluate(() => ['cqCallFt8', 'cqCallFt4', 'cqCallBtn']
  .filter((id) => document.getElementById(id).offsetParent !== null).join(' '));
// One band's drawer shows none of several bands' controls: its + is its one addition.
const noSeveral = (p) => p.evaluate(() => !document.querySelector('#opListenChips .lsnline, #opListenChips .lsntx, #opBandGrid .bandbtn.dim')
  && document.getElementById('opBandWhy').hidden);
// The chips marked as the channel Tune is on.
const tuned = (p) => p.evaluate(() => [...document.querySelectorAll('#opListenChips .lsnchip.tune')]
  .map((b) => b.dataset.mode + '@' + b.dataset.khz).join(' '));

run(async (st) => {
  await st.put('tries=20\ncq_tries=99\n');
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

  // One band: the band chips, its two channels as chips, a frequency row; nothing of several bands'.
  check('a QMX starts on 20 m FT8', (await lit(A)) === '20m' && (await chips(A)) === 'FT814.074 MHz*, FT414.080 MHz',
    [await lit(A), await chips(A)]);
  check("FT8's frequency row, and not FT4's", (await A.isVisible('#opFreqRow')) && !(await A.isVisible('#opFt4FreqRow')));
  check('its + after the chips, and no band dimmed, no band lines, no TX chip', await noSeveral(A)
    && await A.isVisible('#opListenChips .lsnplus'));
  check('the drawer is inside the screen at 320 px', await inside(A, '#opDrawer'));

  // FT4's chip: FT4 added beside FT8, asking nothing, in one write of the list.
  await A.click('#opListenChips .lsnchip[data-mode=FT4]');
  check("FT4's chip adds it", await until(async () => (await channels(st)) === 'FT8@14074 FT4@14080', 5000), await channels(st));
  check('in one write, asking nothing', puts.length === 1 && puts[0] === 'channels=FT8@14074 FT4@14080'
    && !(await A.isVisible('#askSheet')), puts);
  check('both chips pressed, and a row for each', await until(async () => (await chips(A)) === 'FT814.074 MHz*, FT414.080 MHz*', 3000)
    && (await A.isVisible('#opFt4FreqRow')), await chips(A));
  await A.evaluate(() => setDrawerOpen(false));
  check('the CQ row has CQ FT8 and CQ FT4, and no Call CQ', await until(async () => (await cqButtons(A)) === 'cqCallFt8 cqCallFt4', 3000),
    await cqButtons(A));
  await A.click('#cqCallFt4');
  check('CQ FT4 posts FT4 and its dial', await until(() => posts.includes('/api/cq FT4 14080000'), 3000), posts);
  await A.evaluate(() => setDrawerOpen(true));

  // A band chip: another band, FT8 and FT4 carried to its standard dials, and the drawer stays open.
  puts.length = 0;
  await tapBand(A, 40);
  await okIfAsked(A);
  check('a tap on 40 m changes band, carrying FT4 across', await until(async () => (await channels(st)) === 'FT8@7074 FT4@7047.5', 5000),
    await channels(st));
  check('in one write of the list', puts.length === 1 && puts[0] === 'channels=FT8@7074 FT4@7047.5', puts);
  check('and the drawer stays open', await drawerOpen(A));
  await B.evaluate(() => ConfigUi.loadConfig());
  check('the other browser lights 40 m, both chips', await until(async () => (await lit(B)) === '40m'
    && (await chips(B)) === 'FT87.074 MHz*, FT47.0475 MHz*', 5000), [await lit(B), await chips(B)]);

  // FT8's chip drops FT8; ending what was on it asks first.
  await A.evaluate(() => setDrawerOpen(true));
  await A.click('#opListenChips .lsnchip[data-mode=FT8]');
  await okIfAsked(A);
  check("FT8's chip drops it", await until(async () => (await channels(st)) === 'FT4@7047.5', 5000), await channels(st));
  await A.evaluate(() => setDrawerOpen(false));
  check('one mode: CQ FT4 alone', await until(async () => /^(cqCallFt4)?$/.test(await cqButtons(A)), 3000) &&
    !/cqCallBtn|cqCallFt8/.test(await cqButtons(A)), await cqButtons(A));
  await A.evaluate(() => setDrawerOpen(true));
  await A.click('#opListenChips .lsnchip[data-mode=FT8]');
  check("FT8's chip adds it back", await until(async () => (await channels(st)) === 'FT8@7074 FT4@7047.5', 5000), await channels(st));

  // 15 m, where the station's band_alone says it takes one of FT8 and FT4 there: FT8 alone, in one write.
  puts.length = 0;
  await until(async () => (await chips(A)) === 'FT87.074 MHz*, FT47.0475 MHz*', 3000);
  check('the station says it takes one on 15 m alone', /(^| )15:1( |$)/.test(await A.evaluate(() => lastCfg.band_alone)),
    await A.evaluate(() => lastCfg.band_alone));
  await tapBand(A, 15);
  await okIfAsked(A);
  check('a tap on 15 m with both on lands on FT8 alone', await until(async () => (await channels(st)) === 'FT8@21074', 5000),
    await channels(st));
  check('in one write, nothing refused', puts.length === 1 && puts[0] === 'channels=FT8@21074', puts);
  check('with no dialog, and the drawer still open', alerts.length === 0 && await drawerOpen(A), alerts);
  await A.evaluate(() => setDrawerOpen(true));
  check('the note says the radio hears one at a time', await until(async () =>
    (await A.textContent('#opListenNote')) === 'On 15m the radio hears one channel at a time.', 3000), await A.textContent('#opListenNote'));
  await A.click('#opListenChips .lsnchip[data-mode=FT4]');
  await okIfAsked(A);
  check("FT4's chip takes FT8's place", await until(async () => (await channels(st)) === 'FT4@21140', 5000), await channels(st));
  check('and says why and where the dial goes', (await A.textContent('#opListenNote')) ===
    'On 15m FT8 and FT4 are 66 kHz apart, and the radio hears one at a time: FT4 replaces FT8, and the dial moves to 21.140 MHz.',
    await A.textContent('#opListenNote'));
  await A.click('#opListenChips .lsnchip[data-mode=FT4]');
  check('the last channel stays, and the note says so', await until(async () =>
    (await A.textContent('#opListenNote')) === 'The station listens to at least one channel.', 3000) && (await channels(st)) === 'FT4@21140',
    await A.textContent('#opListenNote'));

  // The frequency row: + moves FT8 1 kHz, the drawer open; a frequency on another band is a band change, asked first.
  await st.put('channels=FT8@7074\n');
  await A.evaluate(() => ConfigUi.loadConfig());
  await until(async () => (await lit(A)) === '40m', 5000);
  await A.click('#opFreqUp');
  await okIfAsked(A);
  check('+ moves FT8 1 kHz', await until(async () => (await channels(st)) === 'FT8@7075', 5000), await channels(st));
  check('the drawer stays open, the field following', (await drawerOpen(A)) && await until(async () => (await A.inputValue('#opFreqInput')) === '7.075', 3000),
    await A.inputValue('#opFreqInput'));
  await A.fill('#opFreqInput', '14.074');
  await A.click('#opFreqSet');
  check('a frequency on 20 m asks to change band', await until(() => A.isVisible('#askSheet'), 3000)
    && (await A.textContent('#askTitle')) === 'Change band to 20m?', await A.textContent('#askTitle'));
  await A.click('#askOk');
  check('and changes band to it', await until(async () => (await channels(st)) === 'FT8@14074', 5000), await channels(st));
  check('the drawer still open', await drawerOpen(A));

  // The one Tune, on Ready's line: a carrier on the radio's channel, no pick list.
  await A.evaluate(() => setDrawerOpen(true));
  check('Tune is on Ready\'s line', await until(() => A.isVisible('#opRadioMore #opTune'), 5000)
    && (await A.textContent('#opTune')) === 'Tune: Off', await A.textContent('#opTune'));
  await A.click('#opTune');
  check("Tune posts 1 and the radio's channel's dial", await until(() => posts.includes('/api/radio/tune 1 14074000'), 3000), posts);
  check('with no pick list', !(await A.isVisible('#tuneSheet')));
  check('and reads Tune: On', await until(async () => (await A.textContent('#opTune')) === 'Tune: On', 5000), await A.textContent('#opTune'));
  // Which channel is tuned is the station's to say: the other browser marks that chip, and no other.
  await A.click('#opListenChips .lsnchip[data-mode=FT4]');
  await until(async () => (await channels(st)) === 'FT8@14074 FT4@14080', 5000);
  await B.evaluate(() => ConfigUi.loadConfig());
  check('the other browser marks Tune on FT8 14.074 alone', await until(async () => (await tuned(B)) === 'FT8@14074', 5000), await tuned(B));
  check('as does this one', await until(async () => (await tuned(A)) === 'FT8@14074', 3000), await tuned(A));
  await A.click('#opTune');
  check('a second tap posts 0', await until(async () => posts.includes('/api/radio/tune 0') && (await st.station()).tune === '0', 3000), posts);
  await B.evaluate(() => ConfigUi.loadConfig());
  check('and no chip is marked', await until(async () => !(await tuned(B)) && !(await tuned(A)), 3000));
  check('still nothing of several bands', await noSeveral(A));
  await A.evaluate(() => setDrawerOpen(false));
  check('a QMX with a channel of each mode has no Call CQ', !(await A.isVisible('#cqCallBtn')));

  // A second FT8 puts the radio's dial between them, on neither: said on Ready's line and in the drawer.
  const sub = (p) => p.textContent('#rbSub');
  const vfo = (p) => p.textContent('#opVfoLine');
  const PLACED = 'VFO 14.084 MHz \u00b7 set there to hear all your channels. You still transmit on the channel you pick.';
  await st.put('channels=FT8@14074 FT4@14080\n');
  await A.evaluate(() => ConfigUi.loadConfig());
  await A.evaluate(() => setDrawerOpen(true));
  check('on a channel, Ready says nothing of the VFO', await until(async () => /QMX ready/.test(await sub(A)), CYCLE_MS)
    && !/VFO/.test(await sub(A)), await sub(A));
  check('and the drawer says where FT4 is heard', await until(async () =>
    /14\.074 MHz \u00b7 the radio\u2019s dial; FT4 is heard 6 kHz above it/.test(await vfo(A)), 5000), await vfo(A));
  await A.click('#opListenChips .lsnplus');
  await A.fill('#opPlusInput', '14.090');
  await A.keyboard.press('Enter');
  check('a second FT8 is added', await until(async () => (await channels(st)) === 'FT8@14074 FT8@14090 FT4@14080', 5000), await channels(st));
  for (const [p, who] of [[A, 'Ready'], [B, "the other browser's Ready"]]) {
    await p.evaluate(() => { setDrawerOpen(false); setDrawerOpen(true); });  // opening asks the radio for its dial
    check(who + ' says where the VFO is', await until(async () => /^\W*QMX ready \u00b7 VFO on 14\.084$/.test(await sub(p)), CYCLE_MS), await sub(p));
    check('and the drawer why', await until(async () => (await vfo(p)) === PLACED, 5000), await vfo(p));
  }
  check('all of it on the line at 320 px', await A.evaluate(() => { const e = document.getElementById('rbSub'); return e.scrollWidth <= e.clientWidth; }));
  check('the drawer inside the screen', await inside(A, '#opDrawer'));
  check('no Retune VFO in Ready and no Use it', await A.evaluate(() => ![...document.querySelectorAll('#opDrawer button')]
    .some((b) => b.offsetParent !== null && /Retune VFO|Use it/.test(b.textContent))));
  await A.evaluate(() => setDrawerOpen(false));
  await A.click('#cqCallBtn');
  await A.locator('.cqchan', { hasText: '14.090' }).first().click();
  check('Call CQ calls on the second', await until(() => posts.includes('/api/cq FT8 14090000'), 3000), posts);
  // On 40 m FT4's dial is too far from 7.090: the note says so, and its chip is refused, both FT8s staying.
  await st.put('channels=FT8@7074 FT8@7090\n');
  await A.evaluate(() => ConfigUi.loadConfig());
  await A.evaluate(() => setDrawerOpen(true));
  check('the note says FT4 does not fit beside two FT8s', await until(async () =>
    (await A.textContent('#opListenNote')) === 'FT4 doesn\u2019t fit beside these on 40m.', 5000), await A.textContent('#opListenNote'));
  puts.length = 0;
  await A.click('#opListenChips .lsnchip[data-mode=FT4]');
  check("its chip asks the station, which refuses in its words", await until(async () =>
    alerts.some((m) => /up to 39 kHz apart/.test(m)), 5000), alerts);
  check('and both FT8s stay', (await channels(st)) === 'FT8@7074 FT8@7090', await channels(st));
  await st.put('channels=FT8@14074 FT4@14080\n');
  await A.evaluate(() => ConfigUi.loadConfig());
  await A.evaluate(() => setDrawerOpen(true));
  check('without it the note goes', await until(async () => /QMX ready/.test(await sub(A)) && !/VFO/.test(await sub(A)), CYCLE_MS), await sub(A));
});
