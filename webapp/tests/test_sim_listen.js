// Starts and stops Listen on sim_station through the sidekick's two routes (docs/architecture/listen.md, The
// sidekick): POST /api/listen behind the pairing token, and GET /api/listen/data, whose bytes come from the real
// DSP, the wire's own codec and the sidekick's rings (host_mock/sim_listen.cpp). No browser: the page is a later
// slice.

const { spawn } = require('child_process');
const http = require('http');
const path = require('path');

const root = path.join(__dirname, '..', '..');
const bin = path.join(root, 'host_mock', 'sim_station');
const scenario = path.join(root, 'host_mock', 'test_qso.json');
const port = 8793;
const token = 'sim-station-token';

// The reply's body as bytes, and as JSON where it is JSON.
function request(method, pathname, body, withToken) {
  return new Promise((resolve, reject) => {
    const headers = { 'Content-Length': Buffer.byteLength(body || '') };
    if (withToken) headers['X-MicroFT8-Token'] = token;
    const req = http.request({ hostname: '127.0.0.1', port, path: pathname, method, headers, timeout: 2000 }, (res) => {
      const parts = [];
      res.on('data', (chunk) => { parts.push(chunk); });
      res.on('end', () => {
        const bytes = Buffer.concat(parts);
        let json = null;
        try { json = JSON.parse(bytes.toString()); } catch (err) { /* the stream's bytes */ }
        resolve({ status: res.statusCode, bytes, json });
      });
    });
    req.on('error', reject);
    req.on('timeout', () => { req.destroy(); reject(new Error('timeout')); });
    req.end(body || '');
  });
}

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

let failed = false;
function check(ok, msg) {
  if (!ok) {
    console.error('FAIL: ' + msg);
    failed = true;
  }
}

const listening = async () => (await request('GET', '/api/config')).json.listen;

// One reply's bytes from the stream's start (a reply holds about 3.8 KB), asked for until there are at least
// `most` or the time runs out.
async function streamBytes(most, ms) {
  const deadline = Date.now() + ms;
  let n = 0;
  while (Date.now() < deadline) {
    n = (await request('GET', '/api/listen/data?since=0&rows=0')).bytes.length;
    if (n >= most) break;
    await sleep(100);
  }
  return n;
}

async function main() {
  const child = spawn(bin, ['--scale', '50', '--port', String(port), scenario], {
    cwd: path.join(root, 'host_mock'),
    stdio: ['ignore', 'inherit', 'inherit'],
  });
  try {
    for (let i = 0; i < 100; i++) {
      try { await request('GET', '/api/config'); break; } catch (err) { await sleep(100); }
    }
    const on = 'on 48000 14172000 14150000 14194160 14172000 usb';

    check(await listening() === '0', 'the station is not listening to begin with');
    const idle = (await request('GET', '/api/listen/data?since=0&rows=0')).bytes.length;

    let r = await request('POST', '/api/listen', on, false);
    check(r.status === 401, 'a start without the token is refused');
    check(await listening() === '0', 'and the station is still not listening');
    r = await request('POST', '/api/listen', 'on 48000 14172000', true);
    check(r.json && r.json.ok === false, 'a body that is not the whole of what is wanted is refused');
    r = await request('POST', '/api/listen', 'on 192000 14172000 14100000 14250000 14172000 usb', true);
    check(r.json && r.json.ok === false && /not a frequency this radio hears/.test(r.json.why),
      'a QMX is refused a stream wider than its own');

    r = await request('POST', '/api/listen', on, true);
    check(r.json && r.json.ok === true, 'Listen starts');
    check(await listening() === '1', 'the station says it is listening');
    const flowing = await streamBytes(idle + 2048, 5000);
    check(flowing >= idle + 2048, 'the stream arrives: status, rows and audio, ' + flowing + ' bytes against ' + idle + ' idle');

    r = await request('POST', '/api/listen', on, true);
    check(r.json && r.json.ok === true, 'the same request again is the keep-alive');

    r = await request('POST', '/api/listen', 'off', false);
    check(r.status === 401 && await listening() === '1', 'a stop without the token is refused, and Listen goes on');
    r = await request('POST', '/api/listen', 'off', true);
    check(r.json && r.json.ok === true, 'Listen stops');
    check(await listening() === '0', 'the station says it is not listening');
    r = await request('POST', '/api/listen', 'off', true);
    check(r.json && r.json.ok === true, 'a second stop is not an error');

    // The QMX's own RX outside band, which the Listen page's switch writes (docs/architecture/radio.md, The
    // radio's settings): ON or OFF through POST /api/radio/setting, and the config reply then says it.
    const outside = async () => { const c = (await request('GET', '/api/config')).json; return c.radio_rx_outside_band + ' ' + c.radio_rx_outside; };
    check(await outside() === 'OFF 0', 'a QMX as shipped keeps to the amateur bands');
    r = await request('POST', '/api/radio/setting', 'radio_rx_outside_band=ON', false);
    check(r.status === 401 && await outside() === 'OFF 0', 'a write without the token is refused');
    r = await request('POST', '/api/radio/setting', 'radio_rx_outside_band=1', true);
    check(r.json && r.json.ok === false && r.json.why === 'ON or OFF' && await outside() === 'OFF 0',
      'anything but ON or OFF is refused, in those words');
    r = await request('POST', '/api/radio/setting', 'radio_rx_outside_band=ON', true);
    check(r.json && r.json.ok === true && await outside() === 'ON 1', 'ON is written and read back in the config reply');
    r = await request('POST', '/api/radio/setting', 'radio_rx_outside_band=OFF', true);
    check(r.json && r.json.ok === true && await outside() === 'OFF 0', 'and OFF again');
  } finally {
    child.kill('SIGTERM');
  }
  if (!failed) console.log('PASS: sim_station listen');
  process.exit(failed ? 1 : 0);
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});
