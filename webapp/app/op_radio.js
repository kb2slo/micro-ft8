// Operate's radio and the link to it (docs/architecture/webapp.md, The radio bar): no contact and no main board,
// the link dot and its counters, the radio's state, the radio bar and its drawer, the radio's settings rows and
// the amplifier's PTT check, and applying a config reply to them (applyOperateLive(), applySidekickFacts()).
//
// One of Operate's files (docs/architecture/webapp.md, Build: The script by area): plain globals, as helpers.js's
// are, since Operate's parts call each other throughout. Loading it only defines; opRadioInit() is what ran as
// the script loaded, and app.html calls it where that was.

// ===================== Operate: lost contact =====================
// The drawer's dots are deliberately quiet (a glance, not an alarm) and
// self-heal from a brief blip on their own -- see lastConfigOkMs's comment.
// A loss that lasts is the radio bar's No contact state (radioBarState()):
// nothing has answered, or the main board has stopped answering a sidekick that still
// says it is linked. It clears the moment a poll succeeds.
//
// A sidekick with no main board at all is its own state, Main board not connected: the
// sidekick says whether one is linked (host_linked, from the main board's HELLO) on every
// config reply, the ones the main board did not answer included, so the page knows within a
// poll and from its first one, not after a timeout.
var LINK_LOST_MS = 30000; // well past the dots' own 12s STALE_AFTER_MS --
                          // this is "sustained", not "a blip", on purpose
var pageLoadedMs = Date.now();
var sidekickAnswerMs = 0;     // the last config reply of any kind from the sidekick
var mainBoardLinked = null;   // its host_linked: true, false, or null before it has said
var NO_MAIN_TITLE = 'Main board not connected';
var NO_MAIN_HINT = 'Check the cable between the boards and the main board\u2019s power';
function noteSidekickAnswer(cfg) {
  sidekickAnswerMs = Date.now();
  if (cfg && cfg.host_linked !== undefined) mainBoardLinked = String(cfg.host_linked) === '1';
}
// The sidekick is answering and says it has no main board. A reply the main board did not answer
// takes the sidekick 5 s, so its answers come as much as 10 s apart: the last one stands until
// No contact would take over.
function mainBoardAway() {
  return mainBoardLinked === false && (Date.now() - sidekickAnswerMs) <= LINK_LOST_MS;
}
// Nothing useful has answered for LINK_LOST_MS: the main board, since its last good answer; or
// the sidekick, since its last answer of any kind or since this page loaded, so a page that has
// never had an answer says so too.
function linkLost() {
  var now = Date.now();
  if (lastConfigOkMs > 0 && (now - lastConfigOkMs) > LINK_LOST_MS) return true;
  return (now - (sidekickAnswerMs || pageLoadedMs)) > LINK_LOST_MS;
}
// One sentence wherever something needs the main board and it is not there.
function noMainText() { return NO_MAIN_TITLE + '. ' + NO_MAIN_HINT + '.'; }

// ===================== Operate: Link dot (comms-error rate) =====================
// CAT/Audio answer "is the main board responding right now"; Link answers a
// different question -- "is the wire between the main board and the sidekick
// noisy" -- which can be true even while CAT/Audio read perfectly healthy
// (a marginal Grove cable drops occasional frames but the polls themselves
// keep succeeding). Counters are cumulative and never reset except on
// reboot, so "count > 0" is meaningless on a long session -- only a fresh
// increase since the last poll means anything. One fault holds the dot bad
// for LINK_BAD_HOLD_MS rather than clearing on the very next clean poll,
// same reasoning as the main board's own kCompanionQuietMs: a single blip nobody
// would call the link's the important thing, a sustained one already went
// bad. Deliberately excludes sk_ring_gaps and sk_config_retries from the
// dot -- those are about the *browser* falling behind (a backgrounded tab),
// not the physical link, so they stay diagnostics-only (Settings).
var lastLinkFaultTotal = null; // null until the first successful poll
var linkBadUntilMs = 0;
var LINK_BAD_HOLD_MS = 15000;

function updateLinkFaultState(cfg) {
  var faultTotal = cfgNum(cfg, 'porta_crc_errors') + cfgNum(cfg, 'porta_dropped') +
                    cfgNum(cfg, 'sk_crc_errors');
  if (lastLinkFaultTotal !== null && faultTotal > lastLinkFaultTotal) {
    linkBadUntilMs = Date.now() + LINK_BAD_HOLD_MS;
  }
  lastLinkFaultTotal = faultTotal;
}

// Raw counters for Settings -- see this section's own comment for why these
// don't drive the Link dot themselves. Session-cumulative; a reboot (either
// end) resets them to 0, which is expected, not a bug to chase.
function updateDiagCounters(cfg) {
  document.getElementById('diagPorta').textContent =
    cfgCount(cfg, 'porta_crc_errors') + ' / ' + cfgCount(cfg, 'porta_frames_ok');
  document.getElementById('diagPortaDropped').textContent = cfgCount(cfg, 'porta_dropped');
  updateSidekickDiag(cfg);
}

function updateSidekickDiag(cfg) {
  document.getElementById('diagSk').textContent =
    cfgCount(cfg, 'sk_crc_errors') + ' / ' + cfgCount(cfg, 'sk_frames_ok');
  document.getElementById('diagSkRingGaps').textContent = cfgCount(cfg, 'sk_ring_gaps');
  document.getElementById('diagSkRetries').textContent = cfgCount(cfg, 'sk_config_retries');
}

// For display: a counter the reply did not carry is unknown, not 0 -- "0 / 0"
// would read as a healthy link. cfgNum() stays 0 for arithmetic.
function cfgCount(cfg, key) {
  return (cfg[key] === undefined || cfg[key] === '') ? '—' : String(cfgNum(cfg, key));
}

// The sidekick's facts about itself (sk_*). It sends them on every
// /api/config reply, {"ok":false} ones included (host_link.c,
// send_config_reply()), so they are always live and never taken from the
// cache (loadStateCache()).
function applySidekickFacts(cfg) {
  SettingsUi.updateNetInfo(cfg);
  updateSidekickDiag(cfg);
}

// Main-board values -- the Station form, the main board's link counters --
// come only from a reply the main board answered. When it is not answering,
// the form still shows what this browser last saved, and says so.
function setMainBoardLive(live) {
  var note = document.getElementById('stationCached');
  if (live || !Object.keys(lastCfg).length) {
    note.hidden = true;
    return;
  }
  note.textContent = (mainBoardAway() ? NO_MAIN_TITLE : 'The main board is not answering') + '. Station values below are the ones this browser saved' +
    (lastCfgAt ? ' ' + fmtAgo(lastCfgAt) : '') + '.';
  note.hidden = false;
  document.getElementById('diagPorta').textContent = '—';
  document.getElementById('diagPortaDropped').textContent = '—';
}

// ===================== Operate: radio state (webapp.md, The radio bar) =====================

// The last USB_STATUS event: {present, kind, vid, pid}, or null before any. Pushed the instant the
// main board's USB host sees a device, so Found shows before CAT opens.
var usbState = null;
var everCatUp = false;
var MD_NAMES = { 1: 'LSB', 2: 'USB', 3: 'CW', 5: 'AM', 6: 'Digi', 7: 'CWR', 8: 'Tune', 9: 'FSR' };

// What the radio last said of itself (IF;), or null when it has not.
function radioReadBack(cfg) {
  var hz = parseInt(cfg.radio_hz, 10), want = parseInt(cfg.want_hz, 10);
  if (!(hz > 0)) return null;
  return { hz: hz, want: want > 0 ? want : 0, tx: yn(cfg.radio_tx) === 'yes',
           mode: parseInt(cfg.radio_mode, 10), split: yn(cfg.radio_split) === 'yes' };
}

// A RADIO_STATE event (d 7) in the poll's own keys, so radioReadBack() reads it unchanged: the radio's
// report and the wanted dial of the same instant (want_hz), never one without the other (webapp.md, The
// radio bar).
function applyRadioPush(cfg, e) {
  cfg.radio_hz = String(e.hz);
  cfg.radio_tx = e.tx ? '1' : '0';
  cfg.radio_mode = String(e.md);
  cfg.radio_split = e.sp ? '1' : '0';
  if (e.want) cfg.want_hz = String(e.want);
}

// 'none' | 'unknown' | 'found' | 'ready' | 'drift' | 'lost' | 'nodecode'. The radio is "where we put it" when
// it reports the wanted frequency, in Digi, on VFO A without split; anything else is a drift.
function radioChipState(cfg) {
  var cat = yn(cfg.cat_ready) === 'yes', audio = yn(cfg.audio_rx) === 'yes';
  // The HL2 (Settings > Radio): no CAT. The main board says what its transport knows (hl2=). Its stream up is
  // receive only, unless the main board says the radio can be keyed (cat_ready, which firmware built with
  // HL2 transmit off never sends for one: docs/architecture/hl2.md, Safety).
  if (String(cfg.radio) === '6') {
    switch (String(cfg.hl2 || '')) {
      case 'streaming':
        if (!audio) return 'found';
        if (yn(cfg.decode_failed) === 'yes') return 'nodecode';
        return cat ? 'ready' : 'rxonly';
      case 'busy': return 'busy';
      case 'listening': return 'busy';  // Tools > Listen has the receiver; the slot bar says so
      case 'lost': return 'streamlost';
      case 'found': return 'found';
      default: return 'none';  // off, nolink, silent: the slot bar says which
    }
  }
  if (cat) everCatUp = true;
  if (cat && audio) {
    // The radio is fine but the main board's decoder could not start, so nothing decodes.
    if (yn(cfg.decode_failed) === 'yes') return 'nodecode';
    var rs = radioReadBack(cfg);
    // Tune puts the QMX in its SWR Tune mode itself (MD8;), which it reports as CW: not a move.
    var modeMoved = rs && rs.mode !== 6 && yn(cfg.tune) !== 'yes';
    if (rs && rs.want && (rs.hz !== rs.want || modeMoved || rs.split)) return 'drift';
    return 'ready';
  }
  if (usbState && !usbState.present) { everCatUp = false; return 'none'; }
  if (everCatUp && !cat) return 'lost';
  if (usbState && usbState.present) {
    return (usbState.kind === 2 && usbState.vid) ? 'unknown' : 'found';
  }
  return cat || audio ? 'found' : 'none';
}

// The radio's VN reply is its release and its model run together: "1_04_003QMX" reads
// "1.04.003 (QMX)", as QRP Labs names the release. Anything else is shown as sent.
function fmtRadioFirmware(vn) {
  var m = /^(\d+_\d+_\d+)(.*)$/.exec(String(vn));
  if (!m) return String(vn);
  return m[1].replace(/_/g, '.') + (m[2] ? ' (' + m[2] + ')' : '');
}

// The HL2's gateware row for the drawer, or null: the version its discovery reply gave (hl2_gw), so a report
// names it, marked when it is not the one micro-FT8 is tested on (docs/architecture/hl2.md, Gateware).
var HL2_TESTED_GATEWARE = '74.2';
function hl2GatewareRow(cfg) {
  if (String(cfg.radio) !== '6' || !cfg.hl2_gw) return null;
  var v = String(cfg.hl2_gw);
  return ['Gateware', v === HL2_TESTED_GATEWARE ? v : v + ' \u00b7 untested: ' + APP_NAME + ' is tested on ' + HL2_TESTED_GATEWARE];
}

// ===================== Operate: the radio bar (webapp.md, The radio bar) =====================
// One state at a time, highest first:
//   1. on the air: Transmitting (or Tuning), red, with power and SWR, and Stop as its own target;
//   2. a transmission that did not go: Tune stopped by the main board on high SWR, SWR protection tripped
//      (once, or twice in a row), TX aborted for another reason, or Not keyed;
//   3. a firmware update this page is following, no contact with the station (linkLost()), not paired, then a
//      radio problem from radioChipState();
//   4. ready.
// CAT lost while a transmission is on the air keeps Transmitting, so Stop stays where the
// operator's thumb is, and the sub-line says CAT is lost (decided 2026-10-25).
// chip: radioChipState()'s answer. hud: the last TX HUD event, or null. ctx: {tune (Tune is on),
// ourCq (txIsOurCq()), band, freq ("14.074"), radio ("QMX"), swrTrips (tripped transmissions in a
// row, noteTxHud()), swrLatched (the stop was a radio's own latch, at its first trip), act (" · 3 refs · 0000Z 3h12m" or ''), wantMHz (the drift's reading),
// linkLost (linkLost()), unpaired (!paired()), noMain (mainBoardAway()), held (noteHeldStop()'s stop, or
// null), powerLow (an HL2's output is under its setting: SettingsUi.hl2PowerLowText()'s "reads 2.1 W, set 5 W",
// or ''), temp (an HL2's temperature against the one it will not transmit over, hl2TempText()'s "34C/50C", or
// '')}. A firmware update has no state here: the page following one
// shows its progress sheet over every tab, the bar included (webapp.md, Settings › Software update).
// Returns {state, tone: 'red'|'amber'|'grey'|'quiet', main, sub, glyph, label, stop}; stop is the
// Stop button's text, '' when there is nothing on the air to stop.
// An HL2's temperature for the radio bar, from the config reply: "34C/50C", the reading against the temperature
// over which the firmware will not transmit (hl2_temp_c, hl2_temp_max_c; hl2.md, Safety), "34C" on firmware that
// does not transmit, '' with no reading or another radio. Pure: webapp/tests/test_radio_bar.js runs it.
function hl2TempText(cfg) {
  var t = parseInt(cfg.hl2_temp_c, 10), max = parseInt(cfg.hl2_temp_max_c, 10);
  if (String(cfg.radio) !== '6' || !(t > 0)) return '';
  return t + 'C' + (max > 0 ? '/' + max + 'C' : '');
}
function radioBarState(chip, hud, ctx) {
  // The band, then each channel listened to with its frequency (listenedLabel()); the frequency alone without them.
  var where = (ctx.band || '—') + ' · ' + (ctx.chans || (ctx.freq ? ctx.freq + ' MHz' : '—'));
  var radio = ctx.radio || 'Radio';
  var on = hud && hud.active;
  if (on && !hud.aborted && !hud.nk) {
    // Power and SWR are in the slot bar (txReadout()); here, what is on the air and Stop.
    var tuning = ctx.tune || hud.x === 'TUNE';
    var bits = [tuning ? 'Tuning' : 'Sending ' + (hud.x || '')];
    if (hud.hz) bits.push(hud.hz + ' Hz');
    if (hud.batt > -1) bits.push(hud.batt + '%' + (hud.batt <= 20 ? ' battery low' : ' battery'));
    if (chip === 'lost') bits.push('CAT lost');
    if (ctx.powerLow) bits.push('power low');
    if (ctx.temp) bits.push(ctx.temp);
    // The one channel on the air, on whichever band, as the station names it (ctx.txWhere, txChannelOf(),
    // channelBarLabel()); the radio's band's line when it named none.
    return { state: tuning ? 'tune' : 'tx', tone: 'red', main: ctx.txWhere || where, sub: bits.join(' · '), glyph: '●',
             label: '', stop: tuning ? 'Stop Tune' : (ctx.ourCq ? 'Stop CQ' : 'Stop TX') };
  }
  if (on && hud.aborted && TUNE_SWR_STOP.test(hud.reason || '')) {
    return { state: 'tuneswr', tone: 'red', main: 'Tune stopped: high SWR',
             sub: hud.reason.replace(/^Tune: /, '') + ' \u00b7 check the antenna', glyph: '\u2715', label: 'Radio \u203a',
             stop: '' };
  }
  if (on && /swr/i.test(hud.reason || '')) {
    // A radio with a latch of its own (an HL2) stops the station at its first trip, and its reason says so.
    var latchedNow = SWR_LATCHED.test(hud.reason);
    if (latchedNow || (ctx.swrTrips | 0) >= 2 || hud.nk) {
      return { state: 'trip2', tone: 'red', main: latchedNow || ctx.swrLatched ? 'Stopped: high SWR' : 'Stopped: SWR tripped twice',
               sub: 'CQ ended · queue cleared · check the antenna', glyph: '✕', label: 'Radio ›', stop: '' };
    }
    return { state: 'trip', tone: 'red', main: 'SWR protection tripped',
             sub: 'Stopped, not sent · ' + (String(hud.x || '').trim().split(/\s+/)[0] || 'it') +
               ' tries next slot', glyph: '✕', label: 'Radio ›', stop: '' };
  }
  if (on && hud.aborted) {
    return { state: 'aborted', tone: 'red', main: 'TX aborted', sub: hud.reason || 'unknown reason',
             glyph: '✕', label: 'Radio ›', stop: '' };
  }
  if (on && hud.nk) {
    return { state: 'notkeyed', tone: 'amber', main: 'Not keyed',
             sub: 'Not counted: ' + (hud.reason || 'could not key') + (hud.x ? ' · ' + hud.x : ''),
             glyph: '!', label: 'Radio ›', stop: '' };
  }
  // The sidekick answers and has no main board: what to check, which No contact cannot say.
  if (ctx.noMain) {
    return { state: 'nomain', tone: 'red', main: NO_MAIN_TITLE, sub: NO_MAIN_HINT,
             glyph: '\u2715', label: 'Radio \u203a', stop: '' };
  }
  // No answer from the sidekick or the main board for LINK_LOST_MS: nothing below can be trusted.
  if (ctx.linkLost) {
    return { state: 'nolink', tone: 'red', main: 'No contact with the station',
             sub: 'No answer from the sidekick or main board', glyph: '✕', label: 'Radio ›', stop: '' };
  }
  // An SWR sweep keys the radio a point at a time and sends no TX status, so it is said here, on
  // every tab, with its Stop; a tap on the bar opens the sweep page (radio.md, The SWR sweep on the
  // main board). Leaving that page while it runs would otherwise leave no way to see or stop it.
  if (ctx.sweep) {
    return { state: 'sweep', tone: 'red', main: 'SWR sweep running',
             sub: 'A carrier at each point · tap to open the sweep', glyph: '●', label: '', stop: 'Stop sweep' };
  }
  // Not paired: this phone can watch but not transmit or change anything.
  if (ctx.unpaired) {
    return { state: 'unpaired', tone: 'amber', main: where, sub: 'Not paired \u00b7 press the button on the sidekick',
             glyph: '!', label: 'Pair \u203a', stop: '' };
  }
  // A stop the main board made by itself mid-slot (TX aborted, the TX watchdog's included, or Tune
  // ended on high SWR) stays said after the main board stops saying it at the slot's end, until the
  // operator taps the bar or the next transmission starts (noteHeldStop()): said only for the rest
  // of its slot, a stop could show for a second or not at all (bench, 2026-11-20).
  if (ctx.held) return ctx.held;
  // Not on the air, but the last two transmissions tripped: the main board has ended the CQ and
  // the queue and stays stopped until the operator calls CQ, replies or tunes (radio.md, SWR
  // protection trips on a QMX), so the bar keeps saying so until the next transmission.
  if ((ctx.swrTrips | 0) >= 2) {
    return { state: 'trip2', tone: 'red', main: ctx.swrLatched ? 'Stopped: high SWR' : 'Stopped: SWR tripped twice',
             sub: 'CQ ended · queue cleared · check the antenna', glyph: '✕', label: 'Radio ›', stop: '' };
  }
  var problem = {
    found: { tone: 'amber', sub: radio + ' found · syncing', glyph: '…', label: 'Band & radio' },
    drift: { tone: 'amber', sub: 'Radio is on ' + (ctx.wantMHz || 'another frequency') + ' · tap to fix', glyph: '!', label: 'Review ›' },
    lost: { tone: 'red', sub: 'CAT lost · cannot retune', glyph: '✕', label: 'Radio ›' },
    rxonly: { tone: 'amber', sub: 'Receive only · no transmit yet', glyph: '·', label: 'Radio ›' },
    busy: { tone: 'amber', sub: radio + ' busy · another program has it', glyph: '…', label: 'Radio ›' },
    streamlost: { tone: 'red', sub: 'Stream lost', glyph: '✕', label: 'Radio ›' },
    nodecode: { tone: 'red', sub: 'Not decoding · the decoder could not start', glyph: '✕', label: 'Radio ›' },
    unknown: { tone: 'grey', sub: 'Unknown USB device', glyph: '?', label: 'Radio ›' },
    none: { tone: 'grey', sub: 'No radio', glyph: '–', label: 'Radio ›' }
  }[chip];
  if (problem) {
    return { state: chip, tone: problem.tone, main: chip === 'none' ? (ctx.band || '—') + ' · —' : where,
             sub: problem.sub, glyph: problem.glyph, label: problem.label, stop: '' };
  }
  // An HL2 whose last transmission here read under its setting, and is not driven harder after a meter that may
  // be wrong (hl2.md, Transmit): the station works, so it is said where Ready would be, until one reads right.
  if (ctx.powerLow) {
    return { state: 'powerlow', tone: 'amber', main: where, sub: 'TX power low \u00b7 ' + ctx.powerLow + (ctx.temp ? ' \u00b7 ' + ctx.temp : ''), glyph: '!',
             label: 'Radio \u203a', stop: '' };
  }
  // A QMX's dial on no channel (vfoLine()'s `placed`): said here, since the radio's display shows it.
  return { state: 'ready', tone: 'quiet', main: where, sub: radio + ' ready' + (ctx.vfo ? ' \u00b7 VFO on ' + ctx.vfo : '') + (ctx.temp ? ' \u00b7 ' + ctx.temp : '') + (ctx.act || ''), glyph: '✓',
           label: 'Band & radio', stop: '' };
}

// The readout inside the slot bar while we transmit: "4.9 W · SWR 1.30", "Tune · …" while tuning,
// and "0.0 W · no RF" once a transmission keyed keyedMs ago still reads 0 W past its first tone
// and first meter reply (the first poll comes before the first tone, so it reads 0 on every
// transmission): the radio is keyed but sending nothing, and the SWR it reports then means
// nothing. hud: the TX HUD event. tunePct: the radio's Tune % (radio_tune_pct), named while tuning
// when the radio has reported it, since it sets the carrier's power. {text, dead}.
var TX_NO_RF_AFTER_MS = 1500;
function txReadout(hud, tuning, keyedMs, tunePct) {
  if (hud.wrblk) return { text: 'Write blocked', dead: false };
  if (hud.pw === 0 && keyedMs > TX_NO_RF_AFTER_MS) return { text: '0.0 W \u00b7 no RF', dead: true };
  var meter = (hud.pw > -1 ? (hud.pw / 10).toFixed(1) + ' W' : '\u2014 W') + ' \u00b7 ' +
    (hud.swr > -1 ? 'SWR ' + (hud.swr / 100).toFixed(2) : 'SWR \u2014');
  var tune = 'Tune ' + (tunePct !== undefined && tunePct !== null && tunePct !== '' ? tunePct + '% ' : '') + '\u00b7 ';
  return { text: (tuning ? tune : '') + meter, dead: false };
}

// Counts SWR-tripped transmissions in a row, as the main board does (components/swr_trip): a
// transmission that ends without a trip resets it, a trip adds one, and the count is kept per
// transmission, not per event (the HUD repeats every ~500 ms). hud is the new TX HUD event; track
// is {count, cur: {tripped}|null}, changed in place.
// The main board ended Tune on high SWR itself (radio.md, SWR protection trips on a QMX): the TX HUD reason
// "Tune: SWR 9.98 over 3.0". Not a trip of the radio's protection, so it is not counted as one.
var TUNE_SWR_STOP = /^Tune: SWR /;
// A radio with a standing-wave latch of its own (an HL2: docs/architecture/hl2.md, Safety) stops the station at
// its first trip, with the TX HUD reason "SWR protection: latched": counted as the two in a row that stop a QMX
// station, and track.latched says the bar is to word it as one stop.
var SWR_LATCHED = /latched/i;
function noteTxHud(track, hud) {
  if (hud.active && !hud.nk) {
    if (!track.cur) track.cur = { tripped: false };
    if (hud.aborted && /swr/i.test(hud.reason || '') && !TUNE_SWR_STOP.test(hud.reason) && !track.cur.tripped) {
      track.cur.tripped = true;
      track.acked = false;
      track.latched = SWR_LATCHED.test(hud.reason);
      track.count += track.latched ? 2 : 1;
    }
  } else if (!hud.active && track.cur) {
    if (!track.cur.tripped) { track.count = 0; track.latched = false; }
    track.cur = null;
  }
}
var swrTrack = { count: 0, cur: null, latched: false, acked: false };

// Before a tap that starts the station again after it stopped on high SWR (Call CQ, a reply): the operator's
// start is what clears the stop (radio.md, SWR protection trips on a QMX), so it is asked for, once for each
// stop, where the bar's red line could be missed. True to go on. The main board also refuses a start for the
// first seconds after a stop (swr_trip.h, kSwrStopHoldMs), which covers a tap made before this page knew.
function swrStopAsk(track, ask) {
  if ((track.count | 0) < 2 || track.acked) return true;
  if (!ask('The station stopped on high SWR, and transmitting starts it again.\n\nCheck the antenna first. Transmit?')) return false;
  track.acked = true;
  return true;
}

// The stops radioBarState() keeps saying after their slot (its ctx.held). A single SWR trip is not
// one: its QSO tries again next slot, and its state is over when its slot is.
var HELD_STOPS = { aborted: 1, tuneswr: 1 };
// The bar's held stop after a new reading. held: the stop held now, or null. live: radioBarState()
// without a held stop, from the station alone. prevLive: the live state before this one. fresh:
// whether a TX HUD event has arrived on this page, so a stop replayed from the cache of an earlier
// visit is never held. A stop is held as it starts, not while it lasts, so a tap that clears it
// during its slot is not undone by the next reading. The next transmission or Tune clears it.
function noteHeldStop(held, live, prevLive, fresh) {
  if (live.state === 'tx' || live.state === 'tune') return null;
  if (fresh && HELD_STOPS[live.state] && live.state !== prevLive) return live;
  return held;
}
var heldStop = null;   // noteHeldStop()'s: the stop the bar says until the operator has seen it
var radioBarLive = ''; // the state the bar last read from the station alone
var txKeyedAt = 0; // when the TX HUD last went active: txReadout()'s keyedMs

// Minutes to 0000Z as "3h12m", when a POTA activation's day starts over.
function utcDayLeft(nowMs) {
  var d = new Date(nowMs);
  var mins = Math.ceil((Date.UTC(d.getUTCFullYear(), d.getUTCMonth(), d.getUTCDate() + 1) - nowMs) / 60000);
  return Math.floor(mins / 60) + 'h' + String(mins % 60).padStart(2, '0') + 'm';
}

// The radio's band's name ("20m"), the first channel's, else what the main board calls it.
function operatingBandName(cfg) {
  var b = BANDS[radioBandIdx(cfg)];
  if (b) return b.name;
  return cfg.band_name && cfg.band_name !== '?' ? cfg.band_name : '';
}

// The model the radio names in its VN reply ("1_04_003QMX" is a QMX), else from the USB event.
function radioNameOf() {
  if (String(lastCfg.radio) === '6') return 'HL2';
  var m = /^\d+_\d+_\d+([A-Z]+)$/.exec(String(lastCfg.radio_fw || ''));
  if (m) return m[1];
  return usbState && usbState.present && usbState.kind === 0 ? 'QMX' : 'Radio';
}

var drawerOpen = false;
function setDrawerOpen(open) {
  drawerOpen = open;
  var drawer = document.getElementById('opDrawer');
  drawer.classList.toggle('open', open);
  drawer.inert = !open;
  document.getElementById('rbToggle').setAttribute('aria-expanded', open ? 'true' : 'false');
  if (open) {
    closePlusBox();
    renderChannels(lastCfg);
    readRadioBack();
  }
  renderRadioBar();
}

var radioBarShown = '';  // the state renderRadioBar() last drew: a tap on the bar acts on it
function renderRadioBar() {
  var cfg = lastCfg;
  var chip = radioChipState(cfg);
  var khz = currentDockFreqKhz(cfg);
  var rs = radioReadBack(cfg);
  var vfo = vfoLine(cfg, rs);
  var refs = SettingsUi.parseActRefs(cfg);
  var hud = txHud && txHud.active ? txHud : null;
  var ctx = {
    tune: yn(cfg.tune) === 'yes', ourCq: txIsOurCq(),
    band: operatingBandName(cfg),
    freq: khz != null ? khzToMhzLabel(khz) : '', chans: listenedLabel(cfg), radio: radioNameOf(),
    txWhere: (function () { var c = onAirChannel(); return c ? channelBarLabel(c) : ''; })(), swrTrips: swrTrack.count, swrLatched: swrTrack.latched,
    act: refs.length ? ' · ' + refs.length + (refs.length === 1 ? ' ref' : ' refs') + ' · 0000Z ' + utcDayLeft(Date.now()) : '',
    wantMHz: rs ? fmtHzMHz(rs.hz) : '', vfo: vfo && vfo.placed ? vfo.vfo : '', linkLost: linkLost(), unpaired: !paired(), noMain: mainBoardAway(),
    sweep: yn(cfg.swr_sweep) === 'yes', held: null, powerLow: SettingsUi.hl2PowerLowText(cfg),
    temp: hl2TempText(cfg)
  };
  var live = radioBarState(chip, hud, ctx);
  heldStop = noteHeldStop(heldStop, live, radioBarLive, lastTxHudEventMs > 0);
  radioBarLive = live.state;
  ctx.held = heldStop;
  var st = heldStop ? radioBarState(chip, hud, ctx) : live;
  radioBarShown = st.state;
  document.getElementById('tabUnpaired').hidden = paired();
  var bar = document.getElementById('opRadioBar');
  bar.className = 't-' + st.tone + (drawerOpen ? ' open' : '');
  var mainEl = document.getElementById('rbMain');
  var split = radioBarSplit(st.main, operatingBandName(lastCfg), lastCfg);
  mainEl.className = split ? (split.cols ? 'cols' : 'split') : '';
  mainEl.textContent = split ? '' : st.main;
  if (split && split.cols) {
    // More than one band: each band's name over its modes, a receive-only band dimmed.
    split.cols.forEach(function (c) {
      var col = document.createElement('span');
      col.className = 'rbcol' + (c.rx ? ' rx' : '');
      var b = document.createElement('b');
      b.textContent = c.band;
      var i = document.createElement('i');
      i.textContent = c.modes;
      col.appendChild(b);
      col.appendChild(i);
      mainEl.appendChild(col);
    });
  } else if (split) {
    split.groups.forEach(function (g) {
      var b = document.createElement('span');
      b.textContent = g.band;
      var lines = document.createElement('span');
      lines.className = 'rbchans';
      g.lines.forEach(function (t) { var l = document.createElement('span'); l.textContent = t; lines.appendChild(l); });
      mainEl.appendChild(b);
      mainEl.appendChild(lines);
    });
  }
  bar.querySelector('#rbSub .glyph').textContent = st.glyph;
  document.getElementById('rbSubText').textContent = st.sub;
  var label = document.getElementById('rbLabel');
  // With the drawer open the bar has no label: the chevron closes it (maintainer, 2026-12-25). It read Close, in
  // the place Stop takes while something is on the air, and a tap aimed at Close as a transmission started
  // landed on Stop TX (on the air, 2026-12-25: it cut a call 4 s in).
  label.textContent = st.label;
  label.hidden = !!st.stop || drawerOpen;
  var stop = document.getElementById('rbStop');
  stop.hidden = !st.stop;
  stop.textContent = st.stop || 'Stop TX';
  renderRadioDrawer(cfg, st.state === 'nomain' || st.state === 'nolink' || st.state === 'unpaired' ? st.state : chip);
}

// The drawer's radio half: a problem state's note and actions first, the read-back rows, Tune.
function renderRadioDrawer(cfg, st) {
  var rows = [], note = '';
  var dev = usbState && usbState.present ? fmtUsbDevice(usbState.kind, usbState.vid, usbState.pid) : '';
  var cat = yn(cfg.cat_ready) === 'yes', audio = yn(cfg.audio_rx) === 'yes';
  if (st === 'unpaired') {
    note = 'This phone is not paired, so it can watch but not transmit or change anything. Press the button on top of the sidekick; this clears within a few seconds.';
  } else if (st === 'nomain') {
    note = 'The sidekick is running and has no main board to talk to, so nothing can be received, sent or changed. ' +
      NO_MAIN_HINT + ': the cable goes from the sidekick to the main board\u2019s Port A. This clears by itself within a few seconds.';
  } else if (st === 'nolink') {
    note = 'Nothing has answered for 30 seconds. Check that the phone is still on the station’s WiFi, that the sidekick is powered, and the Port A cable between the sidekick and the main board. This clears by itself once it answers.';
  } else if (st === 'none') {
    note = 'Plug the radio into the main board’s USB-C port. A charge-only cable shows nothing.';
  } else if (st === 'unknown') {
    rows.push(['USB device', dev]);
    note = 'Not a radio ' + APP_NAME + ' knows. It supports the QMX.';
  } else if (st === 'found') {
    rows.push(['USB', dev || 'seen'], ['CAT', cat ? 'up' : 'waiting'], ['Audio in', audio ? 'up' : 'waiting'],
              ['VFO', 'set once CAT is up']);
    note = 'The radio takes about ten seconds to be ready after it is plugged in. Nothing to press.';
  } else if (st === 'nodecode') {
    rows.push(['USB', dev || 'QMX'], ['Decoder', 'could not start']);
    if (cfg.radio_fw) rows.push(['Radio firmware', fmtRadioFirmware(cfg.radio_fw)]);
    note = 'The radio is connected but the main board could not start its decoder (out of memory), so nothing will decode. It retries every 10 seconds. Restart the main board; if it keeps happening, report it.';
  } else if (st === 'lost') {
    rows.push(['USB', dev || 'seen'], ['CAT', 'stopped answering']);
    note = 'A slot that cannot be keyed is skipped and not counted. It transmits again once CAT answers.';
  } else if (String(cfg.radio) === '6') {
    // The HL2 is not on USB and reports no dial of its own: what it is, and its gateware row below.
    rows.push(['Radio', 'HL2 on Ethernet']);
  } else {
    rows.push(['USB', dev || 'QMX']);
    // The version the radio reports (VN;), as the QRP Labs release names it: 1_04_004 reads 1.04.004.
    if (cfg.radio_fw) rows.push(['Radio firmware', fmtRadioFirmware(cfg.radio_fw)]);
    var rs = radioReadBack(cfg);
    if (rs) {
      rows.push(['Radio reports', (st === 'ready' ? 'on ' : '') + fmtHzMHz(rs.hz) + ' MHz · ' + (MD_NAMES[rs.mode] || 'mode ' + rs.mode) +
                 (rs.split ? ' · split' : '') + (rs.tx ? ' · transmitting' : '')]);
      if (rs.want && st !== 'ready') rows.push([APP_NAME + ' set', fmtHzMHz(rs.want) + ' MHz · Digi']);
    } else {
      rows.push(['Radio reports', '—']);
    }
    if (st === 'drift') note = 'The radio is not where ' + APP_NAME + ' put it: a knob was turned, or another program changed it.';
  }
  var gw = st === 'unpaired' || st === 'nomain' || st === 'nolink' ? null : hl2GatewareRow(cfg);
  if (gw) rows.push(gw);
  // Ready says it in one line, so the drawer stays short; a problem state lists the rows. Its frequency is the VFO
  // line's, under the frequency rows (vfoLine()).
  var summary = '';
  if (st === 'ready') {
    summary = rows.filter(function (r) { return r[0] !== 'Radio reports'; })
      .map(function (r) { return r[0] === 'USB' ? r[1] : r[0] === 'Radio firmware' ? 'FW ' + r[1] : r[0] === 'Gateware' ? 'gateware ' + r[1] : r[1]; })
      .filter(function (t) { return t && t !== '\u2014'; }).join(' \u00b7 ');
    rows = [];
  }
  document.getElementById('opRadioSummary').textContent = summary;
  var vfo = (st === 'ready' || st === 'drift') ? vfoLine(cfg, radioReadBack(cfg)) : null;
  var vfoEl = document.getElementById('opVfoLine');
  vfoEl.hidden = !vfo;
  vfoEl.textContent = '';
  if (vfo) {
    vfoEl.appendChild(document.createTextNode('VFO '));
    var vb = document.createElement('b');
    vb.textContent = vfo.vfo + ' MHz';
    vfoEl.appendChild(vb);
    vfoEl.appendChild(document.createTextNode(vfo.placed
      ? ' \u00b7 set there to hear all your channels. You still transmit on the channel you pick.' : vfo.notes.length ? ' \u00b7 the radio\u2019s dial; ' + vfo.notes.join(', ') : ' \u00b7 the radio\u2019s dial'));
  }
  var dl = document.getElementById('opRadioRows');
  dl.innerHTML = rows.map(function (r) { return '<dt>' + esc(r[0]) + '</dt><dd>' + esc(r[1]) + '</dd>'; }).join('');
  document.getElementById('opRadioNote').textContent = note;
  var retune = document.getElementById('opRadioRetune');
  retune.hidden = !(st === 'drift' || st === 'lost' || st === 'nodecode');
  retune.textContent = st === 'drift' ? 'Put it back' : (st === 'lost' ? 'Retry now' : 'Retune VFO');
  // A problem's note and actions come first.
  document.getElementById('opRadioProblem').hidden = !note && retune.hidden;
  // An HL2 has a Tune carrier on firmware that transmits on one (hl2_tx_max_mw).
  // Tune is the one button on Ready's line, for every radio: on the channel that transmits, or, once the channels that
  // transmit span more than one band, on the one picked from its list (opRadioInitBar()).
  var hl2 = String(cfg.radio) === '6';
  var noTune = hl2 && !(parseInt(cfg.hl2_tx_max_mw, 10) > 0);
  tuneOffered = !noTune && (st === 'ready' || st === 'drift');
  var tune = document.getElementById('opTune');
  tune.hidden = !tuneOffered;
  tune.textContent = 'Tune: ' + (yn(cfg.tune) === 'yes' ? 'On' : 'Off');
  renderChannels(cfg);

  // Tune: power and SWR large enough to read while adjusting a tuner.
  var meter = document.getElementById('opRadioTuneMeter');
  var tuning = yn(cfg.tune) === 'yes' && txHud && txHud.active;
  meter.hidden = !tuning;
  if (tuning) meter.textContent = tuneReadout();
}

function tuneReadout() {
  var parts = [];
  parts.push(txHud.pw > -1 ? (txHud.pw / 10).toFixed(1) + ' W' : '\u2014 W');
  parts.push(txHud.swr > -1 ? 'SWR ' + (txHud.swr / 100).toFixed(2) : 'SWR \u2014');
  return parts.join('  ');
}

// Asks the radio for its state; the answer arrives in the next config read. Quiet: no status
// message, and a refusal (TX on the air, CAT down) just leaves the drawer as it was.
async function readRadioBack() {
  if (!MicroFT8Pairing.getToken()) return;
  try {
    var r = await MicroFT8Pairing.authFetch('/api/radio/read', { method: 'POST' });
    if (r.ok) setTimeout(function () { ConfigUi.loadConfig(); }, 400);
  } catch (e) { /* the drawer keeps its last reading */ }
}

// Settings › Amplifier: the QMX's own PTT outputs (radio_bands, radio_ptt: four characters a band,
// TX PTT +5V, TX PTT grounded, RX PTT +5V, RX PTT grounded) against how the amp is keyed (amp_ptt:
// 1 grounded, 2 +5V), on each active band the radio has. The keying output alone on: either TX
// output on with it would key the amp from both, and an RX one keys it on receive. Returns
// {state: 'off' | 'unread' | 'ok' | 'bad', lines}: off with the amplifier switch Off (amp) or
// amp_ptt not set, unread before the main board has read this radio's settings.
function ampPttCheck(cfg) {
  var mode = parseInt(cfg.amp_ptt, 10);
  if (String(cfg.amp) !== '1' || (mode !== 1 && mode !== 2)) return { state: 'off', lines: [] };
  if (cfg.radio_bands === undefined || cfg.radio_ptt === undefined) return { state: 'unread', lines: [] };
  var NAMES = ['TX PTT +5V', 'TX PTT grounded', 'RX PTT +5V', 'RX PTT grounded'];
  var want = mode === 1 ? '0100' : '1000';
  var bands = String(cfg.radio_bands).trim().split(/\s+/);
  var ptt = String(cfg.radio_ptt).trim().split(/\s+/);
  var active = parseActiveBands(cfg.active_bands);
  var lines = [];
  if (String(cfg.radio_ptt_serial) === '1') {
    lines.push('The PTT jack is a serial port (System config › GPS & Ser. ports › Serial 6 on PTT is ENABLED): the amplifier will not key.');
  }
  bands.forEach(function (b, i) {
    var m = parseInt(b, 10);
    if (!(m > 0) || (active.any && !active.want[m])) return;
    var got = ptt[i] || '????';
    if (got === want) return;
    var on = [];
    var unread = false;
    for (var k = 0; k < 4; k++) {
      if (got[k] === '1') on.push(NAMES[k]);
      else if (got[k] !== '0') unread = true;
    }
    lines.push(m + ' m: ' + (unread ? 'not read' : on.length ? on.join(', ') + ' on' : 'no PTT output on'));
  });
  return { state: lines.length ? 'bad' : 'ok', lines: lines };
}

function renderAmpPttCheck(cfg) {
  var el = document.getElementById('ampPttCheck');
  if (!el) return;
  var c = ampPttCheck(cfg);
  el.hidden = c.state === 'off';
  el.classList.toggle('warn', c.state === 'bad');
  var keyed = parseInt(cfg.amp_ptt, 10) === 2 ? 'TX PTT +5V' : 'TX PTT grounded';
  if (c.state === 'unread') el.textContent = 'The QMX\'s PTT settings are read when it connects; not read yet.';
  else if (c.state === 'ok') el.textContent = 'The QMX (' + (cfg.radio_model || 'model unknown') + ') has ' + keyed + ' alone on every active band.';
  else if (c.state === 'bad') el.textContent = 'The QMX will not key the amp as set. It needs ' + keyed + ' alone on, set in its menu (Band config.) or with the button below:\n' + c.lines.join('\n');
  // Set it: the main board writes the radio's own settings (architecture/radio.md, Setting the PTT
  // outputs), and its progress comes back as radio_ptt_write.
  var w = String(cfg.radio_ptt_write || '');
  var writing = w === 'writing';
  document.getElementById('ampPttSetRow').hidden = !(c.state === 'bad' || writing);
  document.getElementById('ampPttSet').disabled = writing;
  if (writing) el.textContent += '\nWriting to the radio…';
  else if (w.indexOf('failed') === 0) el.textContent += '\nThe last write ' + w + '.';
}

// Settings › Radio & bands › In the radio: the radio's own settings (RADIO_SETTINGS and
// radioSettingRefusal() in radio_settings.js, shared with swr.html), each in its row here
// (architecture/radio.md, The radio's settings in Radio & bands). A row shows once the main board has
// read the setting from this radio; a change is posted to /api/radio/setting and written to the radio,
// whose next read is what the field then shows. Nothing is stored on the station.
var RADIO_SETTING_ROW = { radio_tune_pct: 'radioTuneRow', radio_pa_volts: 'radioPaVoltsRow' };

function renderRadioSettings(cfg) {
  var any = false;
  RADIO_SETTINGS.forEach(function (s) {
    var have = cfg[s.key] !== undefined && cfg[s.key] !== null && cfg[s.key] !== '';
    document.getElementById(RADIO_SETTING_ROW[s.key]).hidden = !have;
    any = any || have;
    var input = document.getElementById(s.key);
    if (have && document.activeElement !== input) input.value = String(cfg[s.key]);
  });
  document.getElementById('radioSettings').hidden = !any;
  var w = String(cfg.radio_setting_write || '');
  var status = document.getElementById('radioSettingStatus');
  status.hidden = !(w === 'writing' || w.indexOf('failed') === 0);
  status.classList.toggle('warn', w.indexOf('failed') === 0);
  status.textContent = w === 'writing' ? 'Writing to the radio…' : 'The last write ' + w + '.';
  RADIO_SETTINGS.forEach(function (s) { document.getElementById(s.key).disabled = w === 'writing'; });
  // One tap to the Tune % the SWR sweep reads true at, offered while the radio holds another.
  var fix = document.getElementById('tuneFix25');
  var tune = cfg.radio_tune_pct;
  fix.hidden = tune === undefined || tune === null || tune === '' || parseFloat(tune) === TUNE_PCT_FOR_SWEEP;
  fix.textContent = 'Set it to ' + TUNE_PCT_FOR_SWEEP + '%';
  fix.disabled = w === 'writing';
}

// The bands the radio transmits on (radio_band_tx 1), which Set it writes: the operator's choice in
// the radio, left as it is.
function radioTransmitBands(cfg) {
  var bands = String(cfg.radio_bands || '').trim().split(/\s+/);
  var tx = String(cfg.radio_band_tx || '').trim().split(/\s+/);
  return bands.filter(function (b, i) { return tx[i] === '1'; });
}

// applyOperateLive(), below: Operate's live state -- the radio bar, the
// drawer's CAT/audio/link dots, band grid and frequency field. Safe to call on
// every poll tick -- never touches Settings' inputs, and never rebuilds the
// band grid's *buttons* (that only happens in setForm(), same reasoning as the
// comment there: rebuilding while the operator has a control open would yank
// it out from under them). renderChannels()'s syncDockBandGrid() only re-classes the
// already-built buttons, which is what makes a band changed some other way
// than this page show up here without a reload; renderChannels() redraws the
// channels only when they change, and never a frequency being edited. One gap this doesn't close: if the
// device also changed active_bands so the new band isn't among the buttons
// already built, the highlight silently fails to apply until the next full
// setForm().
function applyOperateLive(cfg) {
  // The radio's bands arrive after link-up and change only with the radio, so the grids are
  // rebuilt then and not on every poll.
  if (String(cfg.radio_bands || '') !== builtRadioBands) {
    buildBandRows(cfg);
    buildDockBandGrid(cfg);
  }
  renderAmpPttCheck(cfg);
  renderRadioSettings(cfg);
  LogUi.updateLogFree(cfg);
  renderChannels(cfg);
  // "bad" (not just "unknown") only once we've had at least one real answer
  // from the main board this session -- otherwise a cold boot reading the localStorage
  // cache before the first live poll would flash every dot red for no reason.
  var haveLiveConfig = lastConfigOkMs > 0;
  var catOk = yn(cfg.cat_ready) === 'yes';
  setDotState('dotCat', catOk, haveLiveConfig && !catOk);
  // audio_rx is deliberately stricter than "streaming is engaged" -- the main board
  // only sends it true when a real USB audio frame arrived in the last
  // couple of seconds, not merely that the pipe is open (see
  // porta_host_config_snapshot() in poe_p4/main/porta_host.cpp).
  var audioOk = yn(cfg.audio_rx) === 'yes';
  setDotState('dotAudio', audioOk, haveLiveConfig && !audioOk);

  updateLinkFaultState(cfg);
  var linkFaultRecent = Date.now() < linkBadUntilMs;
  setDotState('dotLink', haveLiveConfig && !linkFaultRecent, linkFaultRecent);
  updateDiagCounters(cfg);
  SettingsUi.updateNetInfo(cfg);

  renderRadioBar();
  renderActLine();
  renderCqRow();
}

// Shared by the header dots: "up" (confirmed good), "bad" (confirmed
// not-good) or neither (unknown -- never confirmed either way, e.g. before
// the first successful poll). Clearing 'stale' here means a fresh answer
// always wins immediately rather than waiting for updateLinkFreshness()'s
// next tick to notice.
function setDotState(id, ok, bad) {
  var el = document.getElementById(id);
  el.classList.remove('stale');
  el.classList.toggle('up', ok);
  el.classList.toggle('bad', bad);
}

// Missing/unparseable reads as 0 rather than NaN -- a config snapshot that
// predates these keys (or a board, like poe_p4, that doesn't send them) must
// not make every arithmetic comparison against this value permanently false.
function cfgNum(cfg, key) {
  var v = parseInt(cfg[key], 10);
  return isNaN(v) ? 0 : v;
}

// What ran as app.html's script loaded, run from there at the same place.
function opRadioInit() {
  document.getElementById('tuneFix25').onclick = function () {
    var input = document.getElementById('radio_tune_pct');
    input.value = String(TUNE_PCT_FOR_SWEEP);
    input.onchange();
  };

  RADIO_SETTINGS.forEach(function (s) {
    var input = document.getElementById(s.key);
    input.onchange = function () {
      var v = input.value.trim();
      var why = radioSettingRefusal(s, v);
      if (why) {
        failMsg(why);
        input.value = String(lastCfg[s.key] || '');
        return;
      }
      if (v === String(lastCfg[s.key])) return;
      radioPost('/api/radio/setting', s.key + '=' + v, 'Setting ' + s.name.toLowerCase() + '…').then(function (ok) {
        if (!ok) input.value = String(lastCfg[s.key] || '');
      });
    };
  });

  document.getElementById('ampPttSet').onclick = function () {
    var mode = parseInt(lastCfg.amp_ptt, 10);
    if (mode !== 1 && mode !== 2) return;
    var keyed = mode === 2 ? 'TX PTT +5V' : 'TX PTT grounded';
    var bands = radioTransmitBands(lastCfg);
    if (!confirm('Set ' + keyed + ' on the QMX for each band it transmits on (' + bands.join(', ') +
                 ' m), and turn its other PTT outputs off? This changes the settings saved in the radio, as its menu would.')) return;
    radioPost('/api/radio/ptt', String(mode), 'Setting the radio\'s PTT outputs…');
  };
}

// What ran as app.html's script loaded, run from there at the same place.
// The radio bar's and drawer's buttons, wired where the script held them, after the network pages'.
function opRadioInitBar() {
  document.getElementById('opRadioRetune').onclick = function () {
    radioPost('/api/radio/connect', undefined, 'Retuning the radio…')
      .then(function () { return readRadioBack(); })
      .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
  };
  // The bar's chevron, body and label open and close the drawer; opening asks
  // the radio for its state. Stop is a separate button (rbStop, below).
  document.getElementById('rbToggle').onclick = function () {
    heldStop = null;  // seen: the bar goes back to what the station says now (noteHeldStop())
    if (radioBarShown === 'sweep') { location.href = 'swr.html'; return; }  // the way back to a running sweep
    setDrawerOpen(!drawerOpen);
  };
  // The open drawer closes by a drag down on the bar, its header (sheet_drag.js; webapp.md, Sheets close by a
  // drag). The drawer is not slid: its height shrinks, the grid row its own transition moves, here set in px by
  // the finger, so the bar comes down under the finger and the decodes get their room back as it goes. Let go,
  // the row is taken on to nothing or back to the height it had, in px since a length does not ease into a
  // fraction, and then given back to the stylesheet. Stop and the bar's other buttons keep their own press.
  var drawer = document.getElementById('opDrawer'), dragFrom = 0, dragDone = null;
  SheetDrag.attach(document.getElementById('opRadioBar'), {
    height: function () {
      clearTimeout(dragDone);
      dragFrom = drawer.querySelector('.drawerclip').getBoundingClientRect().height;
      return dragFrom;
    },
    enabled: function () { return drawerOpen; },
    skip: function (t) { var b = t.closest('button'); return !!b && b.id !== 'rbToggle'; },
    move: function (dy) {
      drawer.style.transition = 'none';
      drawer.style.gridTemplateRows = Math.max(0, dragFrom - dy).toFixed(1) + 'px';
    },
    end: function (close) {
      void drawer.offsetHeight;   // the height the finger left it at is where the transition starts
      drawer.style.transition = '';
      drawer.style.gridTemplateRows = (close ? 0 : dragFrom) + 'px';
      if (close) setDrawerOpen(false);
      dragDone = setTimeout(function () { drawer.style.gridTemplateRows = ''; }, 300);
    }
  });
  // Tune: a carrier until tapped again (tuneTap()). While every channel that transmits is on one band, on the first of
  // them (tuneChannel()), as a QMX always has; once they span more than one band, Tune opens a pick list of them, Call
  // CQ's drop-down and its rows (fillChannelMenu()), and tunes the one picked. Tune: On stops it, whichever.
  DV_PANELS.opTune = {
    sheet: 'tuneSheet',
    menu: true,
    own: true,
    bar: 'opRadioMoreRow',
    up: true,
    fill: function () { fillChannelMenu('tuneRows', 'tuneNote', function (r) { tuneTap(r.chan, false); }); },
    tap: function () { return false; },
    apply: function () {},
  };
  document.getElementById('opTune').onclick = function () {
    if (yn(lastCfg.tune) === 'yes') { tuneTap(null, true); return; }
    if (cqCallModel(lastCfg).menu) { openDvPanel('opTune'); return; }
    tuneTap(tuneChannel(lastCfg), false);
  };
  // Stop during our own CQ ends the CQ too (webapp.md, The CQ row) -- otherwise
  // it stays queued and the next CQ just goes out a cycle later, exactly the
  // surprise the operator asked to fix. The CQ's drop is quiet (authPostQuiet,
  // same reasoning as applyChannels()'s own multi-step sequence) so the
  // visible message stays "Stopping CQ… ok." from the cancel itself, and only
  // fires once that cancel actually succeeded. Decided at the tap, from what is
  // on the air (txIsOurCq()).
  document.getElementById('rbStop').onclick = function () {
    // A sweep ends on the one stop control, as the sweep page's Stop does (porta_host_tx_cancel()).
    if (yn(lastCfg.swr_sweep) === 'yes') {
      radioPost('/api/tx/cancel', undefined, 'Stopping the sweep…')
        .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
      return;
    }
    // Tune is not a queued transmission: ending it is the Tune control's own off.
    if (yn(lastCfg.tune) === 'yes') {
      radioPost('/api/radio/tune', '0', 'Stopping Tune…')
        .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
      return;
    }
    var stoppingCq = txIsOurCq();
    var cqId = cqEntryId();
    radioPost('/api/tx/cancel', undefined, stoppingCq ? 'Stopping CQ…' : 'Stopping TX…')
      .then(function (ok) {
        if (ok && stoppingCq && cqId) return authPostQuiet('/api/queue/cancel', cqId);
      })
      .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
  };
}
