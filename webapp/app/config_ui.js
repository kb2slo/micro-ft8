// The station's config as the page holds it (docs/architecture/webapp.md, Settings): the read of it
// (loadConfig()) and every write (putConfigLine()), with each write laid over the config from the moment it is
// sent until its own re-read is back.
//
// lastCfg, the config every part of the page reads, is page.js's global: this file is what writes it
// (takeConfig(), beginConfigWrite(), endConfigWrite()), by name, as the script did, and the boot's reset is the
// only other write.
//
// How this file sits beside app.html (docs/architecture/webapp.md, Build: The script by area): it uses
// app.html's own globals (lastCfg, applyOperateLive(), setForm(), failMsg() and others) and the other areas
// (QrzUi) when called, never while loading. Loading it only defines, and nothing runs as the page loads, so it
// has no init(); webapp/tests/test_station_prefs.js runs its functions under node with no page.
//
// Plain global, like callinfo.js: no module system. Not strict, as app.html's script is not.
var ConfigUi = (function () {

// Shared by both band dropdowns (Operate + Settings) -- one PUT, one code
// path, one fix. A single-field PUT rather than the full Settings form, so
// picking a band applies immediately and never touches any other field.
// Resolves true when the station took every line. A refusal can still mean
// "saved, but" (a band or frequency the radio could not reach), so the form
// is re-read either way. alertOnFail: the drawer's actions show a refusal in a
// dialog; Settings' show it in a toast.
// Config keys with a write on its way, key -> { value, n }: n writes of that key not yet answered, value the newest
// one sent. lastCfg is the station's newest reply (stationCfg) with these laid over it (prefsWithPending()), from the
// moment a write is sent until its own re-read is back: what a control works out from the config (the channel chips'
// next mask) builds on a tap not yet answered, and a reply that left the station before a write landed does not put
// the old value back on screen. Without it two quick taps on the channel chips lost the second (2026-11-28,
// webapp/tests/browser/test_config_bursts.js), and a Rows switch tapped after another jumped back (maintainer,
// 2026-11-28: toggling Rows felt laggy).
var prefPending = {};
var stationCfg = null;  // the newest config reply as the station sent it; null before the first
function takeConfig(cfg) {
  var moved = cfg.grid !== lastCfg.grid;
  stationCfg = cfg;
  lastCfg = prefsWithPending(cfg, prefPending);
  if (moved) mapRedraw();  // the map's own marker and its paths start at the station's grid
  return lastCfg;
}
// A write's lines (key=value, one or more) laid over the config now; the returned list ends them (endConfigWrite()).
function beginConfigWrite(line) {
  var held = [];
  String(line).split('\n').forEach(function (l) {
    var eq = l.indexOf('=');
    if (eq <= 0) return;
    var key = l.slice(0, eq);
    var p = prefPending[key] || (prefPending[key] = { value: '', n: 0 });
    p.value = l.slice(eq + 1);
    p.n++;
    held.push({ key: key, p: p });
  });
  lastCfg = prefsWithPending(stationCfg || lastCfg, prefPending);
  return held;
}
function endConfigWrite(held) {
  if (held.ended) return;
  held.ended = true;
  held.forEach(function (h) { if (--h.p.n === 0 && prefPending[h.key] === h.p) delete prefPending[h.key]; });
  lastCfg = prefsWithPending(stationCfg || lastCfg, prefPending);
}
async function putConfigLine(line, busyMsg, alertOnFail) {
  if (mainBoardAway()) {
    failMsg(noMainText());
    return false;
  }
  if (!MicroFT8Pairing.getToken()) {
    failMsg('Press the button on the sidekick first.');
    MicroFT8Pairing.needsReauth();
    return false;
  }
  var held = beginConfigWrite(line);
  try {
    var r = await MicroFT8Pairing.authFetch('/api/config', {
      method: 'PUT',
      headers: { 'Content-Type': 'text/plain' },
      body: line
    });
    if (r.status == 401) {
      endConfigWrite(held);
      MicroFT8Pairing.needsReauth();
      failMsg('Press the button on the sidekick');
      return false;
    }
    var j = await r.json().catch(function () { return {}; });
    if (!r.ok || j.ok === false) {
      // Not written: the re-read shows what the station holds.
      endConfigWrite(held);
      var why = actionName(busyMsg) + ' failed: ' + (j.why || r.status);
      await loadConfig().catch(function () { /* loadConfig reports it */ });
      // A function takes the refusal itself, with the station's reason alone beside it (a band's + box, which shows
      // it in its own words: writeChannels()).
      if (typeof alertOnFail === 'function') alertOnFail(why, j.why ? String(j.why) : '');
      else if (alertOnFail) alert(why);
      else failMsg(why);
      return false;
    }
    await loadConfig();
    return true;
  } finally {
    endConfigWrite(held);
  }
}

function prefsWithPending(cfg, pending) {
  var keys = Object.keys(pending);
  if (!keys.length) return cfg;
  var out = Object.assign({}, cfg);
  keys.forEach(function (k) { out[k] = pending[k].value; });
  return out;
}

// Only a failure is reported, as a toast.
async function loadConfig() {
  var ac = new AbortController();
  var timer = setTimeout(function () { ac.abort(); }, 8000);
  try {
    var r = await fetch('/api/config', { signal: ac.signal, cache: 'no-store' });
    clearTimeout(timer);
    if (!r.ok) throw new Error('config HTTP ' + r.status);
    var cfg = await r.json();
    noteSidekickAnswer(cfg);
    if (cfg.ok === false) {
      applySidekickFacts(cfg);
      throw new Error(mainBoardAway() ? noMainText()
        : cfg.why === 'no reply from host'
        ? 'The main board is not answering — check it and its Port A cable'
        : (cfg.why || 'config failed'));
    }
    cfg = takeConfig(cfg);
    lastConfigOkMs = Date.now();
    lastCfgAt = lastConfigOkMs;
    saveStateCache();
    PskrLive.sync();
    applyStationPrefs(cfg);
    QrzUi.qrzConfigChanged();
    SettingsUi.setForm(cfg);
    applyOperateLive(cfg);
    setMainBoardLive(true);
    // Main-board fields only: the sidekick's own sk_* facts ride on every reply.
    var n = 0;
    for (var k in cfg) {
      if (Object.prototype.hasOwnProperty.call(cfg, k) && k.indexOf('sk_') !== 0) n++;
    }
    if (n === 0) {
      failMsg('The main board returned an empty config — is Port A linked?');
      return;
    }
  } catch (e) {
    clearTimeout(timer);
    setMainBoardLive(false);
    // The sidekick answers within ~5 s even when the main board does not
    // (host_link.c, wait_action_reply()), so running out the 8 s here means
    // the sidekick itself did not answer.
    var msg = (e && e.name === 'AbortError')
      ? 'Config timed out — no answer from the sidekick'
      : String(e && e.message ? e.message : e);
    failMsg(msg);
    throw e;
  }
}

return {
  loadConfig: loadConfig, putConfigLine: putConfigLine, takeConfig: takeConfig,
  beginConfigWrite: beginConfigWrite, endConfigWrite: endConfigWrite,
  // For the tests: the pure overlay, the writes on their way, and the station's own newest reply.
  prefsWithPending: prefsWithPending, prefPending: prefPending, stationCfg: function () { return stationCfg; }
};
})();
