// The station's one Update, without the page (docs/architecture/webapp.md, Settings › Software
// update): what the release manifest offers each board, the plan, what to hand the sidekick, and
// what progress and failure mean in words. The web app is part of the sidekick's image, so it
// moves with the sidekick and is no step of its own. app.html draws what these return;
// webapp/tests/test_updates.js runs this file under node.
//
// Plain global, like swr_core.js: no module system.
var FwUpdates = (function () {
  'use strict';

  // The manifest is read over HTTPS, which is what makes its hashes worth trusting. The images are
  // fetched by the sidekick, which has no TLS, so their URLs are plain HTTP on the same host
  // (docs/architecture/system.md, The inversion). Each is fetched by its dated name under ota/,
  // which a later publish never overwrites, so an update installs the build the operator accepted
  // however many are published while it runs (docs/RELEASE_PROCESS.md, Public Cloudflare mirror).
  // One manifest a channel (docs/RELEASE_PROCESS.md, Public Cloudflare mirror). The stable one is
  // not there until a release is cut.
  var MANIFEST_URLS = {
    dev: 'https://micro-ft8.kalikstein.com/download/manifest.json',
    stable: 'https://micro-ft8.kalikstein.com/download/manifest-stable.json',
  };
  var IMAGE_BASE = 'http://micro-ft8.kalikstein.com/download/ota/';

  // board: the name the sidekick's API uses. asset: its key under the manifest's `assets`. The main
  // board is first: when both need updating it goes first, while the sidekick still speaks its
  // protocol (docs/architecture/updates.md, Decided).
  var BOARDS = [
    { board: 'main', asset: 'poe_p4', label: 'Main board' },
    { board: 'sidekick', asset: 'sidekick', label: 'Sidekick' },
  ];

  // A channel's version, as tools/build_version.py writes it: '0.1.0+0c5ccec' (stable, a release)
  // or 'b1322+0c5ccec' (dev, CI's build of main, numbered by main's commit count), each ending in
  // its commit. null for anything else: a bench build reports its bare SHA, '-dirty' from a changed
  // tree, and is on no channel.
  function parseVersion(v) {
    var m = /^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)\+([0-9a-f]{7})$/.exec(typeof v === 'string' ? v : '');
    if (m) return { channel: 'stable', label: m[1] + '.' + m[2] + '.' + m[3], sha: m[4], num: [+m[1], +m[2], +m[3]], build: 0 };
    m = /^b([1-9]\d*)\+([0-9a-f]{7})$/.exec(typeof v === 'string' ? v : '');
    if (m) return { channel: 'dev', label: 'b' + m[1], sha: m[2], num: null, build: +m[1] };
    return null;
  }

  // What an operator reads for a version: '0.1.0', 'b1322', or a bench build's string as it is.
  function versionLabel(v) {
    var p = parseVersion(v);
    return p ? p.label : (v || '');
  }

  // The same with its commit, for Settings, where a report is copied from: 'b1322 (0c5ccec)'.
  function versionText(v) {
    var p = parseVersion(v);
    return p ? p.label + ' (' + p.sha + ')' : (v || '');
  }

  // Whether `to` is a later build than `from` on the one channel both are on. Dev builds are
  // ordered by their number, releases by theirs.
  function laterBuild(to, from) {
    if (to.channel === 'dev') return to.build > from.build;
    for (var i = 0; i < 3; i++) {
      if (to.num[i] !== from.num[i]) return to.num[i] > from.num[i];
    }
    return false;
  }

  // The station's channel, read from the version its main board reports, with no stored setting:
  // a release is stable, anything else dev (docs/architecture/updates.md, Decided). The main board
  // updates first, so a switch that fails halfway already reads as the channel it was going to,
  // and the next Update finishes it.
  function channelOf(running) {
    var p = parseVersion(running && running.main);
    return p && p.channel === 'stable' ? 'stable' : 'dev';
  }

  var CHANNEL_NAMES = { stable: 'Stable', dev: 'Dev' };

  function otaOk(o) {
    return !!o && typeof o.filename === 'string' && /^[A-Za-z0-9][A-Za-z0-9._-]*$/.test(o.filename) &&
      typeof o.size === 'number' && o.size > 0 && o.size % 1 === 0 &&
      typeof o.sha256 === 'string' && /^[0-9a-f]{64}$/.test(o.sha256) &&
      typeof o.version === 'string' && /^[!#-\[\]-~]{1,31}$/.test(o.version);
  }

  // The boards `manifest`, one channel's, has a build for. `running` maps a board to the version
  // it reports ({sidekick: 'b1321+e6e4d88'}); a board that reports none is offered nothing. A
  // board on the manifest's channel is offered only a later build, never an older one; a board
  // running anything from outside it (the other channel's build, a bench build) is offered the
  // channel's build. `switching` is the operator moving the station to this channel: then every
  // board that differs is offered, an older build included. An image that is not its manifest's
  // channel's is never offered.
  function offers(manifest, running, switching) {
    var out = [];
    var assets = manifest && manifest.assets;
    if (!assets || !running || !CHANNEL_NAMES[manifest.channel]) return out;
    BOARDS.forEach(function (b) {
      var from = running[b.board];
      var o = assets[b.asset] && assets[b.asset].ota;
      if (!from || !otaOk(o) || o.version === from) return;
      var to = parseVersion(o.version);
      if (!to || to.channel !== manifest.channel) return;
      var was = parseVersion(from);
      if (!switching && was && was.channel === to.channel && !laterBuild(to, was)) return;
      out.push({
        board: b.board, label: b.label, from: from, to: o.version,
        size: o.size, sha256: o.sha256, url: IMAGE_BASE + o.filename, proto: o.proto | 0,
      });
    });
    return out;
  }

  // The release notes an update shows before it runs (docs/RELEASE_PROCESS.md, Release notes): from a
  // stable manifest's `notes`, newest first, the releases after the one the main board runs, up to
  // the one offered, so a station that skipped a release reads both. A switch from dev, or a main
  // board on no release, shows the offered release's alone: a dev build is not ordered against a
  // release by its number, and a dev station has run code at least as new. The dev channel has none.
  function notesFor(manifest, running, switching) {
    if (!manifest || manifest.channel !== 'stable' || !Array.isArray(manifest.notes)) return [];
    var to = parseVersion(manifest.version);
    if (!to) return [];
    var was = parseVersion(running && running.main);
    var after = !switching && was && was.channel === 'stable' ? was : null;
    var lines = function (v) { return Array.isArray(v) ? v.filter(function (l) { return typeof l === 'string' && l; }) : []; };
    var out = [];
    manifest.notes.forEach(function (n) {
      var v = n && parseVersion(n.version + '+0000000');
      if (!v) return;
      if (laterBuild(v, to)) return;
      if (after ? !laterBuild(v, after) : v.label !== to.label) return;
      out.push({ version: v.label, num: v.num, new: lines(n.new), changed: lines(n.changed), removed: lines(n.removed) });
    });
    out.sort(function (a, b) { return laterBuild({ channel: 'stable', num: a.num }, { channel: 'stable', num: b.num }) ? -1 : 1; });
    return out.map(function (n) { return { version: n.version, new: n.new, changed: n.changed, removed: n.removed }; });
  }

  // One release's note as the lines an operator reads: "New: …", "Changed: …", "Removed: …".
  function noteLines(n) {
    var out = [];
    [['New', n.new], ['Changed', n.changed], ['Removed', n.removed]].forEach(function (k) {
      (k[1] || []).forEach(function (l) { out.push(k[0] + ': ' + l); });
    });
    return out;
  }

  // A manifest's day, 'YYYYMMDD' in UTC, as an operator reads it: '6 Dec 2026'. '' for anything else,
  // a note from before the manifest carried days included. The months are spelled here so the text
  // is the same in every browser.
  var MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
  function dayText(d) {
    var m = /^(\d{4})(\d\d)(\d\d)$/.exec(typeof d === 'string' ? d : '');
    if (!m || +m[2] < 1 || +m[2] > 12 || +m[3] < 1 || +m[3] > 31) return '';
    return +m[3] + ' ' + MONTHS[+m[2] - 1] + ' ' + m[1];
  }

  // Every release's note a stable manifest carries, newest first, for Settings › Software update ›
  // Release notes: an operator reads any of them at any time, not only the ones an update is about
  // to bring. `date` is the day it was released, as text, or ''. `here` marks the release the main board runs, when it runs one. A station on dev or a
  // bench build reads them all the same, with none marked.
  function allNotes(manifest, running) {
    if (!manifest || manifest.channel !== 'stable' || !Array.isArray(manifest.notes)) return [];
    var was = parseVersion(running && running.main);
    var on = was && was.channel === 'stable' ? was.label : '';
    var lines = function (v) { return Array.isArray(v) ? v.filter(function (l) { return typeof l === 'string' && l; }) : []; };
    var out = [];
    manifest.notes.forEach(function (n) {
      var v = n && parseVersion(n.version + '+0000000');
      if (!v) return;
      out.push({ version: v.label, num: v.num, date: dayText(n.date), here: v.label === on, new: lines(n.new), changed: lines(n.changed), removed: lines(n.removed) });
    });
    out.sort(function (a, b) { return laterBuild({ channel: 'stable', num: a.num }, { channel: 'stable', num: b.num }) ? -1 : 1; });
    return out.map(function (n) { return { version: n.version, date: n.date, here: n.here, new: n.new, changed: n.changed, removed: n.removed }; });
  }

  // One image's lines in POST /api/fw/start's body (sidekick/main/fw_policy.h, fw_request_parse()).
  function startBody(offer) {
    return 'board=' + offer.board + '\nurl=' + offer.url + '\nsize=' + offer.size +
      '\nsha256=' + offer.sha256 + '\nversion=' + offer.to + '\n';
  }

  // Whether this page is not the app the sidekick now serves. `served` is /api/config's sk_app:
  // the sidekick's own version, the app being part of its image, or the build id of an app pushed
  // from the bench, which carries the time it was built, so no two pushes share one. `mine` is this
  // page's stamp, which the build wrote into it from the same string. They differ once the sidekick has been updated, rolled back or pushed to under an open
  // page, and a reload then gets the app that goes with it. Never true for a sidekick that does
  // not say (firmware from before the app shipped in its image, or the simulator), nor for an
  // unbuilt page, which has no stamp to compare.
  function appStale(served, mine) {
    if (typeof served !== 'string' || !served) return false;
    if (typeof mine !== 'string' || !mine || mine.indexOf('__') === 0) return false;
    return served !== mine;
  }

  // What Settings calls the app when it is not the image's own: null when the sidekick serves the
  // app built with it (one version says both), else the pushed app's build id.
  function pushedApp(served, sidekick) {
    return typeof served === 'string' && served && served !== sidekick ? served : null;
  }

  // What one tap of Update does: every firmware offer, the main board's first, in one request the
  // sidekick carries out by itself (fw_plan_parse()), so the phone may lock from the tap. The web
  // app is in the sidekick's image and is no step. `manifest` is the manifest of the channel the
  // plan goes to: the station's own, or with `switching` the other one, which makes the same plan
  // a switch of channel (target, switching, and older: the station runs a dev build numbered above
  // the one it would get). `link` is the station now: {hostLinked, ap, mainProto, sidekickProto};
  // hostLinked is a main board linked and reporting its version, ap the sidekick on its own access
  // point, the protos /api/config's host_proto and sk_proto (0 unknown).
  //
  // unavailable: '' or why no update can be offered at all: 'no_host' (no main board: the boards
  // update together, and a sidekick alone is updated over USB) or 'ap' (no internet to download
  // from). blocked: '' or why this plan must not run: 'pair', afterwards the two boards would speak
  // different Port A protocol versions, and a main board the sidekick cannot talk to can only be
  // recovered over USB. Nothing checks for a radio: a main board's update ends by switching it off
  // (main_board.md, Firmware updates), and the review says so.
  function plan(manifest, running, link, switching) {
    var steps = offers(manifest, running, !!switching);
    var channel = channelOf(running);
    var was = parseVersion(running && running.main);
    var number = manifest && manifest.build;
    var after = { main: link.mainProto | 0, sidekick: link.sidekickProto | 0 };
    steps.forEach(function (o) { after[o.board] = o.proto; });
    var blocked = link.hostLinked && after.main && after.sidekick && after.main !== after.sidekick ? 'pair' : '';
    var main = steps.some(function (o) { return o.board === 'main'; });
    return {
      channel: channel,
      target: manifest && CHANNEL_NAMES[manifest.channel] ? manifest.channel : channel,
      switching: !!switching,
      older: !!switching && !!was && was.channel === 'dev' && typeof number === 'number' && number < was.build,
      to: versionLabel(manifest && manifest.version),
      steps: steps,
      any: steps.length > 0,
      unavailable: !link.hostLinked ? 'no_host' : link.ap ? 'ap' : '',
      blocked: blocked,
      body: steps.map(startBody).join('next\n'),
      notes: steps.length ? notesFor(manifest, running, !!switching) : [],
      // Measured 2026-11-10: a main board's update 98 s (74 s of it the transfer), the sidekick's 28
      // to 42 s.
      time: !main ? 'about a minute' : steps.length > 1 ? 'about three minutes' : 'about two minutes',
    };
  }

  // Whether the plan updates the main board, whose restart ends with the radio switched off.
  function updatesMain(p) {
    return !!p && (p.steps || []).some(function (o) { return o.board === 'main'; });
  }

  // The note under an offered update: why it cannot run, or that it switches the radio off.
  function offerNote(p) {
    return p.blocked ? whyText(p.blocked) + '.' : updatesMain(p) ? 'It switches the radio off at the end.' : '';
  }

  // Why Software update is unavailable, from plan().unavailable.
  var UNAVAILABLE_TEXT = {
    no_host: 'Software update needs the main board connected to the sidekick.',
    ap: 'Software update needs the sidekick on WiFi with internet; it is on its own network.',
  };

  // The review, before anything happens, as paragraphs. What is in progress was ended already, by
  // the band change's dialog before this one, so this stops nothing and says only that nothing
  // transmits until the update is done. Not said: that the station keeps receiving, since the main
  // board decodes nothing while its image is sent (main_board.md, Firmware updates).
  function reviewText(p) {
    var out = [];
    if (p.switching) {
      out.push('This station moves to the ' + CHANNEL_NAMES[p.target] + ' channel, ' + p.to + '.' +
        (p.older ? ' That is an older build than the one it runs.' : ''));
    }
    (p.notes || []).forEach(function (n) {
      out.push('What ' + n.version + ' changes:');
      noteLines(n).forEach(function (l) { out.push(l); });
    });
    out.push('Takes ' + p.time + '. Nothing transmits until the update is done.');
    if (updatesMain(p)) {
      out.push('At the end the main board switches the radio off, so that it connects again when you ' +
        'switch it back on.');
    }
    out.push('The update goes on if this phone locks.');
    return out;
  }

  // The other channel's action, under Update: 'Switch to Stable (0.1.0)'. `p` is the plan to it.
  function switchLabel(p) {
    return 'Switch to ' + CHANNEL_NAMES[p.target] + (p.to ? ' (' + p.to + ')' : '');
  }

  // The steps of an update as the progress screen lists them, from GET /api/fw/status: its `plan`
  // (the boards, in order), `step` (the one in hand) and `state`. Each {text, pct, at}: at is
  // 'done', 'now' or 'next'; a failure leaves its step 'now'. pct is the step in hand's progress,
  // '43%', or '': apart from the text, so the sheet keeps it on the row's first line when a long
  // step wraps. `reachable` false means the sidekick is not answering, which at the end of its own
  // update is its restart.
  function stepRows(status, reachable) {
    var rows = [];
    var boards = (status && status.plan) || [];
    boards.forEach(function (b, i) {
      var name = b.board === 'main' ? 'main board' : 'sidekick';
      rows.push({ key: i + ':downloading', text: 'Download the ' + name + '\u2019s image (' + sizeText(b.size) + ')' });
      rows.push({ key: i + ':verifying', text: 'Verify it' });
      if (b.board === 'main') rows.push({ key: i + ':transferring', text: 'Send it to the main board' });
      rows.push({ key: i + ':restarting', text: 'Restart the ' + name + ' into ' + versionLabel(b.version) });
    });
    var state = status ? status.state : 'idle';
    // A failure is shown at the step it happened in (`at`).
    var at = state === 'failed' ? status.at : state;
    var now = (status ? status.step | 0 : 0) + ':' + at;
    if (!reachable && boards.length) now = (boards.length - 1) + ':restarting';
    var idx = -1;
    rows.forEach(function (r, i) { if (r.key === now) idx = i; });
    var allDone = state === 'done';
    return rows.map(function (r, i) {
      var pct = '';
      if (i === idx && (state === 'downloading' || state === 'transferring') && status.size > 0) {
        pct = Math.floor(status.got * 100 / status.size) + '%';
      }
      return { text: r.text, pct: pct, at: allDone || (idx >= 0 && i < idx) ? 'done' : (i === idx ? 'now' : 'next') };
    });
  }

  // Whether an update is in flight, from GET /api/fw/status.
  function busy(status) {
    return !!status && ['downloading', 'verifying', 'transferring', 'restarting'].indexOf(status.state) >= 0;
  }

  // POST /api/fw/start did not get through, so nobody knows whether it arrived: the sidekick can
  // close a connection the browser still holds (wifi_prov.c, lru_purge_enable), and a browser never
  // sends a POST again by itself. What GET /api/fw/status, read a moment later, says of it; `steps`
  // is the plan's. 'started': the sidekick is carrying this plan out, so the request arrived.
  // 'busy': it is carrying out another, and would refuse this one. 'resend': it is not updating, or
  // did not answer the status read either, so the request is sent once more. Only an update in
  // flight counts as arrived: a `failed` or `done` may be an earlier try's, and a Retry sends the
  // same plan.
  function startCheck(status, steps) {
    if (!busy(status)) return 'resend';
    var plan = status.plan || [];
    var same = plan.length === steps.length && steps.every(function (o, i) {
      return plan[i].board === o.board && plan[i].version === o.to;
    });
    return same ? 'started' : 'busy';
  }

  function sizeText(bytes) {
    return bytes >= 1048576 ? (bytes / 1048576).toFixed(1) + ' MB' : Math.round(bytes / 1024) + ' KB';
  }

  // Why the sidekick refused to start, or why an update failed, by its `why` code.
  var WHY_TEXT = {
    offline: 'Connect the sidekick to WiFi with internet',
    busy: 'An update is already running',
    confirming: 'The last update is still being confirmed; try again in a minute',
    pair: 'This update would leave the two boards unable to talk to each other',
    plan: 'The sidekick did not understand the request',
    no_host: 'The main board is not answering',
    radio: 'The main board refused because a radio is attached; switch it off and try again',
    no_slot: 'This main board needs one flash over USB before it can update over the air',
    link: 'The main board stopped answering during the transfer',
    host_restarted: 'The main board restarted during the transfer',
    host_flash: 'The main board could not store the image',
    host: 'The main board refused the image',
    rolled_back: 'New version did not start',
    connect: 'Download failed: the sidekick could not reach the download server; check its WiFi has internet',
    download: 'Download failed',
    http: 'Download failed: the server refused',
    size: 'Verification failed',
    hash: 'Verification failed',
    image: 'Verification failed',
    version: 'Verification failed',
    flash: 'The sidekick could not store the image',
    cancelled: 'Cancelled',
  };
  function whyText(why) {
    return WHY_TEXT[why] || 'Update failed' + (why ? ' (' + why + ')' : '');
  }

  // One line for an update in flight, from GET /api/fw/status. `reachable` is false while the
  // sidekick is not answering, which during an update means it is restarting.
  function progressText(status, reachable) {
    if (!reachable) return 'Restarting the sidekick…';
    if (!status) return 'Starting…';
    var pct = status.size > 0 ? Math.floor(status.got * 100 / status.size) : 0;
    if (status.state === 'downloading') return 'Downloading… ' + pct + '%';
    if (status.state === 'verifying') return 'Verifying…';
    if (status.state === 'transferring') return 'Sending to the main board… ' + pct + '%';
    if (status.state === 'restarting') {
      return status.board === 'main' ? 'Restarting the main board…' : 'Restarting the sidekick…';
    }
    return 'Confirming the new version…';
  }

  // How an update of `board` to `target` ended, from GET /api/fw/status: null while it is still
  // running, else {ok, text}. A main board's ends in the state `done` or `failed`. The sidekick's
  // own ends in its restart, after which it reports what came of it as `last`.
  function outcome(status, board, target) {
    if (!status) return null;
    if (status.state === 'failed') {
      if (status.board === 'main') {
        var on = !status.host ? '' :
          (status.why === 'rolled_back' ? ' — rolled back to ' : ' — still on ') + versionLabel(status.host);
        return { ok: false, text: whyText(status.why) + on };
      }
      return { ok: false, text: whyText(status.why) + ' — still on ' + versionLabel(status.running) };
    }
    if (board === 'main') {
      return status.state === 'done' && status.board === 'main' && status.version === target
        ? { ok: true, text: 'Updated to ' + versionLabel(target) } : null;
    }
    if (status.state !== 'idle') return null;
    var last = status.last;
    if (!last || last.version !== target) return null;
    if (last.result === 'ok') return { ok: true, text: 'Updated to ' + versionLabel(target) };
    if (last.result === 'rolled_back') {
      return { ok: false, text: 'New version did not start — rolled back to ' + versionLabel(status.running) };
    }
    return null;
  }

  return {
    MANIFEST_URLS: MANIFEST_URLS,
    parseVersion: parseVersion,
    versionLabel: versionLabel,
    versionText: versionText,
    channelOf: channelOf,
    channelName: function (channel) { return CHANNEL_NAMES[channel] || ''; },
    switchLabel: switchLabel,
    offers: offers,
    appStale: appStale,
    pushedApp: pushedApp,
    startBody: startBody,
    plan: plan,
    unavailableText: function (why) { return UNAVAILABLE_TEXT[why] || ''; },
    reviewText: reviewText,
    notesFor: notesFor,
    allNotes: allNotes,
    dayText: dayText,
    offerNote: offerNote,
    updatesMain: updatesMain,
    stepRows: stepRows,
    busy: busy,
    startCheck: startCheck,
    sizeText: sizeText,
    whyText: whyText,
    progressText: progressText,
    outcome: outcome,
  };
})();
