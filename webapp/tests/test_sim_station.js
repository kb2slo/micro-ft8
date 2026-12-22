// Drives sim_station over HTTP and checks the scripted QSO shows up as the
// same event JSON the web app polls, then drives the CQ row's routes (Call CQ,
// tries and parity in place, the x) and checks the queue rows they produce, and
// the channel list: a write taken whole or refused whole in the main board's
// words, the list kept in its order, band_room and band_alone, Tune and Call CQ
// on a channel, the channel Tune is on (tune_channel) and on the TX HUD, and an
// entry ended with its channel; then what the main board refuses and ends, which
// the simulator answers the same (checkBoardRules()).
// No browser: the page's own rendering of these rows is test_decode_batching.js.

const { spawn } = require('child_process');
const http = require('http');
const path = require('path');

const root = path.join(__dirname, '..', '..');
const bin = path.join(root, 'host_mock', 'sim_station');
const scenario = path.join(root, 'host_mock', 'test_qso.json');
const port = 8791;

function get(pathname) {
  return new Promise((resolve, reject) => {
    const req = http.get({ hostname: '127.0.0.1', port, path: pathname, timeout: 2000 }, (res) => {
      let body = '';
      res.on('data', (chunk) => { body += chunk; });
      res.on('end', () => {
        try {
          resolve(JSON.parse(body));
        } catch (err) {
          reject(err);
        }
      });
    });
    req.on('error', reject);
    req.on('timeout', () => {
      req.destroy();
      reject(new Error('timeout'));
    });
  });
}

function post(pathname, body, token, method) {
  return new Promise((resolve, reject) => {
    const data = body === undefined ? '' : String(body);
    const req = http.request({
      hostname: '127.0.0.1', port, path: pathname, method: method || 'POST', timeout: 2000,
      headers: { 'x-microft8-token': token, 'content-length': Buffer.byteLength(data) },
    }, (res) => {
      let text = '';
      res.on('data', (chunk) => { text += chunk; });
      res.on('end', () => {
        try {
          resolve({ status: res.statusCode, body: JSON.parse(text) });
        } catch (err) {
          reject(err);
        }
      });
    });
    req.on('error', reject);
    req.on('timeout', () => {
      req.destroy();
      reject(new Error('timeout'));
    });
    req.end(data);
  });
}

// The latest QUEUE_ENTRY row for each entry, from the whole event log.
async function queueRows() {
  const events = await get('/api/events?since=0');
  const rows = {};
  for (const e of events.events || []) {
    if (e.d === 2) rows[e.eid] = e;
  }
  return rows;
}

async function cqRow() {
  const rows = await queueRows();
  return Object.values(rows).find((e) => e.x === 'CQ' && e.st !== 6) || null;
}

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

async function main() {
  const child = spawn(bin, ['--scale', '50', '--port', String(port), scenario], {
    cwd: path.join(root, 'host_mock'),
    stdio: ['ignore', 'inherit', 'inherit'],
  });
  let failed = false;
  try {
    const deadline = Date.now() + 15000;
    let sawDecode = false;
    let sawTx = false;
    while (Date.now() < deadline && child.exitCode == null) {
      try {
        const events = await get('/api/events?since=0');
        const text = JSON.stringify(events);
        sawDecode = text.includes('CQ N6HAN CM87');
        sawTx = text.includes('N6HAN AG6AQ CM97');
        if (sawDecode && sawTx) {
          break;
        }
      } catch (err) {
        // The process is still binding.
      }
      await sleep(100);
    }
    if (!sawDecode) {
      console.error('missing scripted decode CQ N6HAN CM87');
      failed = true;
    }
    if (!sawTx) {
      console.error('missing our TX N6HAN AG6AQ CM97');
      failed = true;
    }
    if (!failed) {
      failed = !(await checkCqRoutes());
    }
    if (!failed) {
      failed = !(await checkChannels());
    }
    if (!failed) {
      failed = !(await checkBoardRules());
    }
    if (!failed) {
      console.log('PASS: sim_station events, the CQ row, the channel list and the main board\'s rules');
    }
  } finally {
    child.kill('SIGTERM');
  }
  process.exit(failed ? 1 : 0);
}

// The CQ row's routes (docs/architecture/webapp.md, The CQ row).
async function checkCqRoutes() {
  const ok = (cond, what) => {
    if (!cond) console.error('FAIL: ' + what);
    return cond;
  };
  const token = (await get('/api/pairing-token')).token;
  let pass = true;
  // Call CQ names its channel, "<mode> <dial_hz>"; the simulated station listens to FT8 on 14.074 MHz.
  pass = ok((await post('/api/cq', undefined, token)).status === 400, 'Call CQ with no channel is refused') && pass;
  pass = ok((await post('/api/cq', 'FT4 14080000', token)).body.why === 'not a channel the station listens to',
            'an FT4 CQ on a station not listening to FT4 is refused') && pass;
  pass = ok((await post('/api/cq', 'FT8 7074000', token)).body.why === 'not a channel the station listens to',
            'a CQ on another dial is refused') && pass;
  pass = ok((await post('/api/cq', 'FT8 14074000', token)).body.ok === true, 'Call CQ') && pass;
  let cq = await cqRow();
  pass = ok(cq && cq.st === 0 && cq.tl === 6 && cq.cu === 0, 'a CQ row with the default 6 tries') && pass;
  pass = ok(cq && cq.md === 0 && cq.fq === 14074000, 'on FT8 at 14.074 MHz') && pass;
  if (!cq) return false;
  const again = await post('/api/cq', 'FT8 14074000', token);
  pass = ok(again.body.ok === false, 'a second Call CQ is refused') && pass;

  pass = ok((await post('/api/queue/tries', cq.eid + ' 12', token)).body.ok === true, 'tries to 12') && pass;
  cq = await cqRow();
  pass = ok(cq.tl === 12 && cq.cu === 1, 'the CQ row reads 12, custom') && pass;
  pass = ok((await post('/api/queue/tries', cq.eid + ' 100', token)).status === 400, 'not 100') && pass;

  const flipped = cq.p ? 0 : 1;
  pass = ok((await post('/api/queue/parity', cq.eid + ' ' + flipped, token)).body.ok === true, 'flip') && pass;
  cq = await cqRow();
  pass = ok(cq.p === flipped, 'the CQ moved to the other period') && pass;

  // Empty periods run after the script, so the CQ goes out and counts.
  const deadline = Date.now() + 5000;
  while (Date.now() < deadline && (cq = await cqRow()) && cq.ts === 0) await sleep(100);
  pass = ok(cq && cq.ts > 0, 'the CQ goes out and counts a try') && pass;

  pass = ok((await post('/api/queue/cancel', String(cq.eid), token)).body.ok === true, 'x on the CQ row') && pass;
  pass = ok((await cqRow()) === null, 'no CQ queued after x') && pass;
  return pass;
}

// The channel list (docs/architecture/webapp.md, Band and frequency), as the main board takes it (porta_host.cpp).
async function checkChannels() {
  const ok = (cond, what, got) => {
    if (!cond) console.error('FAIL: ' + what + (got !== undefined ? '  -- ' + JSON.stringify(got) : ''));
    return cond;
  };
  const token = (await get('/api/pairing-token')).token;
  const put = (body) => post('/api/config', body, token, 'PUT');
  const why = async (body) => (await put(body)).body.why;
  let pass = true;
  let cfg = await get('/api/config');
  pass = ok(cfg.channels === 'FT8@14074', 'the station starts on 20 m FT8', cfg.channels) && pass;
  pass = ok(!('band_sel' in cfg) && !('rx_bands' in cfg) && !('cq_band' in cfg), 'and serves none of the old keys') && pass;
  pass = ok(/(^| )20:1( |$)/.test(cfg.band_room) && /(^| )40:0( |$)/.test(cfg.band_room),
            'a QMX on 20 m has room for 20 m FT4 and none for another band', cfg.band_room) && pass;
  // band_alone: what a band change would carry across, by the same placing; a QMX's window holds one on 15 m and 10 m.
  pass = ok(/(^| )40:2( |$)/.test(cfg.band_alone) && /(^| )15:1( |$)/.test(cfg.band_alone) && /(^| )10:1( |$)/.test(cfg.band_alone),
            'band_alone: a QMX takes both on 40 m alone, one on 15 m and 10 m', cfg.band_alone) && pass;
  pass = ok(cfg.tune === '0' && cfg.tune_channel === '', 'Tune off: no tune_channel', [cfg.tune, cfg.tune_channel]) && pass;
  const refusals = [
    ['channels=\n', 'The station listens to at least one channel.'],
    ['channels=FT8-14074\n', 'channels is a list like FT8@14074 FT4@14080'],
    ['channels=FT8@14074.25\n', 'channels is a list like FT8@14074 FT4@14080'],
    ['channels=FT8@6000\n', '6.000 MHz is outside every amateur band'],
    ['channels=FT8@14074 FT8@14075\n', 'Two FT8 channels on 20m are at least 3 kHz apart'],
    ['channels=FT8@21074 FT4@21140\n', '21.140 MHz: a QMX hears channels up to 39 kHz apart'],
    ['channels=FT8@14074 FT8@7074\n', '7.074 MHz: a QMX hears channels up to 39 kHz apart'],
  ];
  for (const [body, want] of refusals) pass = ok((await why(body)) === want, 'refused: ' + body.trim(), await why(body)) && pass;
  pass = ok((await get('/api/config')).channels === 'FT8@14074', 'a refused list changes nothing') && pass;

  pass = ok((await put('channels=FT8@14074 FT8@14090 FT4@14080\n')).body.ok === true, 'a QMX takes a second FT8, with FT4') && pass;
  cfg = await get('/api/config');
  pass = ok(cfg.channels === 'FT8@14074 FT8@14090 FT4@14080', 'both FT8 channels are kept', cfg.channels) && pass;
  pass = ok((await put('radio=6\nchannels=FT8@7074 FT8@14074 FT4@14080\n')).body.ok === true, 'an HL2 takes two bands') && pass;
  cfg = await get('/api/config');
  pass = ok(cfg.channels === 'FT8@7074 FT8@14074 FT4@14080', 'kept with the radio\'s band first, the others in band order', cfg.channels) && pass;
  pass = ok(/(^| )10:1( |$)/.test(cfg.band_room) && /(^| )40:1( |$)/.test(cfg.band_room) && /(^| )20:0( |$)/.test(cfg.band_room),
            'band_room: one channel on a third band, on the third receiver, and 40 m FT4 still', cfg.band_room) && pass;
  // Three receivers: a third band has one, a fourth has none; a band's FT8 and FT4 too far apart for one receiver
  // (15 m's, 10 m's) take one each, so 20 m and 10 m with both modes fit and 15 m and 10 m with both do not.
  pass = ok((await why('channels=FT8@7074 FT8@14074 FT8@21074 FT8@28074\n')) === '28.074 MHz: no receiver is free',
            'a fourth band is refused, by its channel') && pass;
  pass = ok((await why('channels=FT8@21074 FT4@21140 FT8@28074 FT4@28180\n')) === '28.180 MHz: no receiver is free',
            '15 m and 10 m with both modes are refused: four receivers') && pass;
  pass = ok((await put('channels=FT8@14074 FT4@14080 FT8@28074 FT4@28180\n')).body.ok === true,
            'an HL2 takes 20 m and 10 m with both modes: three receivers') && pass;
  cfg = await get('/api/config');
  pass = ok(/(^| )15:0( |$)/.test(cfg.band_room) && /(^| )10:0( |$)/.test(cfg.band_room), 'band_room: then none for another band', cfg.band_room) && pass;
  pass = ok(/(^| )10:2( |$)/.test(cfg.band_alone) && /(^| )15:2( |$)/.test(cfg.band_alone),
            'band_alone: an HL2 takes both on 10 m alone, and on 15 m', cfg.band_alone) && pass;
  pass = ok((await put('channels=FT8@7074 FT8@14074 FT8@28074\n')).body.ok === true, 'and three bands, a channel each') && pass;
  pass = ok((await put('channels=FT8@7074 FT8@14074 FT4@14080\n')).body.ok === true, 'two bands again') && pass;
  pass = ok((await why('channels=FT8@7074 FT4@7047.5 FT8@14074 FT4@14080 FT8@14090\n')) !== undefined, 'five channels are refused') && pass;
  pass = ok((await why('channels=FT8@7074 FT4@7047.5 FT8@14074 FT4@14080 FT4@7048\n')) === 'Two FT4 channels on 40m are at least 3 kHz apart',
            'a second FT4 too near the first is refused') && pass;
  // The amplifier prime follows each transmission's band, so it is taken with two bands to key on.
  pass = ok((await put('amp=1\namp_prime_on_band_change=1\n')).body.ok === true, 'the prime with two bands to key on') && pass;
  pass = ok((await put('amp=0\namp_prime_on_band_change=0\n')).body.ok === true, 'the prime off again') && pass;
  pass = ok((await put('rx_only_bands=40\n')).body.ok === true, '40 m receive only') && pass;

  // Tune is refused while a transmission is on (porta_host_tune()): the scenario's CQ may still be on the air.
  pass = ok((await post('/api/tx/cancel', undefined, token)).body.ok === true, 'nothing on the air') && pass;
  pass = ok((await post('/api/radio/tune', '1 7074000', token)).body.why === '40m is receive only', 'Tune on a receive-only band is refused') && pass;
  pass = ok((await post('/api/radio/tune', '1 7000000', token)).body.why === 'not a channel the station listens to', 'Tune off every channel is refused') && pass;
  pass = ok((await post('/api/radio/tune', '1 14080000', token)).body.ok === true && (await get('/api/config')).tune === '1', 'Tune on 20 m FT4') && pass;
  cfg = await get('/api/config');
  pass = ok(cfg.tune_channel === 'FT4@14080', "the station names Tune's channel", cfg.tune_channel) && pass;
  const tuneHud = (await get('/api/events?since=0')).events.filter((e) => e.d === 4 && e.x === 'TUNE').pop();
  pass = ok(tuneHud && tuneHud.active === 1 && tuneHud.md === 1 && tuneHud.fq === 14080000,
            "and its TX HUD names that channel", tuneHud) && pass;
  pass = ok((await post('/api/radio/tune', '0', token)).body.ok === true && (await get('/api/config')).tune === '0', 'Tune off') && pass;
  pass = ok((await get('/api/config')).tune_channel === '', 'and names no channel') && pass;
  pass = ok((await post('/api/radio/tune', '1 14074000', token)).body.ok === true, 'Tune on 20 m FT8') && pass;
  pass = ok((await put('channels=FT8@7074 FT4@14080\n')).body.ok === true && (await get('/api/config')).tune === '0',
            'ends when its channel leaves the list, as on the main board') && pass;
  pass = ok((await put('channels=FT8@7074 FT8@14074 FT4@14080\n')).body.ok === true, 'the channel back') && pass;
  pass = ok((await post('/api/cq', 'FT8 7074000', token)).body.why === '40m is receive only', 'a CQ on a receive-only band is refused') && pass;

  // A CQ on 20 m FT4 ends when 20 m FT4 leaves the list, and not before.
  pass = ok((await post('/api/cq', 'FT4 14080000', token)).body.ok === true, 'Call CQ on 20 m FT4') && pass;
  let cq = await cqRow();
  pass = ok(cq && cq.md === 1 && cq.fq === 14080000, 'a CQ row on FT4 at 14.080 MHz', cq) && pass;
  pass = ok((await put('rx_only_bands=\nchannels=FT8@7074 FT8@14074 FT4@14080 FT4@7047.5\n')).body.ok === true, 'a channel added') && pass;
  pass = ok((await cqRow()) !== null, 'leaves the CQ') && pass;
  pass = ok((await put('channels=FT8@7074 FT8@14074\n')).body.ok === true, 'its channel removed') && pass;
  pass = ok((await cqRow()) === null, 'ends the CQ') && pass;
  return pass;
}

// What the main board refuses and ends, answered the same here (porta_host.cpp): a dial with a decimal of kHz is
// one Hz wherever it is read, a band the radio does not have, Tune while Tune or a transmission is on, Tune with
// no dial, a write that moves the radio under Tune, and a band made receive only under a queued QSO. Starts where
// checkChannels() ends: the HL2, 40 m FT8 and 20 m FT8.
async function checkBoardRules() {
  const ok = (cond, what, got) => {
    if (!cond) console.error('FAIL: ' + what + (got !== undefined ? '  -- ' + JSON.stringify(got) : ''));
    return cond;
  };
  const token = (await get('/api/pairing-token')).token;
  const put = (body) => post('/api/config', body, token, 'PUT');
  const tune = (body) => post('/api/radio/tune', body, token);
  let pass = true;
  let r;

  // A band the radio does not have: refused by name, and not offered in band_room or band_alone.
  r = await put('channels=FT8@14074 FT8@50313\n');
  pass = ok(r.body.why === '6m is not a band this radio has', '6 m on an HL2 is refused', r.body) && pass;
  let cfg = await get('/api/config');
  pass = ok(!/(^| )(6|2):/.test(cfg.band_room) && !/(^| )(6|2):/.test(cfg.band_alone),
            'band_room and band_alone leave out the bands an HL2 does not have', [cfg.band_room, cfg.band_alone]) && pass;
  pass = ok(cfg.channels === 'FT8@7074 FT8@14074', 'and nothing changed', cfg.channels) && pass;

  // A dial with a decimal of kHz, the radio's own: Tune and Call CQ on it, as the page names it in Hz.
  pass = ok((await put('channels=FT8@21074.3 FT8@7074\n')).body.ok === true, '21.0743 MHz the radio\'s band') && pass;
  r = await tune('1 21074300');
  pass = ok(r.body.ok === true, 'Tune on 21074300', r.body) && pass;
  cfg = await get('/api/config');
  pass = ok(cfg.tune_channel === 'FT8@21074.3', "Tune's channel names the same dial", cfg.tune_channel) && pass;
  const hud = (await get('/api/events?since=0')).events.filter((e) => e.d === 4 && e.x === 'TUNE').pop();
  pass = ok(hud && hud.fq === 21074300, 'and so does the TX HUD', hud) && pass;
  r = await put('channels=FT8@21074.3 FT8@7074\n');
  pass = ok(r.body.ok === true, 'the same list written under Tune does not move the radio', r.body) && pass;

  // Tune while Tune is on: its own channel is ok and does nothing, another is refused, "1" names the first.
  pass = ok((await tune('1 21074300')).body.ok === true, 'Tune again on its own channel') && pass;
  pass = ok((await tune('1')).body.ok === true, 'Tune with no dial: the first channel, the one on') && pass;
  r = await tune('1 7074000');
  pass = ok(r.body.why === 'Tune is on: stop it first', 'Tune on another channel while Tune is on', r.body) && pass;
  pass = ok((await get('/api/config')).tune_channel === 'FT8@21074.3', 'and Tune stays where it was') && pass;

  // A write that moves the radio under Tune: refused while it keeps Tune's channel, taken when it ends it.
  r = await put('channels=FT8@7074 FT8@21074.3\n');
  pass = ok(r.body.why === 'Tune is on', '40 m made the radio\'s band, Tune\'s 15 m channel kept', r.body) && pass;
  r = await put('channels=FT8@7074\n');
  cfg = await get('/api/config');
  pass = ok(r.body.ok === true && cfg.tune === '0' && cfg.tune_channel === '',
            'a write that ends Tune\'s channel stops Tune and goes ahead', [r.body, cfg.tune]) && pass;

  // Tune with no dial: the first channel on a band that may key.
  pass = ok((await put('channels=FT8@7074 FT8@14074\n')).body.ok === true && (await put('rx_only_bands=40\n')).body.ok === true,
            '40 m receive only beside 20 m') && pass;
  pass = ok((await tune('1')).body.ok === true && (await get('/api/config')).tune_channel === 'FT8@14074',
            'Tune with no dial skips the receive-only band') && pass;
  pass = ok((await tune('0')).body.ok === true, 'Tune off') && pass;
  pass = ok((await put('rx_only_bands=\n')).body.ok === true, 'both bands transmit') && pass;

  // A QSO queued on 20 m ends when 20 m is made receive only.
  const decode = (await get('/api/events?since=0')).events.filter((e) => e.d === 1 && e.cq).pop();
  r = await post('/api/queue/reply', String(decode && decode.id), token);
  pass = ok(r.body.ok === true, 'a reply queued on 20 m', r.body) && pass;
  const queued = async () => Object.values(await queueRows()).filter((e) => e.x !== 'CQ' && e.st !== 6);
  pass = ok((await queued()).length === 1, 'one QSO queued', await queued()) && pass;
  pass = ok((await put('rx_only_bands=20\n')).body.ok === true, '20 m receive only') && pass;
  pass = ok((await queued()).length === 0, 'ends the QSO queued there', await queued()) && pass;
  pass = ok((await put('rx_only_bands=\n')).body.ok === true, '20 m transmits again') && pass;

  // Call CQ on the dial with a decimal; then Tune while it is on the air is refused.
  pass = ok((await put('channels=FT8@21074.3 FT8@7074\n')).body.ok === true, 'back on 21.0743 MHz') && pass;
  r = await post('/api/cq', 'FT8 21074300', token);
  pass = ok(r.body.ok === true, 'Call CQ on 21074300', r.body) && pass;
  let refused = '';
  const deadline = Date.now() + 5000;
  while (Date.now() < deadline && !refused) {
    r = await tune('1 21074300');
    if (r.body.ok) await tune('0');
    else refused = r.body.why;
    await sleep(40);
  }
  pass = ok(refused === 'a transmission is on', 'Tune while the CQ is on the air', refused) && pass;
  const cq = await cqRow();
  if (cq) await post('/api/queue/cancel', String(cq.eid), token);
  await post('/api/tx/cancel', undefined, token);

  // Keys in one body are each taken or refused on their own, as the sidekick sends them: the first refusal is said.
  r = await put('channels=FT8@50313\ncall=AG6AQ\n');
  pass = ok(r.body.why === '6m is not a band this radio has' && (await get('/api/config')).call === 'AG6AQ',
            'a refused key does not stop the one after it', r.body) && pass;
  return pass;
}

main();
