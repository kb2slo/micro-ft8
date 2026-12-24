#!/usr/bin/env node
// The CQ row as a phone shows it (docs/architecture/webapp.md, The CQ row), 320 px wide, on one simulated
// station: one call button with one mode listened to and two with both, each posting its own mode's channel; with
// channels on two bands one Call CQ instead, its drop-down a row per channel, inside the screen with four, a row
// posting its channel; the row inside the screen before a CQ is queued and after; and the chooser that rises from the CQ's text,
// which changes what the CQ sends from the row, shows in a second browser, takes any other modifier in a box
// of its own, opens the activation's references in a sheet from the links beside CQ POTA and CQ SOTA, and sets the
// grid the CQ carries. Headless Chrome has no on-screen
// keyboard: the panel lifting over one is a field check.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const A = await st.browser('A');
  await A.setViewportSize({ width: 320, height: 568 });
  await A.evaluate(() => showView('operate'));
  const cqPosts = [];
  A.on('request', (r) => {
    if (new URL(r.url()).pathname === '/api/cq' && r.method() === 'POST') cqPosts.push(r.postData());
  });
  // Whether the row and everything shown in it is inside the screen, and nothing in it runs past its edge.
  const fits = () => A.evaluate(() => {
    const row = document.getElementById('opCqRow');
    const r = row.getBoundingClientRect();
    const shown = Array.prototype.filter.call(row.querySelectorAll('button'), (b) => b.offsetParent !== null);
    return r.left >= 0 && r.right <= window.innerWidth && row.scrollWidth <= row.clientWidth
      && shown.every((b) => { const q = b.getBoundingClientRect(); return q.left >= r.left - 0.5 && q.right <= r.right + 0.5; });
  });
  const sendsWidth = () => A.evaluate(() => document.getElementById('cqSendsText').getBoundingClientRect().width);

  // One mode listened to: one button.
  check('FT8 alone: CQ FT8, and no CQ FT4 or Call CQ', (await A.isVisible('#cqCallFt8')) && !(await A.isVisible('#cqCallFt4'))
    && !(await A.isVisible('#cqCallBtn')));
  check('its label is CQ FT8', (await A.textContent('#cqCallFt8')).trim() === 'CQ FT8');
  check('no gear or mode button', await A.evaluate(() => !document.getElementById('cqSettingsBtn') && !document.getElementById('cqModeBtn')));
  check('the row fits at 320 px with one button', await fits());

  // Both: two, and the row still fits.
  await st.put('channels=FT8@14074 FT4@14080\n');
  await A.evaluate(() => ConfigUi.loadConfig());
  check('FT8 and FT4: CQ FT8 and CQ FT4', await until(async () => (await A.isVisible('#cqCallFt8')) && (await A.isVisible('#cqCallFt4')), 5000));
  check('the row fits at 320 px with two buttons', await fits());
  check('and still shows the start of what the CQ sends', (await sendsWidth()) >= 60, await sendsWidth());

  // Four channels on two bands (as an HL2 holds them): one button, Call CQ, and the row still fits.
  await st.put('radio=6\nchannels=FT8@14074 FT4@14080 FT8@7074 FT4@7047.5\n');
  await A.evaluate(() => ConfigUi.loadConfig());
  check('two bands: Call CQ, and not the per-mode buttons', await until(async () => (await A.isVisible('#cqCallBtn'))
    && !(await A.isVisible('#cqCallFt8')) && !(await A.isVisible('#cqCallFt4')), 5000));
  check('its label is Call CQ ▴', (await A.textContent('#cqCallBtn')).trim() === 'Call CQ \u25b4', await A.textContent('#cqCallBtn'));
  check('the row fits at 320 px with four channels', await fits());
  check('and still shows the start of what the CQ sends', (await sendsWidth()) >= 60, await sendsWidth());

  // Its drop-down: a row per channel the station may call on, inside the screen above the row.
  await A.click('#cqCallBtn');
  await A.waitForSelector('#cqCallSheet.open');
  const chanRows = () => A.evaluate(() => [...document.querySelectorAll('#cqCallRows .cqchan')]
    .map((b) => [...b.children].map((x) => x.textContent).join(' ')).join(', '));
  check('the drop-down has a row per channel, in band order',
    (await chanRows()) === '40m FT8 7.074, 40m FT4 7.0475, 20m FT8 14.074, 20m FT4 14.080', await chanRows());
  const callPlaced = () => A.evaluate(() => {
    const card = document.querySelector('#cqCallSheet .dvpcard').getBoundingClientRect();
    const row = document.getElementById('opCqRow').getBoundingClientRect();
    const rows = [...document.querySelectorAll('#cqCallRows .cqchan')].map((b) => b.getBoundingClientRect());
    return { cardTop: card.top, cardBottom: card.bottom, cardLeft: card.left, cardRight: card.right, rowTop: row.top, w: window.innerWidth,
             rowsIn: rows.every((r) => r.left >= card.left - 0.5 && r.right <= card.right + 0.5) };
  });
  check('above the row and inside the screen at 320 px',
    await until(async () => { const p = await callPlaced(); return p.cardBottom <= p.rowTop && p.cardTop >= 0 && p.cardLeft >= 0
      && p.cardRight <= p.w && p.rowsIn; }, 2000), await callPlaced());
  await A.click('#cqCallRows .cqchan:first-child');
  check('a row posts its channel', await until(() => cqPosts.length === 1, 3000) && cqPosts[0] === 'FT8 7074000', cqPosts);
  check('and the drop-down closes', await until(async () => !(await A.isVisible('#cqCallSheet')), 2000));
  check('the CQ is queued: no Call CQ', await until(() => A.isVisible('#cqCancelBtn'), 20000) && !(await A.isVisible('#cqCallBtn')));
  await A.click('#cqCancelBtn');
  await until(async () => !(await A.isVisible('#cqCancelBtn')), 10000);
  await st.put('radio=2\nchannels=FT8@14074 FT4@14080\n');
  await A.evaluate(() => ConfigUi.loadConfig());
  await until(async () => (await A.isVisible('#cqCallFt4')), 5000);

  // The chooser rises from the CQ's text, above the row.
  await A.click('#cqSendsBtn');
  await A.waitForSelector('#cqSendsSheet.open');
  // Read once it has finished rising (it eases up over 0.15 s).
  const placed = () => A.evaluate(() => {
    const card = document.querySelector('#cqSendsSheet .dvpcard').getBoundingClientRect();
    const row = document.getElementById('opCqRow').getBoundingClientRect();
    return { cardTop: card.top, cardBottom: card.bottom, cardLeft: card.left, cardRight: card.right, rowTop: row.top, w: window.innerWidth };
  });
  const above = (p) => p.cardBottom <= p.rowTop && p.cardTop >= 0 && p.cardLeft >= 0 && p.cardRight <= p.w;
  check('the chooser is above the row, inside the screen', await until(async () => above(await placed()), 2000), await placed());
  const ticked = () => A.evaluate(() => Array.prototype.map.call(
    document.querySelectorAll('#cqSendsSheet .dvfopt[aria-checked=true]'), (b) => b.dataset.mod));
  check('a plain CQ is the one marked', (await ticked()).join() === '', await ticked());

  // A choice writes the Station key, and the row says what the CQ now sends.
  await A.click('#cqSendsSheet [data-mod=POTA]');
  await A.waitForSelector('#cqSendsSheet', { state: 'hidden' });
  check('the station holds cq_mod=POTA', await until(async () => (await st.station()).cq_mod === 'POTA', 5000), (await st.station()).cq_mod);
  check('the row reads CQ POTA', await until(async () => /^CQ POTA /.test(await A.textContent('#cqSendsText')), 5000),
    await A.textContent('#cqSendsText'));
  check('the row still fits', await fits());

  // A second browser shows it, on the row and on Settings › Station.
  const B = await st.browser('B');
  check("B's row reads CQ POTA", /^CQ POTA /.test(await B.textContent('#cqSendsText')), await B.textContent('#cqSendsText'));
  await B.settings('station');
  check("B's Type reads CQ POTA", (await B.inputValue('#cq_mod_sel')) === 'POTA');

  // Open again: POTA is marked. A tap outside closes it unchanged.
  await A.click('#cqSendsBtn');
  await A.waitForSelector('#cqSendsSheet.open');
  check('POTA is the one marked', (await ticked()).join() === 'POTA', await ticked());
  await A.click('#cqSendsSheet .dvpback', { position: { x: 5, y: 5 } });
  await A.waitForSelector('#cqSendsSheet', { state: 'hidden' });
  check('a tap outside changes nothing', (await st.station()).cq_mod === 'POTA');

  // Each button calls on its own mode's channel. An FT4 CQ queued is ended before CQ FT8 is tapped.
  await A.click('#cqCallFt4');
  check('CQ FT4 posts FT4 and its dial', await until(() => cqPosts.length === 2, 3000) && cqPosts[1] === 'FT4 14080000', cqPosts);
  if (await until(() => A.isVisible('#cqCancelBtn'), 20000)) {
    check('queued, the status line names FT4\'s channel', /^FT4 14\.080 · /.test(await A.textContent('#cqStatusLine')), await A.textContent('#cqStatusLine'));
    await A.click('#cqCancelBtn');
    await until(async () => (await A.isVisible('#cqCallFt8')), 10000);
  }
  await A.click('#cqCallFt8');
  check('CQ FT8 posts FT8 and its dial', await until(() => cqPosts.length === 3, 3000) && cqPosts[2] === 'FT8 14074000', cqPosts);

  // Once queued: no call button, the CQ's own controls, and the row still fits.
  const queued = await until(() => A.isVisible('#cqCancelBtn'), 20000);
  check('the CQ is queued: its parity, tries and x show', queued && (await A.isVisible('#cqParityBtn')) && (await A.isVisible('#cqTriesBtn')));
  check('and neither call button', !(await A.isVisible('#cqCallFt8')) && !(await A.isVisible('#cqCallFt4')));
  check('the row fits at 320 px with a CQ queued', await fits());
  check('the status line says it is calling', /^FT8 \d+\.\d{3,4} · (Calling|Waits for the queue) · (even|odd)$/.test(await A.textContent('#cqStatusLine')),
    await A.textContent('#cqStatusLine'));

  // Any other modifier is typed in the chooser: Other shows its box and the panel stays.
  await A.click('#cqSendsBtn');
  await A.waitForSelector('#cqSendsSheet.open');
  check('the box is hidden until Other is tapped', !(await A.isVisible('#cqOtherRow')));
  await A.click('#cqSendsSheet [data-mod="*"]');
  check('Other shows its box, in focus, and the panel stays', (await A.isVisible('#cqOtherInput')) && (await A.isVisible('#cqSendsSheet'))
    && await A.evaluate(() => document.activeElement === document.getElementById('cqOtherInput')));
  check('the box and Set are inside the panel at 320 px', await A.evaluate(() => {
    const card = document.querySelector('#cqSendsSheet .dvpcard').getBoundingClientRect();
    return ['cqOtherInput', 'cqOtherSet'].every((id) => {
      const r = document.getElementById(id).getBoundingClientRect();
      return r.left >= card.left && r.right <= card.right && r.width > 40;
    });
  }));
  check('and nothing written yet', (await st.station()).cq_mod === 'POTA');
  // A word a CQ cannot carry is refused, and the box stays.
  await A.fill('#cqOtherInput', 'cq d');
  await A.keyboard.press('Enter');
  check('a bad word is refused with a toast', await until(async () => (await A.toasts()).some((t) => /Not a CQ modifier/.test(t)), 3000), await A.toasts());
  check('the panel and its box stay, the station unchanged', (await A.isVisible('#cqOtherInput')) && (await st.station()).cq_mod === 'POTA');
  await A.fill('#cqOtherInput', 'hi');
  await A.keyboard.press('Enter');
  await A.waitForSelector('#cqSendsSheet', { state: 'hidden' });
  check('a typed modifier is the station\'s, upper-cased', await until(async () => (await st.station()).cq_mod === 'HI', 5000), (await st.station()).cq_mod);
  check('the row reads CQ HI', await until(async () => /^CQ HI /.test(await A.textContent('#cqSendsText')), 5000), await A.textContent('#cqSendsText'));
  await A.click('#cqSendsBtn');
  await A.waitForSelector('#cqSendsSheet.open');
  check("the chooser's last row reads CQ HI, marked, its box hidden again", await A.evaluate(() => {
    const b = document.querySelector('#cqSendsSheet [data-mod="*"]');
    return b.getAttribute('aria-checked') === 'true' && b.querySelector('.dvftext').firstChild.nodeValue === 'CQ HI'
      && document.getElementById('cqOtherRow').hidden;
  }));
  await A.click('#cqSendsSheet [data-mod="*"]');
  check('tapped again, the box holds the word in use', (await A.inputValue('#cqOtherInput')) === 'HI');
  await A.click('#cqOtherSet');
  await A.waitForSelector('#cqSendsSheet', { state: 'hidden' });
  check('Set on the same word closes and changes nothing', (await st.station()).cq_mod === 'HI');

  // The links beside CQ POTA and CQ SOTA open the references in a sheet over Operate.
  await A.click('#cqSendsBtn');
  await A.waitForSelector('#cqSendsSheet.open');
  const links = () => A.evaluate(() => Array.prototype.map.call(document.querySelectorAll('#cqSendsSheet .dvflink'), (a) => a.textContent));
  check('with no reference set, each asks for one', (await links()).join('|') === 'Add a park reference \u203a|Add a summit reference \u203a', await links());
  check('the links are inside the panel at 320 px', await A.evaluate(() => {
    const card = document.querySelector('#cqSendsSheet .dvpcard').getBoundingClientRect();
    return Array.prototype.every.call(document.querySelectorAll('#cqSendsSheet .dvflink'), (a) => {
      const r = a.getBoundingClientRect();
      return r.left >= card.left && r.right <= card.right && a.scrollWidth <= a.clientWidth;
    });
  }));
  await A.click('#cqSendsSheet .dvflink[data-ref=POTA]');
  check('the park link opens the references sheet, over Operate', (await until(() => A.isVisible('#refsSheet'), 3000))
    && (await A.evaluate(() => currentView)) === 'operate' && !(await A.isVisible('#cqSendsSheet')));
  check('its box in focus, with a park for its example', await A.evaluate(() => {
    const box = document.getElementById('refsSheetAdd');
    return document.activeElement === box && box.placeholder === 'US-1234';
  }));
  check('the sheet is inside the screen at 320 px, in its upper half', await A.evaluate(() => {
    const r = document.getElementById('refsCard').getBoundingClientRect();
    return r.left >= 0 && r.right <= window.innerWidth && r.top >= 0 && r.bottom <= window.innerHeight / 2 + 40;
  }), await A.evaluate(() => JSON.stringify(document.getElementById('refsCard').getBoundingClientRect())));
  check('with none it says what the first one does', /No park or summit yet/.test(await A.textContent('#refsNote')));
  // A reference it cannot hold is refused; a park is added and listed, the sheet staying for another.
  await A.fill('#refsSheetAdd', 'US:1');
  await A.keyboard.press('Enter');
  check('a reference with a colon is refused', await until(async () => (await A.toasts()).some((t) => /can't contain/.test(t)), 3000), await A.toasts());
  await A.fill('#refsSheetAdd', 'us-1234');
  await A.keyboard.press('Enter');
  check('the station holds the park', await until(async () => /POTA:US-1234/.test((await st.station()).act_refs || ''), 5000), (await st.station()).act_refs);
  check('the sheet lists it and stays open, its box empty', (await until(async () => /POTA US-1234/.test(await A.textContent('#refsSheetRows')), 5000))
    && (await A.isVisible('#refsSheet')) && (await A.inputValue('#refsSheetAdd')) === '');
  await A.fill('#refsSheetAdd', 'W7O/CC-001');
  await A.click('#refsSheetAddBtn');
  check('a summit is added beside it', await until(async () => /POTA:US-1234,SOTA:W7O\/CC-001/.test((await st.station()).act_refs || ''), 5000), (await st.station()).act_refs);
  await A.click('#refsSheetRows .qcancel[data-ref="SOTA:W7O/CC-001"]');
  check('its x removes it', await until(async () => (await st.station()).act_refs === 'POTA:US-1234', 5000), (await st.station()).act_refs);
  await A.click('#refsDone');
  check('Done closes the sheet, on Operate', !(await A.isVisible('#refsSheet')) && (await A.evaluate(() => currentView)) === 'operate');
  await A.evaluate(() => { showView('settings'); SettingsUi.openStationPage(); });
  check('Settings › Station lists the same park', await until(async () => /POTA US-1234/.test(await A.textContent('#actRefRows')), 5000), await A.textContent('#actRefRows'));
  await A.evaluate(() => showView('operate'));
  await A.click('#cqSendsBtn');
  await A.waitForSelector('#cqSendsSheet.open');
  check('the park link reads the park, the summit link still asks',
    (await links()).join('|') === 'US-1234 \u203a|Add a summit reference \u203a', await links());
  await A.click('#cqSendsSheet .dvflink[data-ref=SOTA]');
  check('the summit link opens the sheet with a summit for its example', (await until(() => A.isVisible('#refsSheet'), 3000))
    && (await A.getAttribute('#refsSheetAdd', 'placeholder')) === 'W7O/CC-001');
  await A.keyboard.press('Escape');
  check('Escape closes it', !(await A.isVisible('#refsSheet')));
  await A.click('#cqSendsBtn');
  await A.waitForSelector('#cqSendsSheet.open');
  await A.keyboard.press('Escape');
  await A.waitForSelector('#cqSendsSheet', { state: 'hidden' });

  // The grid the CQ carries is set in the chooser too: a box holding it, Set, and Set from GPS.
  const grid0 = (await st.station()).grid;
  await A.click('#cqSendsBtn');
  await A.waitForSelector('#cqSendsSheet.open');
  check('the chooser shows the grid in a box of its own', (await A.isVisible('#cqGridInput')) && (await A.inputValue('#cqGridInput')) === grid0, await A.inputValue('#cqGridInput'));
  check('the grid box, Set and Set from GPS are inside the panel at 320 px', await A.evaluate(() => {
    const card = document.querySelector('#cqSendsSheet .dvpcard').getBoundingClientRect();
    return ['cqGridInput', 'cqGridSet', 'cqGridGps'].every((id) => {
      const r = document.getElementById(id).getBoundingClientRect();
      return r.left >= card.left && r.right <= card.right && r.width > 40;
    });
  }));
  await A.fill('#cqGridInput', 'ZZ99');
  await A.keyboard.press('Enter');
  check('a grid that is not one is refused with a toast', await until(async () => (await A.toasts()).some((t) => /Not a valid grid/.test(t)), 3000), await A.toasts());
  check('the panel stays and the station is unchanged', (await A.isVisible('#cqGridInput')) && (await st.station()).grid === grid0);
  await A.fill('#cqGridInput', 'FN20aa');
  await A.click('#cqGridSet');
  await A.waitForSelector('#cqSendsSheet', { state: 'hidden' });
  check('a typed grid is the station\'s', await until(async () => (await st.station()).grid === 'FN20aa', 5000), (await st.station()).grid);
  check('the row reads its first four characters', await until(async () => / FN20$/.test((await A.textContent('#cqSendsText')).trim()), 5000), await A.textContent('#cqSendsText'));
  check('and the CQ\'s modifier is as it was', (await st.station()).cq_mod === 'HI');
  await A.evaluate(() => showView('settings'));
  await A.evaluate(() => SettingsUi.openStationPage());
  check('Settings › Station shows the same grid', await until(async () => (await A.inputValue('#grid')) === 'FN20aa', 5000), await A.inputValue('#grid'));
  await A.evaluate(() => showView('operate'));
  // Set from GPS leaves for the location page (stood in for: it is on the internet) and comes back to Operate,
  // not to Settings.
  await A.evaluate(() => { window.__geo = []; MicroFT8Geo.handoff = (back, say) => { window.__geo.push(back); say('Checking for internet…'); }; });
  await A.click('#cqSendsBtn');
  await A.waitForSelector('#cqSendsSheet.open');
  check('reopened, the box holds the new grid', (await A.inputValue('#cqGridInput')) === 'FN20aa');
  await A.click('#cqGridGps');
  await A.waitForSelector('#cqSendsSheet', { state: 'hidden' });
  check('Set from GPS closes the chooser and stays on Operate', (await A.evaluate(() => currentView)) === 'operate');
  check('starts the location hand-off, to come back to Operate', await A.evaluate(() => window.__geo.length === 1 && /app\.html#operate$/.test(window.__geo[0])), await A.evaluate(() => window.__geo));
  check('and says so in a toast', await until(async () => /Checking for internet/.test(await A.textContent('#opToastText')) && await A.isVisible('#opToast'), 3000), await A.textContent('#opToastText'));
  // The return: Operate, and the question about the grid, answered yes.
  const asked = [];
  A.on('dialog', (d) => { asked.push(d.message()); d.accept(); });
  await A.evaluate(() => showView('settings'));
  await A.goto(st.origin + '/app/app.html?lat=30.5&lon=-97.5#operate');
  check('the phone comes back to Operate', await until(() => A.evaluate(() => typeof currentView !== 'undefined' && currentView === 'operate'), 10000));
  check('is asked about the grid it is at', await until(() => asked.length === 1, 10000) && /EM10/.test(asked[0]), asked);
  check('and the station takes it', await until(async () => /^EM10/i.test((await st.station()).grid), 5000), (await st.station()).grid);
  check('the address is left clean', await A.evaluate(() => location.search === '' && location.hash === ''), await A.evaluate(() => location.href));
});
