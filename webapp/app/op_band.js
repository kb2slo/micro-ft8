// Operate's band and channels (docs/architecture/webapp.md, Band and frequency): the channels listened to, the
// drawer's band grid, the listen chips, the frequency rows, and a band or frequency change with the
// confirmation it asks first (askConfirm(), the page's one confirmation dialog, which Software update's review
// uses too).
//
// One of Operate's files (docs/architecture/webapp.md, Build: The script by area): plain globals, as helpers.js's
// are, since Operate's parts call each other throughout. Loading it only defines. Its load-time statements ran
// at two places, with the Settings form's between them: opBandInit() is the chips' and frequency rows', and
// opBandInitDrawer() the dialog's and the drawer's; app.html calls each where it ran.

// ===================== The channels listened to (webapp.md, Band and frequency; decode.md, Channels) =====================
// Each band listens to FT8's channel, FT4's, or both: Station's listen<N>, 1, 2 or 3, FT8 alone when unset. A
// channel's frequency is the band's dial for its mode: FT8's (bandN, else its default), FT4's from BANDS. Both are
// heard only where the radio's window holds them: a QMX's I/Q, FT4's dial from 33 kHz below FT8's to 6 kHz above it
// (qmx_iq_channel.h: the channel's centre 13.5 kHz plus the offset, 1.5 kHz either side, inside 21 kHz of the LO);
// an HL2's receiver, the two dials up to 34 kHz apart either way (hl2_rx_frontend.h: its NCO goes midway).
// Mirrors station_plan() (station_channel.h); webapp/tests/test_channels.js holds both to the same cases.
var QMX_FT4_BESIDE_MIN_HZ = -33000;
var QMX_FT4_BESIDE_MAX_HZ = 6000;
var HL2_FT4_BESIDE_MAX_HZ = 34000;
var LISTEN_FT8 = 1, LISTEN_FT4 = 2, LISTEN_BOTH = 3;
function listenMask(cfg, idx) {
  var v = parseInt(cfg['listen' + idx], 10);
  return v >= LISTEN_FT8 && v <= LISTEN_BOTH ? v : LISTEN_FT8;
}
// Whether FT8 and FT4 can be heard together on band idx with the radio in use.
// Band idx's FT4 dial in kHz: its ft4band<N>, else BANDS' standard.
function bandFt4Khz(cfg, idx) {
  var band = BANDS[idx];
  if (!band) return null;
  var v = cfg['ft4band' + idx];
  return (v !== undefined && v !== null && v !== '') ? parseFloat(v) : band.ft4;
}
function bandBothFit(cfg, idx) {
  var band = BANDS[idx];
  var radio = String(cfg.radio || '2');  // 2 a QMX, 6 an HL2
  if (!band || (radio !== '2' && radio !== '6')) return false;
  var ft8 = parseFloat(bandFreq(cfg, idx) || band.ft8);
  var apart = Math.round((bandFt4Khz(cfg, idx) - ft8) * 1000);
  if (radio === '6') return Math.abs(apart) <= HL2_FT4_BESIDE_MAX_HZ;
  return apart >= QMX_FT4_BESIDE_MIN_HZ && apart <= QMX_FT4_BESIDE_MAX_HZ;
}
// Band idx's two channels, each { mode, khz, dial_hz, on }: on as the station hears them, so both where they do
// not fit is FT8 alone, as the main board plans it. [] for a band not known.
function bandChannels(cfg, idx) {
  var band = BANDS[idx];
  if (!band) return [];
  var ft8 = parseFloat(bandFreq(cfg, idx) || band.ft8);
  var mask = listenMask(cfg, idx);
  if (mask === LISTEN_BOTH && !bandBothFit(cfg, idx)) mask = LISTEN_FT8;
  var ft4 = bandFt4Khz(cfg, idx);
  return [{ mode: 'FT8', khz: ft8, dial_hz: Math.round(ft8 * 1000), on: !!(mask & LISTEN_FT8) },
          { mode: 'FT4', khz: ft4, dial_hz: Math.round(ft4 * 1000), on: !!(mask & LISTEN_FT4) }];
}
// The band the radio's dial is on, Station's band_sel; -1 before the config is read.
function radioBandIdx(cfg) {
  var idx = (cfg.band_sel !== undefined && cfg.band_sel !== null) ? parseInt(cfg.band_sel, 10) : NaN;
  return BANDS[idx] ? idx : -1;
}
// The operating band: the one the drawer, the CQ row and Tune are on. It is the radio's band, but on an HL2 it is
// the CQ band, Station's cq_band, any band the station listens to (webapp.md, Band and frequency; station.h,
// station_cq_band()): choosing another band already listened to changes this and nothing the radio receives.
function operatingBandIdx(cfg) {
  var cur = radioBandIdx(cfg);
  var cq = parseInt(cfg.cq_band, 10);
  if (cur < 0 || !rxBandsOffered(cfg) || !BANDS[cq] || cq === cur) return cur;
  return rxBandsBesideRadio(cfg).indexOf(BANDS[cq]) >= 0 ? cq : cur;
}
// The operating band's channels listened to now.
function listenedChannels(cfg) {
  return bandChannels(cfg, operatingBandIdx(cfg)).filter(function (c) { return c.on; });
}
// A tap on band idx's `mode` chip: { mask, note }. Where both fit, a chip toggles and one always stays on; where
// they do not, the other chip switches to it and the dial moves, and the note says why.
function listenChipTap(cfg, idx, mode) {
  var band = BANDS[idx];
  var chans = bandChannels(cfg, idx);
  var bit = mode === 'FT4' ? LISTEN_FT4 : LISTEN_FT8;
  var mask = (chans[0] && chans[0].on ? LISTEN_FT8 : 0) | (chans[1] && chans[1].on ? LISTEN_FT4 : 0);
  if (mask & bit) {
    if (mask === bit) return { mask: mask, note: 'The station listens to at least one channel.' };
    return { mask: mask & ~bit, note: '' };
  }
  if (bandBothFit(cfg, idx)) return { mask: mask | bit, note: '' };
  var other = chans[mode === 'FT4' ? 0 : 1];
  var mine = chans[mode === 'FT4' ? 1 : 0];
  return { mask: bit, note: 'On ' + band.name + ' FT8 and FT4 are ' + Math.round(Math.abs(chans[1].khz - chans[0].khz)) +
           ' kHz apart, and the radio hears one at a time: ' + mode + ' replaces ' + other.mode + ', and the dial moves to ' +
           khzToMhzLabel(mine.khz) + ' MHz.' };
}
// ===================== Other bands listened to (webapp.md, Band and frequency; decode.md, Channels) =====================
// An HL2 has a receiver to spare, so it can listen to a band beside the operating one: Station's rx_bands, a set of
// bands by their metres ("80", "80 30"), which the operating band is never part of while it is the operating band.
// The radio's low-pass is then the highest band's, and the main board moves it for a transmission on a lower band and
// back afterwards (hl2.md, Safety), so the station transmits on the operating band whatever else it listens to.
// The main board decides what the radio carries and refuses the rest with the reason; HL2_RECEIVERS only saves a
// tap that would be refused, by making a tap on a second band a switch to it.
var HL2_RECEIVERS = 2;
function rxBandsOffered(cfg) { return String(cfg.radio) === '6'; }
// A band list of Station's ("80 30", rx_bands or rx_only_bands) as a set by metres.
function bandListSet(text) {
  var want = {};
  String(text || '').split(/[ ,]+/).forEach(function (t) { if (t) want[t.replace(/m$/i, '')] = true; });
  return want;
}
// The bands of rx_bands other than the radio's own, as BANDS entries in band order: what the main board listens
// to beside band_sel.
function rxBandsBesideRadio(cfg) {
  if (!rxBandsOffered(cfg)) return [];
  var want = bandListSet(cfg.rx_bands);
  var cur = radioBandIdx(cfg);
  return BANDS.filter(function (b) { return b.i !== cur && want[String(b.n)]; });
}
// Every band the station listens to but the operating one, in band order: the drawer's other bands.
function rxBandsListened(cfg) {
  var cur = operatingBandIdx(cfg);
  var radio = BANDS[radioBandIdx(cfg)];
  var all = rxBandsBesideRadio(cfg).concat(radio && rxBandsOffered(cfg) ? [radio] : []);
  return all.filter(function (b) { return b.i !== cur; }).sort(function (a, b) { return a.i - b.i; });
}
// Whether the station never keys on band idx (Station's rx_only_bands).
function bandRxOnly(cfg, idx) {
  return !!BANDS[idx] && !!bandListSet(cfg.rx_only_bands)[String(BANDS[idx].n)];
}
// The rx_only_bands to write for band `n` (its metres) set receive only or not.
function rxOnlyValue(cfg, n, on) {
  var want = bandListSet(cfg.rx_only_bands);
  return BANDS.filter(function (b) { return b.n === n ? on : want[String(b.n)]; }).map(function (b) { return b.n; }).join(' ');
}
// The config lines that make band idx the operating band, in the order they are applied. One already listened to
// becomes the CQ band and nothing else changes; any other replaces the operating band, and the other bands stay.
function operatingBandLines(cfg, idx) {
  var cur = radioBandIdx(cfg);
  if (!rxBandsOffered(cfg)) return 'band_sel=' + idx;
  var beside = rxBandsBesideRadio(cfg);
  if (idx === cur || beside.indexOf(BANDS[idx]) >= 0) return 'cq_band=' + idx;
  var cq = operatingBandIdx(cfg);
  if (cq === cur) return 'band_sel=' + idx;
  var next = beside.filter(function (b) { return b.i !== cq; }).concat([BANDS[idx]]).sort(function (a, b) { return a.i - b.i; });
  return 'rx_bands=' + next.map(function (b) { return b.n; }).join(' ') + '\ncq_band=' + idx;
}
// The drawer's chips: every band Operate offers but the operating one, each { band, on, modes }; modes is what that
// band listens to, from its own listen<N>, as the main board plans it. A band listened to that Operate does not
// offer, one no longer active, keeps its chip, so it can be turned off (bench, 2026-12-16: 30m listened to and not
// active had none). [] on a radio with one receiver.
function rxBandChips(cfg) {
  if (!rxBandsOffered(cfg) || operatingBandIdx(cfg) < 0) return [];
  var cur = operatingBandIdx(cfg);
  var on = rxBandsListened(cfg);
  var offered = dockBands(cfg);
  return BANDS.filter(function (b) { return b.i !== cur && (offered.indexOf(b) >= 0 || on.indexOf(b) >= 0); }).map(function (b) {
    var modes = bandChannels(cfg, b.i).filter(function (c) { return c.on; }).map(function (c) { return c.mode; });
    return { band: b, on: on.indexOf(b) >= 0, modes: modes.join(' + '), rxOnly: bandRxOnly(cfg, b.i) };
  });
}
// A tap on band `n`'s chip: { lines, adds }. lines is the config to write, in order; adds the band turned on, or
// null when the tap turns one off. With every receiver in use a tap on another band switches to it. The other
// bands are every band listened to but the operating one, and one of them may be the radio's own (band_sel) while
// the CQ band is another: dropping or replacing that one moves the radio's band, the CQ band staying where it is.
function rxBandTap(cfg, n) {
  var on = rxBandsListened(cfg);
  var band = BANDS.filter(function (b) { return b.n === n; })[0];
  var was = on.indexOf(band) >= 0;
  var next = was ? on.filter(function (b) { return b !== band; })
    : (on.length >= HL2_RECEIVERS - 1 ? [] : on).concat([band]);
  next.sort(function (a, b) { return a.i - b.i; });
  var names = function (list) { return list.map(function (b) { return b.n; }).join(' '); };
  var radio = radioBandIdx(cfg);
  var cq = operatingBandIdx(cfg);
  var lines;
  if (cq === radio) {
    lines = 'rx_bands=' + names(next);
  } else if (next.some(function (b) { return b.i === radio; })) {
    // The radio's band stays: rx_bands is every other band kept, with the CQ band.
    lines = 'rx_bands=' + names(next.filter(function (b) { return b.i !== radio; }).concat([BANDS[cq]])
      .sort(function (a, b) { return a.i - b.i; }));
  } else if (next.length) {
    // The radio's band goes and another comes: the first of them takes the radio's place.
    lines = 'band_sel=' + next[0].i + '\nrx_bands=' + names(next.slice(1).concat([BANDS[cq]]).sort(function (a, b) { return a.i - b.i; }));
  } else {
    // The radio's band goes and none comes: the CQ band is the radio's band from here.
    lines = 'band_sel=' + cq + '\nrx_bands=';
  }
  return { lines: lines, adds: was ? null : band };
}
// What turning band `adds` on does to transmit, for the question asked first.
function rxBandAddText(cfg, adds) {
  var cur = BANDS[operatingBandIdx(cfg)];
  return 'The station replies to stations on ' + adds.name + ' too, and goes on calling CQ on ' + (cur ? cur.name : 'this band') + '.';
}
// The other band a decode was heard on, where the station listens to it beside the operating one and so replies
// there (hl2.md, Safety, 12): null when `khz` is the operating band's, or no band the station is listening to.
function rxBandHeard(cfg, khz) {
  var band = khzToBand(khz);
  if (!band || band.i === operatingBandIdx(cfg) || rxBandsListened(cfg).indexOf(band) < 0) return null;
  return band;
}
// The QSOs that turning band `n` (its metres) off ends: the queue entries on a dial in that band, as ids and as
// clauses (endsClauses()). Pure: webapp/tests/test_channels.js runs it.
function rxBandOffEnds(q, n) {
  var ids = Object.keys(q).filter(function (id) {
    var band = q[id].dial_hz ? khzToBand(q[id].dial_hz / 1000) : null;
    return !!band && band.n === n;
  });
  var calls = ids.filter(function (id) { return q[id].dxcall !== 'CQ'; }).map(function (id) { return q[id].dxcall; });
  return { ids: ids, ends: endsClauses(calls, false, calls.length < ids.length) };
}
// The radio bar's first line in parts while it names more than one channel, so FT4's frequency is not cut off on a
// phone (bench, 2026-11-21): each band the station works, the operating band first and then every other band
// listened to (maintainer, 2026-12-17: the bar shows all of them, not the CQ's band alone), each a band and its
// channels as lines of their own, stacked in a smaller font. Null for one channel on one band, or a line that is
// not the band's (a state of its own, such as a trip).
function radioBarSplit(main, bandName, cfg) {
  var chans = listenedChannels(cfg);
  if (main !== (bandName || '\u2014') + ' \u00b7 ' + listenedLabel(cfg)) return null;
  var line = function (c) { return c.mode + ' ' + khzToMhzLabel(c.khz); };
  var groups = [{ band: bandName, lines: chans.map(line) }].concat(rxBandsListened(cfg).map(function (b) {
    return { band: b.name, lines: bandChannels(cfg, b.i).filter(function (c) { return c.on; }).map(line) };
  }).filter(function (g) { return g.lines.length > 0; }));
  if (groups.length < 2 && chans.length < 2) return null;
  return { groups: groups };
}

// The drawer's VFO line (webapp.md, Band and frequency): the radio's own dial, as it reports it (else as the main
// board set it), and how far each channel listened to sits from it, since a channel need not be at the VFO (FT4
// beside FT8 is heard 6 kHz above it on 20 m). { vfo, notes } for the page to draw; null before the radio reports.
function vfoLine(cfg, rs) {
  var hz = rs ? (rs.hz || rs.want) : 0;
  if (!(hz > 0)) return null;
  // Only the channels on the radio's own band: on an HL2 the CQ band may be another receiver's.
  var notes = (operatingBandIdx(cfg) === radioBandIdx(cfg) ? listenedChannels(cfg) : [])
    .filter(function (c) { return Math.abs(c.dial_hz - hz) >= 50; })
    .map(function (c) {
      var d = (c.dial_hz - hz) / 1000;
      return c.mode + ' is heard ' + (Math.round(Math.abs(d) * 10) / 10) + ' kHz ' + (d > 0 ? 'above' : 'below') + ' it';
    });
  return { vfo: fmtHzMHz(hz), notes: notes };
}

// What the radio bar names at rest: the band, then each channel listened to with its frequency.
function listenedLabel(cfg) {
  var chans = listenedChannels(cfg);
  if (!chans.length) return '';
  return chans.map(function (c) { return c.mode + ' ' + khzToMhzLabel(c.khz); }).join(' \u00b7 ') +
         (chans.length === 1 ? ' MHz' : '');
}

// Stations store tenths of a kHz, so MHz needs at most 4 decimals -- trims
// exactly one trailing zero rather than a generic regex so a whole-kHz value
// still reads "14.074" (3 decimals), not "14.07".
function khzToMhzLabel(khz) {
  var s = (khz / 1000).toFixed(4);
  return s.slice(-1) === '0' ? s.slice(0, -1) : s;
}

// The drawer's band grid (webapp.md, Band and frequency): one button per active band, up to
// seven columns -- an 8th+ band wraps to a second row on its own (see the
// .bandgrid CSS comment). Rebuilds the buttons themselves; only called at
// boot/after an explicit action (setForm()), never the periodic poll -- same
// "don't yank a picker out from under a mid-pick tap" reasoning #opBandSel
// used to need, still real for a touch target under a finger (see
// syncDockBandGrid() for the periodic-poll half, which only re-classes the
// already-built buttons).
var builtRadioBands = '';  // the radio_bands the grids were last built for
function buildDockBandGrid(cfg) {
  builtRadioBands = String(cfg.radio_bands || '');
  var active = dockBands(cfg);
  var grid = document.getElementById('opBandGrid');
  grid.style.gridTemplateColumns = 'repeat(' + Math.min(active.length, 7) + ', 1fr)';
  var cur = String(operatingBandIdx(cfg) >= 0 ? operatingBandIdx(cfg) : '');
  grid.innerHTML = '';
  active.forEach(function (b) {
    var btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'bandbtn' + (String(b.i) === cur ? ' on' : '');
    btn.textContent = b.name;
    btn.disabled = !writesEnabled;
    btn.dataset.i = String(b.i);
    grid.appendChild(btn);
  });
}

// Periodic-poll half of the grid: re-classes the buttons already built by
// buildDockBandGrid() so a band changed elsewhere (MENU, another browser
// tab) shows up here without disturbing a tap in progress.
function syncDockBandGrid(cfg) {
  var cur = String(operatingBandIdx(cfg) >= 0 ? operatingBandIdx(cfg) : '');
  document.querySelectorAll('#opBandGrid .bandbtn').forEach(function (btn) {
    btn.classList.toggle('on', btn.dataset.i === cur);
  });
}

// The channel chips (webapp.md, Band and frequency): rebuilt from the config each time, a chip per channel the
// band has, pressed while it is listened to. A tap writes listen<band>; dropping a channel ends what runs on it,
// after a band change's confirmation, and the main board moves the dial when FT4 alone is chosen or left.
var listenNote = '';
// The band and radio the note was written for: another band's chips, or another radio's, start without it (bench,
// 2026-11-21: a tap's "hears one at a time" stayed on after switching to a radio where both fit).
var listenNoteFor = '';
function renderListenChips(cfg) {
  var idx = operatingBandIdx(cfg);
  if (idx + '/' + cfg.radio !== listenNoteFor) listenNote = '';
  var box = document.getElementById('opListenChips');
  box.innerHTML = '';
  bandChannels(cfg, idx).forEach(function (c) {
    var btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'lsnchip' + (c.on ? ' on' : '');
    btn.setAttribute('aria-pressed', c.on ? 'true' : 'false');
    btn.dataset.mode = c.mode;
    btn.disabled = !writesEnabled;
    var b = document.createElement('b');
    b.textContent = c.mode;
    var f = document.createElement('span');
    f.textContent = khzToMhzLabel(c.khz) + ' MHz';
    btn.appendChild(b);
    btn.appendChild(f);
    box.appendChild(btn);
  });
  var chans = listenedChannels(cfg);
  document.getElementById('opListenNote').textContent = listenNote ||
    (idx < 0 ? '' : chans.length > 1 ? 'Both fit in the radio\u2019s window on ' + BANDS[idx].name + '.' :
      bandBothFit(cfg, idx) ? 'Tap the other to listen to both.' : 'On ' + BANDS[idx].name + ' the radio hears one channel at a time.');
  syncFreqInput(cfg);
  renderRxBandChips(cfg);
}
// The other bands' chips (#opRxBands), under the channel chips: hidden on a radio with one receiver.
var rxBandNote = '';
function renderRxBandChips(cfg) {
  var chips = rxBandChips(cfg);
  document.getElementById('opRxBands').hidden = !chips.length;
  var box = document.getElementById('opRxBandChips');
  box.innerHTML = '';
  chips.forEach(function (c) {
    var btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'lsnchip' + (c.on ? ' on' : '');
    btn.setAttribute('aria-pressed', c.on ? 'true' : 'false');
    btn.dataset.n = c.band.n;
    btn.disabled = !writesEnabled;
    var b = document.createElement('b');
    b.textContent = c.band.name;
    var f = document.createElement('span');
    f.textContent = c.modes + (c.on ? (c.rxOnly ? ' \u00b7 RX' : ' \u00b7 RX/TX') : '');
    btn.appendChild(b);
    btn.appendChild(f);
    box.appendChild(btn);
  });
  // Each other band listened to has a row: its channels, FT8 and FT4, chosen as the operating band's chips choose
  // them, then RX/TX or RX, the one in force pressed (bench, 2026-12-17: 15m beside 20m was on FT4 alone, and the
  // drawer had no way to put it on FT8 without making it the CQ band).
  var states = document.getElementById('opRxBandStates');
  states.innerHTML = '';
  chips.filter(function (c) { return c.on; }).forEach(function (c) {
    var row = document.createElement('div');
    row.className = 'rxstate';
    row.dataset.n = c.band.n;
    var name = document.createElement('span');
    name.textContent = c.band.name;
    row.appendChild(name);
    bandChannels(cfg, c.band.i).forEach(function (ch) {
      var btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'rxstatebtn rxmodebtn' + (ch.on ? ' on' : '');
      btn.setAttribute('aria-pressed', ch.on ? 'true' : 'false');
      btn.dataset.mode = ch.mode;
      btn.title = khzToMhzLabel(ch.khz) + ' MHz';
      btn.disabled = !writesEnabled;
      btn.textContent = ch.mode;
      row.appendChild(btn);
    });
    var gap = document.createElement('i');
    row.appendChild(gap);
    [['RX/TX', false], ['RX', true]].forEach(function (s) {
      var btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'rxstatebtn rxtxbtn' + (c.rxOnly === s[1] ? ' on' : '');
      btn.setAttribute('aria-pressed', c.rxOnly === s[1] ? 'true' : 'false');
      btn.dataset.rxonly = s[1] ? '1' : '0';
      btn.disabled = !writesEnabled;
      btn.textContent = s[0];
      row.appendChild(btn);
    });
    states.appendChild(row);
  });
  document.getElementById('opBandGridLbl').hidden = !rxBandsOffered(cfg);
  document.getElementById('opRxBandNote').textContent = rxBandNote || rxBandNoteText(cfg);
}
// A tap on an other band's FT8 or FT4 button: that band's listen<N>, as a chip of the operating band's writes its
// own, asking first what a dropped channel ends there.
function otherBandChannelTap(band, mode) {
  var tap = listenChipTap(lastCfg, band.i, mode);
  rxBandNote = tap.note;
  if (tap.mask === listenMask(lastCfg, band.i)) { renderRxBandChips(lastCfg); return; }
  var change = listenChangeEnds(lastCfg, tap.mask, band.i);
  var go = change.ends.length ? askConfirm({ title: 'Change channels on ' + band.name + '?', text: [endsSentence(change.ends)], ok: 'Change channels' })
    : Promise.resolve(true);
  go.then(function (yes) {
    if (!yes) { rxBandNote = ''; return; }
    return Promise.all(change.ids.map(function (id) { return authPostQuiet('/api/queue/cancel', id); })).then(function () {
      var w = ConfigUi.putConfigLine('listen' + band.i + '=' + tap.mask, 'Changing channels…', true);
      renderRxBandChips(lastCfg);
      return w;
    });
  }).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); })
    .then(function () { renderRxBandChips(lastCfg); });
}
// The note under the other bands: where the station calls, where it replies, and where it only listens.
function rxBandNoteText(cfg) {
  var on = rxBandsListened(cfg);
  var cur = BANDS[operatingBandIdx(cfg)];
  if (!on.length) return 'The radio’s second receiver can listen to another band.';
  var names = function (list) { return list.map(function (b) { return b.name; }).join(' and '); };
  var tx = on.filter(function (b) { return !bandRxOnly(cfg, b.i); });
  var rx = on.filter(function (b) { return bandRxOnly(cfg, b.i); });
  return 'The station calls CQ on ' + (cur ? cur.name : 'its band') +
    (tx.length ? ', and replies there and on ' + names(tx) : '') + '.' +
    (rx.length ? ' It listens to ' + names(rx) + ' and never transmits there.' : '');
}
// The queue entries and transmission a change of band idx's channels ends (the operating band's when idx is not
// given): those on a channel it stops listening to, in that band.
function listenChangeEnds(cfg, mask, idx) {
  if (idx === undefined) idx = operatingBandIdx(cfg);
  var before = bandChannels(cfg, idx).filter(function (c) { return c.on; });
  var after = bandChannels(Object.assign({}, cfg, (function () { var o = {}; o['listen' + idx] = String(mask); return o; })()), idx)
    .filter(function (c) { return c.on; });
  var dropped = before.filter(function (c) {
    return !after.some(function (a) { return a.mode === c.mode && a.dial_hz === c.dial_hz; });
  });
  var onDropped = function (q) {
    var band = q.dial_hz ? khzToBand(q.dial_hz / 1000) : null;
    return (!band || band.i === idx) && dropped.some(function (c) { return (q.mode === 1 ? 'FT4' : 'FT8') === c.mode; });
  };
  var ids = Object.keys(queue).filter(function (id) { return onDropped(queue[id]); });
  var calls = ids.filter(function (id) { return queue[id].dxcall !== 'CQ'; }).map(function (id) { return queue[id].dxcall; });
  var cq = ids.some(function (id) { return queue[id].dxcall === 'CQ'; });
  return { ids: ids, ends: endsClauses(calls, dropped.length > 0 && !!(txHud && txHud.active && !txHud.aborted), cq) };
}

// The drawer's frequency rows, one per channel listened to: FT8's sets band<N>, FT4's ft4band<N>. Each field shows
// its channel's frequency, except while the operator is editing it: a poll never overwrites a value being typed.
var FREQ_ROWS = {
  FT8: { row: 'opFreqRow', input: 'opFreqInput', down: 'opFreqDown', up: 'opFreqUp', set: 'opFreqSet', key: 'band',
         dirty: false, applied: null },
  FT4: { row: 'opFt4FreqRow', input: 'opFt4FreqInput', down: 'opFt4FreqDown', up: 'opFt4FreqUp', set: 'opFt4FreqSet',
         key: 'ft4band', dirty: false, applied: null }
};
var FREQ_MODES = ['FT8', 'FT4'];
// The frequency of the operating band's channel in `mode`, in kHz, listened to or not; null with no band.
function channelKhz(cfg, mode) {
  var c = bandChannels(cfg, operatingBandIdx(cfg)).filter(function (ch) { return ch.mode === mode; })[0];
  return c ? c.khz : null;
}
function syncFreqInput(cfg) {
  var on = listenedChannels(cfg).map(function (c) { return c.mode; });
  FREQ_MODES.forEach(function (mode) {
    var r = FREQ_ROWS[mode];
    // A row while its channel is listened to; FT8's before the first config, as before.
    document.getElementById(r.row).hidden = on.length ? on.indexOf(mode) < 0 : mode !== 'FT8';
    var input = document.getElementById(r.input);
    if (r.dirty || document.activeElement === input) return;
    var khz = channelKhz(cfg, mode);
    input.value = khz != null ? khzToMhzLabel(khz) : '';
  });
}
function clearFreqDirty() {
  FREQ_MODES.forEach(function (mode) { FREQ_ROWS[mode].dirty = false; });
}

// Auth'd POST without radioPost()'s failure toast and loadConfig() --
// changeBand() below fires several of these together and wants one final
// config reload at the end, not one per call.
async function authPostQuiet(path, body) {
  if (!MicroFT8Pairing.getToken()) return false;
  var opts = { method: 'POST' };
  if (body !== undefined) opts.body = body;
  try {
    var r = await MicroFT8Pairing.authFetch(path, opts);
    return r.ok;
  } catch (e) {
    return false;
  }
}

// What moving the radio, or updating the station, would end: a running CQ, queued QSOs (their
// partners are listening on the old frequency) and a transmission on the air. Shared by a band
// change, a frequency change and the update, which all confirm first and then end these with
// endQueueAndTx() (webapp.md, Band and frequency).
function retuneEnds() {
  var ids = Object.keys(queue);
  var calls = ids.filter(function (id) { return queue[id].dxcall !== 'CQ'; })
    .map(function (id) { return queue[id].dxcall; });
  var cq = ids.some(function (id) { return queue[id].dxcall === 'CQ'; });
  return endsClauses(calls, !!(txHud && txHud.active && !txHud.aborted), cq);
}
// What a change ends, as clauses of one sentence ("This ends your CQ, ends your QSO with K9ABC
// and stops the transmission on the air."). Pure: webapp/tests/test_ask_confirm.js runs it.
function endsClauses(calls, txOn, cq) {
  var ends = [];
  if (cq) ends.push('ends your CQ');
  if (calls.length) {
    ends.push('ends ' + (calls.length === 1 ? 'your QSO' : 'your ' + calls.length + ' QSOs') +
              ' with ' + calls.join(', '));
  }
  if (txOn) ends.push('stops the transmission on the air');
  return ends;
}
function endsSentence(ends) {
  if (!ends.length) return '';
  var last = ends[ends.length - 1];
  return 'This ' + (ends.length > 1 ? ends.slice(0, -1).join(', ') + ' and ' + last : last) + '.';
}

// The in-page confirmation (#askSheet), for a retune that ends something and the update's review.
// Resolves true on OK, false on Cancel, Escape or a tap outside the card. One at a time: a second
// ask while one is open is declined, which covers the frequency field's change event firing as
// the dialog takes the focus.
var askOpen = null;
function askConfirm(o) {
  if (askOpen) return Promise.resolve(false);
  var sheet = document.getElementById('askSheet');
  var back = document.activeElement;
  document.getElementById('askTitle').textContent = o.title;
  var text = document.getElementById('askText');
  text.textContent = '';
  (o.text || []).forEach(function (t) {
    if (!t) return;
    var para = document.createElement('p');
    para.textContent = t;
    text.appendChild(para);
  });
  var ok = document.getElementById('askOk');
  ok.textContent = o.ok || 'OK';
  sheet.hidden = false;
  ok.focus();
  return new Promise(function (resolve) {
    askOpen = function (yes) {
      askOpen = null;
      sheet.hidden = true;
      // Back to what opened it, but not into a text field, which on a phone brings the keyboard back.
      if (back && back.focus && back.tagName !== 'INPUT' && document.contains(back)) back.focus({ preventScroll: true });
      resolve(yes);
    };
  });
}

// Resolves true when it is safe to go ahead: nothing to end, or the operator said yes.
function confirmRetune(verb) {
  var ends = retuneEnds();
  if (!ends.length) return Promise.resolve(true);
  return askConfirm({ title: verb + '?', text: [endsSentence(ends)], ok: verb });
}

// Ends everything retuneEnds() names: the transmission on the air, and every queue entry, the CQ
// included (maintainer, 2026-11-13: a band change ends a CQ too, so a retune and an update end the
// same things the same way). The TX-HUD's cancel and the queue row's × already exist; looping the
// client's own `queue` (kept live by the QUEUE_ENTRY stream) needs no wire or firmware change.
function endQueueAndTx() {
  var stops = [authPostQuiet('/api/tx/cancel')];
  Object.keys(queue).forEach(function (id) {
    stops.push(authPostQuiet('/api/queue/cancel', id));
  });
  return Promise.all(stops);
}

// Operator-requested: a band change means every queued contact was for the
// old band, and an in-flight TX on the old frequency should not continue
// once the operator has already moved on -- so a band change cancels both
// before writing, the last thing sent once the rest have landed. A "no"
// leaves everything as it was: the drawer's band grid never shows the new band
// until the write actually lands (see buildDockBandGrid()/syncDockBandGrid()),
// so there is nothing to revert here.
//
// A band tap always lands on that band's standard frequency, not the last
// one typed there (operator decision 2026-09-28): the band's key and band_sel
// go in one PUT, frequency first. That overwrites whatever the main board's BAND
// menu programmed for the band; keeping chosen frequencies is row y9js.
// Tapping the band already selected, at its standard, changes nothing. A tap
// that goes ahead closes the frequency editor (operator feedback 2026-09-28).
async function changeBand(idx) {
  var band = BANDS[parseInt(idx, 10)];
  if (!band) return false;
  var std = band.ft8;
  if (band.i === operatingBandIdx(lastCfg) && currentDockFreqKhz(lastCfg) === std &&
      bandFt4Khz(lastCfg, band.i) === band.ft4) return true;
  if (bandRxOnly(lastCfg, band.i) && band.i !== operatingBandIdx(lastCfg)) {
    failMsg(band.name + ' is receive only. Set it to RX/TX under Other bands to call CQ there.');
    return false;
  }
  // A band the station already listens to becomes the CQ band: one write, nothing retuned, no decode lost, and
  // what is queued stays where it is (maintainer, 2026-12-17). Its frequencies stay as they are.
  var lines = operatingBandLines(lastCfg, band.i);
  if (band.i !== operatingBandIdx(lastCfg) && lines === 'cq_band=' + band.i) {
    clearFreqDirty();
    ConfigUi.putConfigLine(lines, 'Changing CQ band…', true)
      .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
    return true;
  }
  if (!(await confirmRetune('Change band'))) return false;
  clearFreqDirty();
  // Both channels back to the band's standard dials, FT4's first so the band's channels never sit apart.
  endQueueAndTx().then(function () {
    return ConfigUi.putConfigLine('ft4band' + band.i + '=' + band.ft4 + '\nband' + band.i + '=' + std + '\n' + lines,
                         'Changing band…', true);
  }).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
  return true;
}

// ===================== Operate: the drawer's frequency row (webapp.md, The radio bar) =====================

// A same-band edit (a nudge, Standard, or a typed value in the band already
// operating) ends queued QSOs and stops a transmission on the air, after the
// same confirmation a band change asks (operator decision 2026-09-28). The
// stop comes first because a frequency the VFO cannot reach mid-TX is still
// saved: the main board refuses the write ("frequency saved, VFO not moved
// (TX active)") but nothing retunes the radio when the TX ends, so the bar
// would show a frequency the radio is not on. With nothing to end, no cancel
// is sent: a cancel also blocks a TX armed for this slot.
// Resolves false when the operator declined the confirmation, so a typed value
// stays in the open editor.
async function setOperatingBandFreq(khz, mode) {
  var idx = operatingBandIdx(lastCfg);
  if (idx < 0) return false;
  var stopping = retuneEnds().length > 0;
  if (!(await confirmRetune('Change frequency'))) return false;
  var key = FREQ_ROWS[mode || 'FT8'].key + idx;
  (stopping ? endQueueAndTx() : Promise.resolve()).then(function () {
    return ConfigUi.putConfigLine(key + '=' + khz, 'Setting frequency…', true);
  }).then(refreshFreqInput)
    .catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
  return true;
}

// The − and + buttons leave the drawer open, so the field shows what landed
// once the write does.
function refreshFreqInput() {
  clearFreqDirty();
  syncFreqInput(lastCfg);
}

// A value in another active band is a band change, so it always asks, even
// with nothing to end (operator decision 2026-09-28), then cancels like
// changeBand(). One PUT carries both lines, the band's frequency first so
// band_sel lands on it: the sidekick applies them in order, and a single
// round trip leaves no gap for a stale read between two writes. Resolves false
// when declined, so the typed value stays in the open editor.
async function switchToBandWithFreq(band, khz, mode) {
  var ends = retuneEnds();
  var yes = await askConfirm({
    title: 'Change band to ' + band.name + '?',
    text: [khzToMhzLabel(khz) + ' MHz is on ' + band.name + '.', endsSentence(ends)],
    ok: 'Change band',
  });
  if (!yes) return false;
  var key = FREQ_ROWS[mode || 'FT8'].key + band.i;
  endQueueAndTx().then(function () {
    return ConfigUi.putConfigLine(key + '=' + khz + '\n' + operatingBandLines(lastCfg, band.i), 'Changing band…', true);
  }).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
  return true;
}

// A typed value under 1000 is MHz, otherwise kHz, kept to 0.1 kHz (the
// station file already stores tenths).
// A refusal shows in a dialog, where the operator is looking, and the drawer
// stays open with the typed value to fix (operator feedback 2026-09-28).
function refuseDockFreq(why) {
  alert(why);
}
function applyDockFreqInput(mode) {
  mode = mode || 'FT8';
  var r = FREQ_ROWS[mode];
  var raw = document.getElementById(r.input).value;
  r.applied = raw;
  // A text field (Fields): only a plain number, so "14,074" is refused rather than read as 14.
  var v = /^\s*\d+(\.\d+)?\s*$/.test(raw || '') ? parseFloat(raw) : NaN;
  if (!raw || !isFinite(v) || v <= 0) {
    refuseDockFreq('Enter a frequency.');
    return;
  }
  var khz = Math.round((v < 1000 ? v * 1000 : v) * 10) / 10;
  var band = bandForKhz(khz);
  if (!band) {
    refuseDockFreq(khzToMhzLabel(khz) + ' MHz is outside every amateur band.');
    return;
  }
  var parsed = parseActiveBands(lastCfg.active_bands);
  if (parsed.any && !parsed.want[band.n]) {
    refuseDockFreq(khzToMhzLabel(khz) + ' MHz is on ' + band.name +
                   ', which is not an active band. Add it in Settings > Radio & bands.');
    return;
  }
  var curIdx = operatingBandIdx(lastCfg);
  ((band.i === curIdx) ? setOperatingBandFreq(khz, mode) : switchToBandWithFreq(band, khz, mode)).then(function (went) {
    if (!went) return;
    r.dirty = false;
    document.getElementById(r.input).blur();
    setDrawerOpen(false);
  });
}

// The phone keyboard's ✓ / Done acts like Set (operator request 2026-09-28).
// On iOS it sends no key event: it only closes the keyboard, so the input
// commits its edit (change) with no tap before it. Any tap -- Set, ✕, ±1, a
// decode -- reaches the page first, so a change right after a tap is left to
// that tap's own handler. A row's `applied` stops a second apply when the
// confirmation or refusal dialog that Set or Enter opened takes the focus.
var lastTapMs = 0;
function nudgeDockFreq(deltaKhz, mode) {
  var khz = channelKhz(lastCfg, mode || 'FT8');
  if (khz == null) return;
  setOperatingBandFreq(Math.round((khz + deltaKhz) * 10) / 10, mode);
}

function bandFreq(cfg, idx) {
  var k = 'band' + idx;
  return (cfg[k] !== undefined && cfg[k] !== null && cfg[k] !== '') ? String(cfg[k]) : '';
}

// parseActiveBands() lives in bands.js (shared with swr.html).

// One button per band, in the drawer's grid: a checkbox for active_bands membership only. Band and
// frequency (band_sel, band<N>) left Settings for the radio
// drawer's band grid and frequency row (webapp.md, Band and frequency). Once the main board has read
// the radio, only its bands are offered (radioBandSet()); a band saved in active_bands that the
// radio lacks is still shown, ticked and marked, so it is not dropped without the operator.
function buildBandRows(cfg) {
  var parsed = parseActiveBands(cfg.active_bands);
  var radio = radioBandSet(cfg);
  var container = document.getElementById('bandList');
  container.innerHTML = '';
  var missing = [];
  BANDS.forEach(function (b) {
    var checked = parsed.any ? !!parsed.want[b.n] : true;
    var onRadio = !radio || !!radio[b.n];
    if (!onRadio && !(parsed.any && parsed.want[b.n])) return;
    if (!onRadio) missing.push(b.name);
    var chip = document.createElement('label');
    chip.className = 'bandchip' + (onRadio ? '' : ' offradio');
    chip.innerHTML =
      '<input type=checkbox class=bandactive data-n="' + b.n + '"' +
        (checked ? ' checked' : '') + '><span>' + esc(b.name) + '</span>';
    container.appendChild(chip);
  });
  var note = document.getElementById('bandRadioNote');
  note.hidden = !radio;
  note.textContent = !radio ? '' :
    'The bands the radio has' + (cfg.radio_model ? ' (' + cfg.radio_model + ')' : '') + '.' +
    (missing.length ? ' ' + missing.join(', ') + (missing.length > 1 ? ' are' : ' is') +
      ' saved but not on this radio, so not offered on Operate; untick to drop.' : '');
}

// The bands Operate's grid offers: the active ones the radio has, else every band the radio has.
function dockBands(cfg) {
  var parsed = parseActiveBands(cfg.active_bands);
  var radio = radioBandSet(cfg);
  var onRadio = BANDS.filter(function (b) { return !radio || radio[b.n]; });
  var active = onRadio.filter(function (b) { return !parsed.any || parsed.want[b.n]; });
  return active.length ? active : (onRadio.length ? onRadio : BANDS.slice());
}

// Finds which amateur band a typed frequency falls in, by the Region 2 edge
// table (BAND_EDGES_KHZ) -- null when it lands outside every band.
function bandForKhz(khz) {
  for (var i = 0; i < BANDS.length; i++) {
    var edges = BAND_EDGES_KHZ[BANDS[i].n];
    if (edges && khz >= edges[0] && khz <= edges[1]) return BANDS[i];
  }
  return null;
}

// The operating band's FT4 dial in kHz, where an FT4 channel beside FT8 listens: BANDS[i]'s.
// Null when band_sel is unknown.
function currentFt4DialKhz(cfg) {
  var idx = operatingBandIdx(cfg);
  var band = BANDS[idx];
  return band ? band.ft4 : null;
}

// The operating band's current frequency in kHz: an explicit bandN= override when CONFIG carries
// one, else BANDS[i]'s FT8 default. Null when band_sel itself is unknown (no config yet).
function currentDockFreqKhz(cfg) {
  var idx = operatingBandIdx(cfg);
  var band = BANDS[idx];
  if (!band) return null;
  return parseFloat(bandFreq(cfg, idx) || band.ft8);
}

// What ran as app.html's script loaded, run from there at the same place.
function opBandInit() {
  document.getElementById('opListenChips').onclick = function (ev) {
    var btn = ev.target.closest('.lsnchip');
    if (!btn || btn.disabled) return;
    var idx = operatingBandIdx(lastCfg);
    if (idx < 0) return;
    var tap = listenChipTap(lastCfg, idx, btn.dataset.mode);
    listenNote = tap.note;
    listenNoteFor = idx + '/' + lastCfg.radio;
    if (tap.mask === listenMask(lastCfg, idx) && bandChannels(lastCfg, idx).length) { renderListenChips(lastCfg); return; }
    var change = listenChangeEnds(lastCfg, tap.mask);
    var go = change.ends.length ? askConfirm({ title: 'Change channels?', text: [endsSentence(change.ends)], ok: 'Change channels' })
      : Promise.resolve(true);
    go.then(function (yes) {
      if (!yes) { listenNote = ''; renderListenChips(lastCfg); return; }
      // A cancel also blocks a TX armed for this slot, so it is sent only for a transmission on the air.
      var txOn = !!(txHud && txHud.active && !txHud.aborted);
      var stops = change.ids.map(function (id) { return authPostQuiet('/api/queue/cancel', id); });
      if (txOn && change.ends.length) stops.push(authPostQuiet('/api/tx/cancel'));
      return Promise.all(stops).then(function () {
        var w = ConfigUi.putConfigLine('listen' + idx + '=' + tap.mask, 'Changing channels…', true);
        renderListenChips(lastCfg);  // the write is laid over the config now (beginConfigWrite())
        return w;
      });
    }).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); })
      .then(function () { renderListenChips(lastCfg); });
  };

  // Another band on or off. Turning one on restarts the radio's stream, so it always asks, saying where the
  // station then replies and calls, and ends what a band change ends; turning one off asks only when it ends a
  // QSO on that band, and ends it.
  document.getElementById('opRxBandChips').onclick = function (ev) {
    var btn = ev.target.closest('.lsnchip');
    if (!btn || btn.disabled) return;
    var n = parseInt(btn.dataset.n, 10);
    var tap = rxBandTap(lastCfg, n);
    rxBandNote = '';
    var off = tap.adds ? null : rxBandOffEnds(queue, n);
    var go = tap.adds ? askConfirm({
      title: 'Listen to ' + tap.adds.name + ' too?',
      text: [rxBandAddText(lastCfg, tap.adds), endsSentence(retuneEnds())],
      ok: 'Listen to ' + tap.adds.name,
    }) : !off.ids.length ? Promise.resolve(true) : askConfirm({
      title: 'Stop listening to ' + n + 'm?', text: [endsSentence(off.ends)], ok: 'Stop listening',
    });
    go.then(function (yes) {
      if (!yes) return;
      var ended = tap.adds ? (retuneEnds().length ? endQueueAndTx() : Promise.resolve())
        : Promise.all(off.ids.map(function (id) { return authPostQuiet('/api/queue/cancel', id); }));
      return ended.then(function () {
        var w = ConfigUi.putConfigLine(tap.lines, 'Changing bands…', true);
        renderRxBandChips(lastCfg);  // the write is laid over the config now (beginConfigWrite())
        return w;
      });
    }).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); })
      .then(function () { renderRxBandChips(lastCfg); });
  };

  // An other band RX/TX or RX. Making it receive only ends what is queued there, so that asks first.
  document.getElementById('opRxBandStates').onclick = function (ev) {
    var btn = ev.target.closest('.rxstatebtn');
    if (!btn || btn.disabled) return;
    var n = parseInt(btn.closest('.rxstate').dataset.n, 10);
    var band = BANDS.filter(function (b) { return b.n === n; })[0];
    if (!band) return;
    if (btn.dataset.mode) { otherBandChannelTap(band, btn.dataset.mode); return; }
    var rxOnly = btn.dataset.rxonly === '1';
    if (bandRxOnly(lastCfg, band.i) === rxOnly) return;
    var off = rxOnly ? rxBandOffEnds(queue, n) : { ids: [], ends: [] };
    var go = !off.ids.length ? Promise.resolve(true) : askConfirm({
      title: 'Make ' + band.name + ' receive only?', text: [endsSentence(off.ends)], ok: 'Receive only',
    });
    go.then(function (yes) {
      if (!yes) return;
      return Promise.all(off.ids.map(function (id) { return authPostQuiet('/api/queue/cancel', id); })).then(function () {
        var w = ConfigUi.putConfigLine('rx_only_bands=' + rxOnlyValue(lastCfg, n, rxOnly), 'Changing bands…', true);
        renderRxBandChips(lastCfg);
        return w;
      });
    }).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); })
      .then(function () { renderRxBandChips(lastCfg); });
  };

  // A band is two taps: open the drawer, tap the band. The drawer closes once
  // the change goes ahead; a declined confirmation leaves it open.
  document.getElementById('opBandGrid').onclick = function (ev) {
    var btn = ev.target.closest('.bandbtn');
    if (!btn || btn.disabled) return;
    changeBand(btn.dataset.i).then(function (went) { if (went) setDrawerOpen(false); });
  };

  FREQ_MODES.forEach(function (mode) {
    document.getElementById(FREQ_ROWS[mode].input).addEventListener('input', function () { FREQ_ROWS[mode].dirty = true; });
  });
}

// What ran as app.html's script loaded, run from there at the same place.
function opBandInitDrawer() {
  document.getElementById('askOk').onclick = function () { if (askOpen) askOpen(true); };

  document.getElementById('askNo').onclick = function () { if (askOpen) askOpen(false); };

  document.getElementById('askSheet').addEventListener('click', function (ev) {
    if (ev.target === this && askOpen) askOpen(false);
  });

  document.addEventListener('keydown', function (ev) {
    if (ev.key === 'Escape' && askOpen) { ev.preventDefault(); askOpen(false); }
  });

  // The drawer's status line ends in Station ›, Settings' Station page (webapp.md,
  // Settings › Station).
  document.getElementById('opStationBtn').onclick = SettingsUi.openStationPage;

  FREQ_MODES.forEach(function (mode) {
    var r = FREQ_ROWS[mode];
    document.getElementById(r.set).onclick = function () { applyDockFreqInput(mode); };
    document.getElementById(r.input).onkeydown = function (ev) {
      if (ev.key === 'Enter') {
        ev.preventDefault();
        applyDockFreqInput(mode);
      } else if (ev.key === 'Escape') {
        refreshFreqInput();
        this.blur();
      }
    };
  });

  ['pointerdown', 'touchstart'].forEach(function (type) {
    document.addEventListener(type, function () { lastTapMs = Date.now(); }, { capture: true, passive: true });
  });

  FREQ_MODES.forEach(function (mode) {
    var r = FREQ_ROWS[mode];
    var input = document.getElementById(r.input);
    input.addEventListener('focus', function () { r.applied = null; });
    input.onchange = function () {
      if (!drawerOpen || !r.dirty) return;
      if (Date.now() - lastTapMs < 600) return;
      if (this.value === r.applied) return;
      applyDockFreqInput(mode);
    };
    document.getElementById(r.down).onclick = function () { nudgeDockFreq(-1, mode); };
    document.getElementById(r.up).onclick = function () { nudgeDockFreq(1, mode); };
  });
}
