// Operate's band and channels (docs/architecture/webapp.md, Band and frequency): the channels listened to, and the
// radio drawer that changes them, one for every radio: the band chips, Listening to's chips with a + per band (and a
// TX chip per band once more than one band is listened to), and with one band a frequency row per mode. Every change is the one list
// written whole, with the confirmation it asks first (askConfirm(), the page's one confirmation dialog, which Software
// update's review uses too); and Tune and the radio bar's first line.
//
// One of Operate's files (docs/architecture/webapp.md, Build: The script by area): plain globals, as helpers.js's
// are, since Operate's parts call each other throughout. Loading it only defines. Its load-time statements ran
// at two places, with the Settings form's between them: opBandInit() is the drawer's controls', and
// opBandInitDrawer() the dialog's and the frequency rows'; app.html calls each where it ran.

// ===================== The channels listened to (webapp.md, Band and frequency; decode.md, Channels) =====================
// Station's `channels` is the one list of them: `FT8@14074 FT4@14080 FT8@28074`, each a mode and a dial in kHz with at
// most one decimal, written whole in one write. The first channel's band is the radio's own (where a QMX's dial is,
// an HL2's first receiver). The station accepts a list whole or refuses it whole with the reason, and answers each
// read with it normalized: the radio's band's channels first, FT8 then FT4, then the other bands in band order. What
// a band can take beside the list is the station's to say (band_room); the page works out no receiver, window or
// radio of its own. Pure down to the drawer: webapp/tests/test_channels.js runs it.
var CHANNEL_RE = /^(FT8|FT4)@(\d+(?:\.\d)?)$/;
// A dial in kHz as the list writes it: at most one decimal, none for a whole kHz ("14074", "7047.5").
function khzText(khz) {
  var t = (Math.round(khz * 10) / 10).toFixed(1);
  return t.slice(-2) === '.0' ? t.slice(0, -2) : t;
}
// A channel: { mode, khz, dial_hz, band }, band the BANDS entry its dial is in (null outside every band).
function makeChannel(mode, khz) {
  khz = Math.round(khz * 10) / 10;
  return { mode: mode, khz: khz, dial_hz: Math.round(khz * 1000), band: khzToBand(khz) };
}
// `channels` as a list, in its order. A token that is not a channel is skipped.
function parseChannels(text) {
  var out = [];
  String(text || '').split(/\s+/).forEach(function (t) {
    var m = CHANNEL_RE.exec(t);
    if (m) out.push(makeChannel(m[1], parseFloat(m[2])));
  });
  return out;
}
function channelToken(c) { return c.mode + '@' + khzText(c.khz); }
function serializeChannels(list) { return list.map(channelToken).join(' '); }
function channelKey(c) { return c.mode + '@' + c.dial_hz; }
function sameChannel(a, b) { return !!a && !!b && a.mode === b.mode && a.dial_hz === b.dial_hz; }
// Every channel the station listens to, the radio's band's first.
function listenedChannels(cfg) { return parseChannels(cfg && cfg.channels); }
// The band the radio is on: the first channel's; -1 before the config is read.
function radioBandIdx(cfg) {
  var c = listenedChannels(cfg)[0];
  return c && c.band ? c.band.i : -1;
}
// Within a band, FT8 before FT4, then by dial.
function channelOrder(a, b) {
  return a.mode !== b.mode ? (a.mode === 'FT8' ? -1 : 1) : a.dial_hz - b.dial_hz;
}
// The list as the station keeps it: the first channel's band first, then the other bands in band order, each band's
// channels FT8 then FT4. A channel outside every band keeps its place at the end.
function normalizeChannels(list) {
  if (!list.length) return [];
  var first = list[0].band;
  var bandOf = function (c) { return c.band ? (c.band === first ? -1 : c.band.i) : 99; };
  return list.slice().sort(function (a, b) { return bandOf(a) - bandOf(b) || channelOrder(a, b); });
}
// The bands listened to, in band order, each with its channels and whether it is receive only: the drawer's
// groups, the radio bar's bands and Call CQ's.
function channelGroups(cfg) {
  var list = listenedChannels(cfg);
  return BANDS.filter(function (b) { return list.some(function (c) { return c.band === b; }); }).map(function (b) {
    return { band: b, rxOnly: bandRxOnly(cfg, b.i),
             channels: list.filter(function (c) { return c.band === b; }).sort(channelOrder) };
  });
}
function bandListened(cfg, idx) {
  return listenedChannels(cfg).some(function (c) { return c.band && c.band.i === idx; });
}
// A band's two standard channels, BANDS' FT8 and FT4 dials.
function standardChannels(band) {
  return [makeChannel('FT8', band.ft8), makeChannel('FT4', band.ft4)];
}

// A count by band as the station reports one, `80:2 40:2 20:0`, by metres. A band it does not name is undefined.
function bandCounts(text) {
  var out = {};
  String(text || '').split(/\s+/).forEach(function (t) {
    var m = /^(\d+):([0-2])$/.exec(t);
    if (m) out[m[1]] = parseInt(m[2], 10);
  });
  return out;
}
// The station's band_room: how many of a band's two standard channels not already listened to it would take now
// beside the list, 2 both, 1 one of them, 0 neither. A band it does not name: the page asks nothing and lets the
// station answer the write.
function bandRoom(cfg) { return bandCounts(cfg && cfg.band_room); }
// The station's band_alone: how many of a band's two standard channels it would take as the whole list, that band
// the only one listened to (station_band_alone(), the placing a write is held to): what a band change carries across.
function bandAlone(cfg) { return bandCounts(cfg && cfg.band_alone); }

// ---- A change to the list: each pure, each the whole list to write ----
function channelsAdd(list, ch) {
  return list.length ? normalizeChannels(list.concat([ch])) : [ch];
}
function channelsRemove(list, ch) {
  return normalizeChannels(list.filter(function (c) { return !sameChannel(c, ch); }));
}
// `ch` moved to `khz`, in its place: the radio's band stays first.
function channelsRetune(list, ch, khz) {
  return normalizeChannels(list.map(function (c) { return sameChannel(c, ch) ? makeChannel(c.mode, khz) : c; }));
}
// `old` replaced by `ch`, in its place.
function channelsReplace(list, old, ch) {
  return normalizeChannels(list.map(function (c) { return sameChannel(c, old) ? ch : c; }));
}

// ---- What a change ends: what is on a channel it removes, and nothing else ----
function channelsDropped(before, after) {
  return before.filter(function (c) { return !after.some(function (a) { return sameChannel(a, c); }); });
}
// A queue entry's channel, as QsoContext names it: its dial and its mode (0 FT8, 1 FT4).
function entryChannel(q) {
  return q && q.dial_hz ? { mode: q.mode === 1 ? 'FT4' : 'FT8', dial_hz: q.dial_hz } : null;
}
// The queue entries and transmission that going from `before` to `after` ends: those on a channel it drops, as ids
// and as clauses (endsClauses()). onAir is the channel on the air ({ mode, dial_hz }), or null. Pure.
function channelChangeEnds(q, before, after, onAir) {
  var dropped = channelsDropped(before, after);
  var on = function (c) { return !!c && dropped.some(function (d) { return sameChannel(d, c); }); };
  var ids = Object.keys(q).filter(function (id) { return on(entryChannel(q[id])); });
  var calls = ids.filter(function (id) { return q[id].dxcall !== 'CQ'; }).map(function (id) { return q[id].dxcall; });
  var cq = ids.some(function (id) { return q[id].dxcall === 'CQ'; });
  var tx = on(onAir);
  return { ids: ids, tx: tx, ends: endsClauses(calls, tx, cq) };
}
// The QSOs that making band `n` (its metres) receive only ends: the queue entries on a dial in that band, as ids
// and as clauses (endsClauses()). Pure.
function rxBandOffEnds(q, n) {
  var ids = Object.keys(q).filter(function (id) {
    var band = q[id].dial_hz ? khzToBand(q[id].dial_hz / 1000) : null;
    return !!band && band.n === n;
  });
  var calls = ids.filter(function (id) { return q[id].dxcall !== 'CQ'; }).map(function (id) { return q[id].dxcall; });
  return { ids: ids, ends: endsClauses(calls, false, calls.length < ids.length) };
}

// ---- Receive only, a band's (webapp.md, Band and frequency; autoseq.md, A receive-only band) ----
// A band list of Station's ("80 30", rx_only_bands) as a set by metres.
function bandListSet(text) {
  var want = {};
  String(text || '').split(/[ ,]+/).forEach(function (t) { if (t) want[t.replace(/m$/i, '')] = true; });
  return want;
}
// Whether the station never keys on band idx (Station's rx_only_bands).
function bandRxOnly(cfg, idx) {
  return !!BANDS[idx] && !!bandListSet(cfg && cfg.rx_only_bands)[String(BANDS[idx].n)];
}
// The rx_only_bands to write for band `n` (its metres) set receive only or not.
function rxOnlyValue(cfg, n, on) {
  var want = bandListSet(cfg.rx_only_bands);
  return BANDS.filter(function (b) { return b.n === n ? on : want[String(b.n)]; }).map(function (b) { return b.n; }).join(' ');
}

// ---- Call CQ's drop-down (webapp.md, The CQ row) ----
// The channels the station may call CQ on: every channel on a band that is not receive only, in band order.
function transmitChannels(cfg) {
  var out = [];
  channelGroups(cfg).forEach(function (g) { if (!g.rxOnly) out = out.concat(g.channels); });
  return out;
}
// "40m is receive only.", "80m and 40m are receive only.": the bands Call CQ leaves out; '' for none.
function rxOnlyBandsLine(cfg) {
  var names = channelGroups(cfg).filter(function (g) { return g.rxOnly; }).map(function (g) { return g.band.name; });
  if (!names.length) return '';
  return (names.length > 1 ? names.slice(0, -1).join(', ') + ' and ' + names[names.length - 1] + ' are' : names[0] + ' is') +
    ' receive only.';
}

// ---- The radio bar's first line (webapp.md, The radio bar) ----
// The radio's band's channels, with their frequencies: "FT8 14.074 MHz" with one, "FT8 14.074 · FT4 14.080" with more.
function listenedLabel(cfg) {
  var idx = radioBandIdx(cfg);
  var chans = channelGroups(cfg).filter(function (g) { return g.band.i === idx; }).map(function (g) { return g.channels; })[0] || [];
  if (!chans.length) return '';
  return chans.map(function (c) { return c.mode + ' ' + khzToMhzLabel(c.khz); }).join(' · ') +
         (chans.length === 1 ? ' MHz' : '');
}
// Whether `c` shares its band and mode with another channel listened to, so a label that names it must give its
// frequency to tell the two apart. Pure.
function channelAmbiguous(cfg, c) {
  var band = c.band || khzToBand(c.dial_hz / 1000);
  return listenedChannels(cfg).filter(function (x) { return x.band === band && x.mode === c.mode; }).length > 1;
}
// A channel as the bar names it on the air: "10m · FT8 28.074 MHz".
function channelBarLabel(c) {
  var band = khzToBand(c.dial_hz / 1000);
  return (band ? band.name : '—') + ' · ' + c.mode + ' ' + khzToMhzLabel(c.dial_hz / 1000) + ' MHz';
}
// The bar's first line in parts, null for a line drawn as it is (one channel, or a state of its own such as a trip).
// One band with more than one channel: { groups: [{ band, lines }] }, the band at its size and its channels stacked
// beside it in a smaller font, so FT4's frequency is not cut off on a phone (bench, 2026-11-21). More than one band:
// { cols: [{ band, modes, rx }] }, each band's name over its modes in small type ("20m" over "FT8 FT4"), a receive-only
// band dimmed and marked "· rx", no frequencies, which were cut off at 320 px (2026-12-17 wireframes).
function radioBarSplit(main, bandName, cfg) {
  if (main !== (bandName || '—') + ' · ' + listenedLabel(cfg)) return null;
  var groups = channelGroups(cfg);
  if (groups.length > 1) {
    return { cols: groups.map(function (g) {
      // Each mode once, "×2" where the band has two of it: frequencies do not fit here at 320 px.
      var modes = [];
      g.channels.forEach(function (c) { if (modes.indexOf(c.mode) < 0) modes.push(c.mode); });
      var words = modes.map(function (m) {
        var n = g.channels.filter(function (c) { return c.mode === m; }).length;
        return m + (n > 1 ? '\u00d7' + n : '');
      });
      return { band: g.band.name, modes: words.join(' ') + (g.rxOnly ? ' · rx' : ''), rx: g.rxOnly };
    }) };
  }
  var chans = groups.length ? groups[0].channels : [];
  if (chans.length < 2) return null;
  return { groups: [{ band: bandName, lines: chans.map(function (c) { return c.mode + ' ' + khzToMhzLabel(c.khz); }) }] };
}
// The channel Tune is on, as the station reports it (tune_channel, `FT8@14074`, empty while Tune is off); else null.
// Pure.
function tuneChannelOn(cfg) {
  var c = parseChannels(cfg && cfg.tune_channel)[0];
  return c ? { mode: c.mode, dial_hz: c.dial_hz } : null;
}
// The channel on the air, as the station names it: the TX HUD's (its mode and dial, a transmission's or Tune's), else
// Tune's from the config, which a page that has not yet had a TX HUD event knows first. null when nothing is on the
// air, or the station named no channel. Pure.
function txChannelOf(hud, cfg) {
  if (hud && hud.active && !hud.aborted && !hud.nk && hud.dial_hz) return entryChannel(hud);
  return tuneChannelOn(cfg);
}

// The drawer's VFO line (webapp.md, Band and frequency): the radio's own dial, as it reports it (else as the main
// board set it), and how far each channel on the radio's band sits from it, since a channel need not be at the VFO
// (FT4 beside FT8 is heard 6 kHz above it on 20 m). `placed`: the dial is where the main board set it to hear every
// channel, and that is no channel's own (radio.md, The QMX's receive output), so the frequency on the radio is not one
// worked. { vfo, notes, placed } for the page to draw; null before the radio reports.
function vfoLine(cfg, rs) {
  var hz = rs ? (rs.hz || rs.want) : 0;
  if (!(hz > 0)) return null;
  var idx = radioBandIdx(cfg);
  var here = listenedChannels(cfg).filter(function (c) { return c.band && c.band.i === idx; });
  var off = here.filter(function (c) { return Math.abs(c.dial_hz - hz) >= 50; });
  var notes = off
    .map(function (c) {
      var d = (c.dial_hz - hz) / 1000;
      return c.mode + (channelAmbiguous(cfg, c) ? ' ' + khzToMhzLabel(c.khz) : '') + ' is heard ' +
        (Math.round(Math.abs(d) * 10) / 10) + ' kHz ' + (d > 0 ? 'above' : 'below') + ' it';
    });
  return { vfo: fmtHzMHz(hz), notes: notes, placed: here.length > 0 && off.length === here.length && hz === rs.want };
}

// Stations store tenths of a kHz, so MHz needs at most 4 decimals -- trims
// exactly one trailing zero rather than a generic regex so a whole-kHz value
// still reads "14.074" (3 decimals), not "14.07".
function khzToMhzLabel(khz) {
  var s = (khz / 1000).toFixed(4);
  return s.slice(-1) === '0' ? s.slice(0, -1) : s;
}

// The radio's band's first channel's dial in kHz, the radio's own; null before the config is read.
function currentDockFreqKhz(cfg) {
  var c = listenedChannels(cfg)[0];
  return c ? c.khz : null;
}

// ===================== The drawer: one for every radio (webapp.md, Band and frequency) =====================
// The band chips, Listening to and, with one band listened to, the frequency rows (maintainer, 2026-12-17). A band
// chip's tap is a band change only while one band is listened to and the station has no room for the tapped one
// beside it; otherwise it adds or turns off a band. So a QMX, which listens to one band, is the one-band case and sees
// the drawer it always had. What a tap does follows from the list and the station's band_room, never from the radio.

// ---- Words the drawer says ----
var LAST_CHANNEL_TEXT = 'The station listens to at least one channel.';
var NO_ROOM_TEXT = 'The station has no room for another band: turn a band off to add one.';
// A receive-only band's note, under its chips.
function rxOnlyNote(band) {
  return 'Listened to and never keyed: a tap on a ' + band.name + ' decode is refused.';
}

// A typed frequency (webapp.md, Band and frequency): under 1000 is MHz, otherwise kHz, kept to 0.1 kHz (the list
// stores tenths). { khz, band }, or { why } for the dialog: not a plain number (a text field, Fields: "14,074" is
// refused rather than read as 14), outside every Region 2 amateur band, or on a band not in active_bands. Which band
// it may be on is the caller's: a frequency row changes band to it, a band's + keeps its own. Pure.
function typedFreq(raw, cfg) {
  var v = /^\s*\d+(\.\d+)?\s*$/.test(raw || '') ? parseFloat(raw) : NaN;
  if (!raw || !isFinite(v) || v <= 0) return { why: 'Enter a frequency.' };
  var khz = Math.round((v < 1000 ? v * 1000 : v) * 10) / 10;
  var band = bandForKhz(khz);
  if (!band) return { why: khzToMhzLabel(khz) + ' MHz is outside every amateur band.' };
  var parsed = parseActiveBands(cfg && cfg.active_bands);
  if (parsed.any && !parsed.want[band.n]) {
    return { why: khzToMhzLabel(khz) + ' MHz is on ' + band.name + ', which is not an active band. Add it in Settings > Radio & bands.' };
  }
  return { khz: khz, band: band };
}

// ---- The band chips ----
// A chip per band offered (dockBands()), lit while it is listened to, and what a tap on it does (act):
//   'standard' the only band lit: back to its standard dials, its modes kept (operator decision 2026-09-28);
//   'off'      one of several lit: the band and its channels go;
//   'add'      the station has room for it (band_room > 0): its standard FT8 channel added;
//   'change'   one band lit and no room: a band change, the modes on now carried across where the station can take
//              both there (bandChangeList());
//   'none'     several lit and no room: dimmed, and `why` says why in the station's terms.
// A band band_room does not name changes band with one band lit, as before band_room, and is added with several, the
// station answering the write. Pure: { chips: [{ band, lit, act }], why }.
function bandChipsModel(cfg) {
  var groups = channelGroups(cfg);
  var several = groups.length > 1;
  var room = bandRoom(cfg);
  var chips = dockBands(cfg).map(function (b) {
    var lit = groups.some(function (g) { return g.band === b; });
    var r = room[String(b.n)];
    var act = lit ? (several ? 'off' : 'standard') : r > 0 ? 'add' : !several ? 'change' : r === 0 ? 'none' : 'add';
    return { band: b, lit: lit, act: act };
  });
  return { chips: chips, why: chips.some(function (c) { return c.act === 'none'; }) ? NO_ROOM_TEXT : '' };
}
// `band`'s channels back on their standard dials, the rest of the list as it is; null where they already are.
function bandStandardList(cfg, band) {
  var list = listenedChannels(cfg);
  if (!list.some(function (c) { return c.band === band; })) return [makeChannel('FT8', band.ft8)];
  var after = normalizeChannels(list.map(function (c) {
    return c.band === band ? makeChannel(c.mode, c.mode === 'FT8' ? band.ft8 : band.ft4) : c;
  }));
  return serializeChannels(after) === serializeChannels(list) ? null : after;
}
// A band change from the one band listened to, in one write: `band` with the modes on now, each on its standard dial,
// where the station says it would take both there as the only band (band_alone 2); else that band's one channel, the
// mode on now when there is one mode, FT8 when there were both. So a QMX on 20 m with FT8 and FT4 goes to 15 m with FT8
// alone, its window there holding one, and the page knows no window: the station's band_alone says it. Pure.
function bandChangeList(cfg, band) {
  var modes = [];
  listenedChannels(cfg).forEach(function (c) { if (modes.indexOf(c.mode) < 0) modes.push(c.mode); });
  if (!modes.length) modes = ['FT8'];
  if (modes.length > 1 && bandAlone(cfg)[String(band.n)] !== 2) modes = ['FT8'];
  return normalizeChannels(modes.map(function (m) { return makeChannel(m, m === 'FT8' ? band.ft8 : band.ft4); }));
}
// What a tap on `band`'s chip writes: { act, after }, after null for nothing to write. Pure.
function bandTapPlan(cfg, band) {
  var chip = bandChipsModel(cfg).chips.filter(function (c) { return c.band === band; })[0];
  var act = chip ? chip.act : 'change';
  var list = listenedChannels(cfg);
  if (act === 'standard') return { act: act, after: bandStandardList(cfg, band) };
  if (act === 'off') return { act: act, after: normalizeChannels(list.filter(function (c) { return c.band !== band; })) };
  if (act === 'add') return { act: act, after: channelsAdd(list, makeChannel('FT8', band.ft8)) };
  if (act === 'change') return { act: act, after: bandChangeList(cfg, band) };
  return { act: act, after: null };
}

// ---- Listening to: the channel chips ----
// A band's chips: its standard FT8 and FT4 chips, lit while listened to, and a lit chip for every other channel on
// it, each reading its mode and frequency: FT8's first, each mode's standard chip before its others, by dial. Any
// number of channels of a mode; which of them the station takes is its own to say when one is added. Pure:
// [{ mode, khz, on }].
function bandChips(band, on) {
  var chips = [];
  ['FT8', 'FT4'].forEach(function (mode) {
    var std = makeChannel(mode, mode === 'FT8' ? band.ft8 : band.ft4);
    var mine = on.filter(function (c) { return c.mode === mode; }).sort(channelOrder);
    chips.push({ mode: mode, khz: std.khz, on: mine.some(function (c) { return sameChannel(c, std); }) });
    mine.forEach(function (c) { if (!sameChannel(c, std)) chips.push({ mode: mode, khz: c.khz, on: true }); });
  });
  return chips;
}
// Listening to: a line per band listened to, in band order, its chips and whether it is receive only. Pure:
// [{ band, rxOnly, chips }].
function listenLines(cfg) {
  return channelGroups(cfg).map(function (g) { return { band: g.band, rxOnly: g.rxOnly, chips: bandChips(g.band, g.channels) }; });
}
// With one band listened to, the radio's: its chips and the note under them, as before the list held more than one
// band. Where the station has room for no more (band_room 0), the radio hears one at a time, or, with several of one mode
// listened to already, what does not fit beside them: a mode's second channel, named with its dial, or the other mode.
// { band: null } before the config. Pure.
function radioBandChips(cfg) {
  var list = listenedChannels(cfg);
  var band = list[0] ? list[0].band : null;
  if (!band) return { band: null, chips: [], note: '' };
  var on = list.filter(function (c) { return c.band === band; });
  var both = on.some(function (c) { return c.mode === 'FT8'; }) && on.some(function (c) { return c.mode === 'FT4'; });
  var chips = bandChips(band, on);
  var unlit = chips.filter(function (c) { return !c.on; }).map(function (c) {
    return c.mode + (on.some(function (o) { return o.mode === c.mode; }) ? ' ' + khzToMhzLabel(c.khz) : '');
  });
  var note = bandRxOnly(cfg, band.i) ? rxOnlyNote(band)
    : both ? 'Both fit in the radio’s window on ' + band.name + '.'
    : bandRoom(cfg)[String(band.n)] === 0 && on.length > 1
      ? unlit.join(' and ') + (unlit.length > 1 ? ' don\u2019t' : ' doesn\u2019t') + ' fit beside these on ' + band.name + '.'
    : bandRoom(cfg)[String(band.n)] === 0 ? 'On ' + band.name + ' the radio hears one channel at a time.'
    : 'Tap the other to listen to both.';
  return { band: band, chips: chips, note: note };
}
// A tap on a chip of `band` (`mode`, at `khz`, lit or not): { after, note }, after the list to write or null for
// none. A lit chip's channel goes: a band's last channel takes the band with it, and the station's last channel stays.
// An unlit chip adds its standard channel, or, where the station has room for one of the band's two (band_room 0) and
// the band has one, puts it in that one's place, the note saying so: with one band listened to, why and where the
// dial goes, as before the list grew; with several, in the station's terms, since the reason is the radio's. Pure.
function chipTap(cfg, band, mode, khz, on) {
  var list = listenedChannels(cfg);
  var here = list.filter(function (c) { return c.band === band; });
  if (on) {
    var mine = here.filter(function (c) { return c.mode === mode && c.khz === khz; })[0];
    if (!mine) return { after: null, note: '' };
    return list.length < 2 ? { after: null, note: LAST_CHANNEL_TEXT } : { after: channelsRemove(list, mine), note: '' };
  }
  var ch = makeChannel(mode, mode === 'FT8' ? band.ft8 : band.ft4);
  if (bandRoom(cfg)[String(band.n)] === 0 && here.length === 1) {
    var other = here[0];
    if (other.mode === mode) return { after: channelsReplace(list, other, ch), note: '' };
    var note = channelGroups(cfg).length > 1
      ? 'On ' + band.name + ' the station has room for one of FT8 and FT4: ' + mode + ' replaces ' + other.mode + '.'
      : 'On ' + band.name + ' FT8 and FT4 are ' + Math.round(Math.abs(ch.khz - other.khz)) +
        ' kHz apart, and the radio hears one at a time: ' + mode + ' replaces ' + other.mode +
        ', and the dial moves to ' + khzToMhzLabel(ch.khz) + ' MHz.';
    return { after: channelsReplace(list, other, ch), note: note };
  }
  return { after: channelsAdd(list, ch), note: '' };
}

// ---- A band's +: a channel on another frequency ----
// Set in `band`'s + box: `mode` at a typed frequency `t` (typedFreq()'s answer), added beside what is there.
// { after, ch }, after null where that channel is already listened to; or { why } for a frequency on another band: a
// band's + stays on its band. Whether the station takes a channel beside the others is its own to say: it refuses one
// it cannot hold, in its words, and the box offers plusReplace() (maintainer, 2026-12-17). Pure.
function plusList(cfg, band, mode, t) {
  if (t.why) return { why: t.why };
  if (t.band !== band) return { why: khzToMhzLabel(t.khz) + ' MHz is on ' + t.band.name + ', not ' + band.name + '.' };
  var list = listenedChannels(cfg);
  var ch = makeChannel(mode, t.khz);
  if (list.some(function (c) { return sameChannel(c, ch); })) return { after: null, ch: ch };
  return { after: channelsAdd(list, ch), ch: ch };
}
// After the station refused `ch` beside the list, what the box offers instead: `ch` in place of the band's channel
// in its mode, { old, after, label: "Replace FT8 14.074" }; null where the band has none in that mode. The first by
// dial where it has more than one. Pure.
function plusReplace(cfg, band, ch) {
  var list = listenedChannels(cfg);
  var old = list.filter(function (c) { return c.band === band && c.mode === ch.mode; }).sort(channelOrder)[0];
  if (!old || sameChannel(old, ch)) return null;
  return { old: old, after: channelsReplace(list, old, ch), label: 'Replace ' + old.mode + ' ' + khzToMhzLabel(old.khz) };
}

// ===================== The drawer: Tune =====================
// Whether the radio has a Tune carrier now (op_radio.js, renderRadioDrawer(), which reads the radio's state).
var tuneOffered = false;
// The channel the one Tune button tunes while the channels that transmit are on one band: the first of them, else the
// radio's first channel, which the station refuses on a receive-only band with its reason. null before the config.
// With them on more than one band, Tune opens a pick list (op_radio.js). Pure.
function tuneChannel(cfg) {
  return transmitChannels(cfg)[0] || listenedChannels(cfg)[0] || null;
}
// Tune on channel `c`'s dial, or off (`on`: it is on now). Which channel is tuned is the station's to say
// (tune_channel), so every page marks the same one.
function tuneTap(c, on) {
  radioPost('/api/radio/tune', on ? '0' : (c ? '1 ' + c.dial_hz : '1'), on ? 'Stopping Tune…' : 'Tune…').then(function () {
    renderChannels(lastCfg);
  }).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); });
}

// Draws the drawer: the band chips' state, Listening to and the frequency rows.
function renderChannels(cfg) {
  if (!document.getElementById('opBandDrawer')) return;
  syncDockBandGrid(cfg);
  renderListenChips(cfg);
}

// ===================== The drawer: the band grid (webapp.md, Band and frequency) =====================
// One button per active band, up to seven columns -- an 8th+ band wraps to a second row on its own (see the
// .bandgrid CSS comment), the bands listened to lit. Rebuilds the buttons themselves; only called at boot/after an
// explicit action (setForm()) or when the radio's bands change, never the periodic poll, so a button is not pulled
// out from under a tap (syncDockBandGrid() is the periodic half, which only re-classes them).
var builtRadioBands = '';  // the radio_bands the grids were last built for
function buildDockBandGrid(cfg) {
  builtRadioBands = String(cfg.radio_bands || '');
  var active = dockBands(cfg);
  var grid = document.getElementById('opBandGrid');
  grid.style.gridTemplateColumns = 'repeat(' + Math.min(active.length, 7) + ', 1fr)';
  grid.innerHTML = '';
  active.forEach(function (b) {
    var btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'bandbtn';
    btn.textContent = b.name;
    btn.disabled = !writesEnabled;
    btn.dataset.i = String(b.i);
    grid.appendChild(btn);
  });
  syncDockBandGrid(cfg);
}
// Lights the bands listened to, dims the ones a tap cannot add (bandChipsModel()), and says why under the grid.
function syncDockBandGrid(cfg) {
  var m = bandChipsModel(cfg);
  document.querySelectorAll('#opBandGrid .bandbtn').forEach(function (btn) {
    var chip = m.chips.filter(function (c) { return c.band.i === parseInt(btn.dataset.i, 10); })[0];
    var lit = !!chip && chip.lit;
    var dim = !!chip && chip.act === 'none';
    btn.classList.toggle('on', lit);
    btn.classList.toggle('dim', dim);
    btn.setAttribute('aria-pressed', lit ? 'true' : 'false');
    btn.disabled = !writesEnabled || dim;
  });
  var why = document.getElementById('opBandWhy');
  why.textContent = m.why;
  why.hidden = !m.why;
}
// A tap on a band chip (bandTapPlan()). Each asks first only when it ends something. The drawer stays open after
// every one, a band change included: its chips show what the tap did, and only Close closes it, as after a typed
// frequency (maintainer, 2026-12-17: a drawer that shut on a band change and not on a band added felt wrong).
async function bandTap(idx) {
  var band = BANDS[parseInt(idx, 10)];
  if (!band) return;
  var plan = bandTapPlan(lastCfg, band);
  if (plan.act === 'none') return;
  if (plan.act === 'add') {
    applyChannels(plan.after, { busy: 'Adding a band…' });
    return;
  }
  if (plan.act === 'off') {
    applyChannels(plan.after, { title: 'Turn ' + band.name + ' off?', ok: 'Turn off', busy: 'Turning a band off…' });
    return;
  }
  if (!plan.after) return;
  clearFreqDirty();
  applyChannels(plan.after, { title: 'Change band?', ok: 'Change band', busy: 'Changing band…' });
}

// ===================== The drawer: Listening to (webapp.md, Band and frequency) =====================
// With one band listened to, its chips (radioBandChips()), its + and the note under them. With several, a line per
// band: its name, its chips (listenLines()), its + and its TX / RX only chip. A band's + opens a box under its chips
// for a channel on another frequency. The chip of the channel Tune is on is marked, in every page (tune_channel).
// Rebuilt only when what it shows changes, so a poll never takes a box out from under a finger or a value being
// typed. A tap's note stays until the bands or the radio change (bench, 2026-11-21: "hears one at a time" stayed on
// after switching to a radio where both fit).
var listenNote = '';
var listenNoteFor = '';
var listenBuilt = '';
// The + box: the band it is open on (its metres, 0 for none), the mode chosen, its edit state, and after the station
// refused the typed channel, its reason in its words (why) and what the box offers instead (replace, plusReplace()).
var plusUi = { n: 0, mode: 'FT8', dirty: false, applied: null, why: '', replace: null };
function listenKey(cfg) {
  return channelGroups(cfg).map(function (g) { return g.band.n; }).join(',') + '/' + cfg.radio;
}
function lsnEl(tag, cls, text) {
  var e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text !== undefined) e.textContent = text;
  return e;
}
// A chip; `tune` the channel Tune is on (tuneChannelOn()), whose chip is marked.
function lsnChip(c, mhz, tune) {
  var tuned = c.on && !!tune && tune.mode === c.mode && tune.dial_hz === Math.round(c.khz * 1000);
  var btn = lsnEl('button', 'lsnchip' + (c.on ? ' on' : '') + (tuned ? ' tune' : ''));
  btn.type = 'button';
  btn.setAttribute('aria-pressed', c.on ? 'true' : 'false');
  btn.dataset.mode = c.mode;
  btn.dataset.khz = String(c.khz);
  btn.disabled = !writesEnabled;
  btn.appendChild(lsnEl('b', '', c.mode));
  btn.appendChild(lsnEl('span', '', khzToMhzLabel(c.khz) + (mhz ? ' MHz' : '')));
  if (tuned) btn.title = 'Tune is on ' + c.mode + ' ' + khzToMhzLabel(c.khz);
  return btn;
}
// A band's TX chip: lit reading TX while it transmits, unlit reading RX only while it is receive only.
function lsnTx(band, rxOnly) {
  var tx = lsnEl('button', 'lsntx' + (rxOnly ? '' : ' on'), rxOnly ? 'RX only' : 'TX');
  tx.type = 'button';
  tx.setAttribute('aria-pressed', rxOnly ? 'false' : 'true');
  tx.setAttribute('aria-label', band.name + ' transmits');
  tx.disabled = !writesEnabled;
  return tx;
}
// A band's +, which opens its box.
function lsnPlus(band) {
  var add = lsnEl('button', 'lsnplus', '+');
  add.type = 'button';
  add.disabled = !writesEnabled;
  add.setAttribute('aria-label', band.name + ': a channel on another frequency');
  add.setAttribute('aria-expanded', plusUi.n === band.n ? 'true' : 'false');
  return add;
}
function closePlusBox() {
  plusUi.n = 0;
  plusUi.dirty = false;
  plusUi.why = '';
  plusUi.replace = null;
}
function renderListenChips(cfg) {
  var lines = listenLines(cfg);
  var several = lines.length > 1;
  var one = radioBandChips(cfg);
  var key = listenKey(cfg);
  if (key !== listenNoteFor) listenNote = '';
  if (plusUi.n && !lines.some(function (l) { return l.band.n === plusUi.n; })) closePlusBox();
  var box = document.getElementById('opListenChips');
  var plus = document.getElementById('opPlusBox');
  var input = document.getElementById('opPlusInput');
  var tune = tuneChannelOn(cfg);
  var sig = JSON.stringify([cfg.channels, cfg.rx_only_bands, tune, writesEnabled, several, plusUi.n]);
  if (sig !== listenBuilt) {
    listenBuilt = sig;
    // What is being typed survives a rebuild: another page's change redraws the lines around it.
    var focused = document.activeElement === input;
    document.getElementById('opListen').appendChild(plus);
    box.textContent = '';
    box.classList.toggle('several', several);
    if (!several) {
      one.chips.forEach(function (c) { box.appendChild(lsnChip(c, true, tune)); });
      if (one.band) box.appendChild(lsnPlus(one.band));
      // One band left receive only (by its TX chip while another band was listened to, as the setting is the
      // station's): its TX chip, unlit, the way back to keying it.
      if (one.band && bandRxOnly(cfg, one.band.i)) box.appendChild(lsnTx(one.band, true));
      if (plusUi.n) box.parentNode.insertBefore(plus, box.nextSibling);
    } else {
      lines.forEach(function (l) {
        var line = lsnEl('div', 'lsnline' + (l.rxOnly ? ' rx' : ''));
        line.dataset.n = String(l.band.n);
        line.appendChild(lsnEl('b', 'lsnband', l.band.name));
        l.chips.forEach(function (c) { line.appendChild(lsnChip(c, false, tune)); });
        line.appendChild(lsnPlus(l.band));
        line.appendChild(lsnTx(l.band, l.rxOnly));
        box.appendChild(line);
        if (plusUi.n === l.band.n) box.appendChild(plus);
        if (l.rxOnly) box.appendChild(lsnEl('p', 'lsnrx', rxOnlyNote(l.band)));
      });
    }
    if (focused && plusUi.n) input.focus({ preventScroll: true });
  }
  plus.hidden = !plusUi.n;
  if (plusUi.n) renderPlusBox(cfg);
  document.getElementById('opListenNote').textContent = listenNote || (several ? '' : one.note);
  syncFreqInput(cfg);
}
// The + box's mode, its field, which follows nothing (it holds what is typed), and after a refusal the station's
// reason and the Replace it offers.
function renderPlusBox(cfg) {
  var band = BANDS.filter(function (b) { return b.n === plusUi.n; })[0];
  ['FT8', 'FT4'].forEach(function (m) {
    var b = document.getElementById('opPlus' + m);
    b.setAttribute('aria-pressed', plusUi.mode === m ? 'true' : 'false');
    b.classList.toggle('on', plusUi.mode === m);
  });
  document.getElementById('opPlusSet').disabled = !writesEnabled;
  document.getElementById('opPlusNote').textContent = plusUi.why;
  var rep = document.getElementById('opPlusReplace');
  rep.hidden = !plusUi.replace;
  rep.textContent = plusUi.replace ? plusUi.replace.label : '';
  rep.disabled = !writesEnabled;
  document.getElementById('opPlusInput').setAttribute('aria-label', (band ? band.name + ' ' : '') + plusUi.mode +
    ' frequency, MHz or kHz');
}
// What was typed or chosen in the box changed: the refusal it showed is about something else now.
function plusEdited() {
  plusUi.why = '';
  plusUi.replace = null;
}
// A tap on a chip: its channel off, or on (chipTap()), asking first only when it ends something.
function listenChipTap(band, mode, khz, on) {
  var tap = chipTap(lastCfg, band, mode, khz, on);
  listenNote = tap.note;
  listenNoteFor = listenKey(lastCfg);
  if (!tap.after) { renderListenChips(lastCfg); return; }
  applyChannels(tap.after, {}).then(function (went) {
    if (!went) listenNote = '';
    renderListenChips(lastCfg);
  });
}
// A band's +: opens its box under its chips, empty and in FT8, or closes it.
function plusTap(band) {
  if (plusUi.n === band.n) closePlusBox();
  else {
    closePlusBox();
    plusUi.n = band.n;
    plusUi.mode = 'FT8';
    var input = document.getElementById('opPlusInput');
    input.value = '';
    setTimeout(function () { input.focus(); }, 0);
  }
  renderListenChips(lastCfg);
}
// Set, Enter or the keyboard's Done in the + box: the typed channel added beside the others (plusList()). A
// frequency the page cannot take (not a number, another band) shows in a dialog with the typed value kept. A channel
// the station refuses keeps the box open with its reason, and where the band has a channel in that mode, a Replace
// for it (plusReplace()). One the station takes closes the box and the drawer, as a frequency row's does.
function applyPlusInput() {
  var band = BANDS.filter(function (b) { return b.n === plusUi.n; })[0];
  var input = document.getElementById('opPlusInput');
  if (!band) return;
  plusUi.applied = input.value;
  var r = plusList(lastCfg, band, plusUi.mode, typedFreq(input.value, lastCfg));
  if (r.why) { refuseDockFreq(r.why); return; }
  if (!r.after) { plusDone(); return; }
  plusEdited();
  plusWrite(r.after, function (why) {
    plusUi.why = why;
    plusUi.replace = plusReplace(lastCfg, band, r.ch);
  });
}
// The box's Replace: the typed channel in place of the band's one in its mode, asking first when that ends something.
function plusReplaceTap() {
  if (!plusUi.replace) return;
  var after = plusUi.replace.after;
  plusEdited();
  plusWrite(after, function (why) { plusUi.why = why; });
}
// Writes `after` from the box: closes it once the station takes it; `refused(why)` with the station's reason.
function plusWrite(after, refused) {
  return applyChannels(after, {
    title: 'Change channels?', ok: 'Change channels', busy: 'Changing channels…',
    refused: function (why) { refused(why); renderListenChips(lastCfg); },
    written: function (ok) { if (ok) plusDone(); }
  });
}
function plusDone() {
  var input = document.getElementById('opPlusInput');
  input.blur();
  closePlusBox();
  input.value = '';
  renderListenChips(lastCfg);
}

// ===================== The drawer: the frequency rows (webapp.md, Band and frequency) =====================
// With one band listened to, a row per mode listened to on it, FT8's and FT4's, each with its own edit state, each
// the band's first channel in its mode (radioChannel()): a second of a mode is its chip, which turns it off, and the
// band's +. Hidden with several bands, where a band's + is the way to another frequency. Each field shows its channel's frequency, except while
// the operator is editing it: a poll never overwrites a value being typed.
var FREQ_ROWS = {
  FT8: { row: 'opFreqRow', input: 'opFreqInput', down: 'opFreqDown', up: 'opFreqUp', set: 'opFreqSet', dirty: false, applied: null },
  FT4: { row: 'opFt4FreqRow', input: 'opFt4FreqInput', down: 'opFt4FreqDown', up: 'opFt4FreqUp', set: 'opFt4FreqSet',
         dirty: false, applied: null }
};
var FREQ_MODES = ['FT8', 'FT4'];
// The radio's band's channel in `mode`, the lowest where it has more than one; null for none.
function radioChannel(cfg, mode) {
  var list = listenedChannels(cfg);
  var band = list[0] ? list[0].band : null;
  return list.filter(function (c) { return c.band === band && c.mode === mode; }).sort(channelOrder)[0] || null;
}
function syncFreqInput(cfg) {
  var several = channelGroups(cfg).length > 1;
  var on = radioBandChips(cfg).chips.filter(function (c) { return c.on; }).map(function (c) { return c.mode; });
  FREQ_MODES.forEach(function (mode) {
    var r = FREQ_ROWS[mode];
    // A row while its channel is listened to and one band is; FT8's before the first config.
    document.getElementById(r.row).hidden = several || (on.length ? on.indexOf(mode) < 0 : mode !== 'FT8');
    var input = document.getElementById(r.input);
    if (r.dirty || document.activeElement === input) return;
    var c = radioChannel(cfg, mode);
    input.value = c ? khzToMhzLabel(c.khz) : '';
  });
}
function clearFreqDirty() {
  FREQ_MODES.forEach(function (mode) { FREQ_ROWS[mode].dirty = false; });
}
// A frequency typed or nudged in the `mode` row: { after, band }, band set where it is on another band than the
// radio's, which is a band change to that channel alone; null where nothing changes. Pure.
function freqRowList(cfg, mode, khz, band) {
  var list = listenedChannels(cfg);
  var radio = list[0] ? list[0].band : null;
  if (band !== radio) return { after: [makeChannel(mode, khz)], band: band };
  var c = radioChannel(cfg, mode);
  if (!c || c.khz === khz) return null;
  return { after: channelsRetune(list, c, khz), band: null };
}
// A frequency for the `mode` row: on the radio's band its channel moves, asking first only when that ends something;
// on another active band it is a band change to that channel alone, which always asks (operator decision
// 2026-09-28). Resolves false when declined, so a typed value stays in its box.
function setRowFreq(mode, khz, band) {
  var ch = freqRowList(lastCfg, mode, khz, band);
  if (!ch) return Promise.resolve(true);
  if (ch.band) {
    return applyChannels(ch.after, { always: true, title: 'Change band to ' + band.name + '?',
                                     text: khzToMhzLabel(khz) + ' MHz is on ' + band.name + '.', ok: 'Change band',
                                     busy: 'Changing band…' });
  }
  return applyChannels(ch.after, { title: 'Change frequency?', ok: 'Change frequency', busy: 'Setting frequency…' });
}
function applyDockFreqInput(mode) {
  var r = FREQ_ROWS[mode];
  var input = document.getElementById(r.input);
  r.applied = input.value;
  var t = typedFreq(input.value, lastCfg);
  if (t.why) { refuseDockFreq(t.why); return; }
  setRowFreq(mode, t.khz, t.band).then(function (went) {
    if (!went) return;
    r.dirty = false;
    input.blur();
  });
}
// − and + leave the drawer open, and the field shows what landed once the write does.
function nudgeDockFreq(deltaKhz, mode) {
  var c = radioChannel(lastCfg, mode);
  if (!c) return;
  FREQ_ROWS[mode].dirty = false;
  setRowFreq(mode, Math.round((c.khz + deltaKhz) * 10) / 10, c.band);
}

// ===================== A change of channels, written whole =====================

// Auth'd POST without radioPost()'s failure toast and loadConfig() -- a change fires several of these together and
// wants one config write at the end, not a reload per call.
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

// The channel on the air now, as the station names it (txChannelOf()).
function onAirChannel() {
  return txChannelOf(txHud, lastCfg);
}

// Redraws what a change of channels shows.
function redrawChannels() {
  renderChannels(lastCfg);
}

// Cancels the queue entries on the channels a change drops, and a transmission on the air on one (a cancel also
// blocks a TX armed for this slot, so it is sent only then), then writes `after` as the channel list in one
// putConfigLine(). The main board ends them too whatever the page did (autoseq.md, The station's channels). A refusal
// shows in a dialog, or goes to `refused(reason)`, the station's words alone, where the caller shows it itself (a
// band's + box). `written(ok)` hears how the write ended.
function writeChannels(after, change, busy, refused, written) {
  var stops = change.ids.map(function (id) { return authPostQuiet('/api/queue/cancel', id); });
  if (change.tx) stops.push(authPostQuiet('/api/tx/cancel'));
  Promise.all(stops).then(function () {
    var w = ConfigUi.putConfigLine('channels=' + serializeChannels(after), busy || 'Changing channels…',
                                   refused ? function (why, reason) { refused(reason || why); } : true);
    redrawChannels();  // the write is laid over the config now (beginConfigWrite())
    return w;
  }).then(function (ok) {
    if (written) written(!!ok);
  }).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); })
    .then(redrawChannels);
}

// Writes `after` as the channel list. Asks first only when the change ends something (o.always: whatever it ends, as
// a frequency on another band does), with o.title, o.text and o.ok, then ends what is on the channels it drops
// (writeChannels(), with o.refused and o.written). Adding a channel ends nothing and asks nothing. Resolves false when
// declined, so a typed value stays in its box; true once the write is under way.
async function applyChannels(after, o) {
  o = o || {};
  var before = listenedChannels(lastCfg);
  var change = channelChangeEnds(queue, before, after, onAirChannel());
  if (o.always || change.ends.length) {
    var yes = await askConfirm({ title: o.title || 'Change channels?', text: [o.text, endsSentence(change.ends)],
                                 ok: o.ok || 'Change channels' });
    if (!yes) return false;
  }
  writeChannels(after, change, o.busy, o.refused || null, o.written || null);
  return true;
}

// What a change ends, as clauses of one sentence ("This ends your CQ, ends your QSO with K9ABC and stops the
// transmission on the air."). Pure: webapp/tests/test_ask_confirm.js runs it.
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
// The clauses joined: "ends your CQ and ends your QSO with K9ABC".
function endsPhrase(ends) {
  if (!ends.length) return '';
  var last = ends[ends.length - 1];
  return ends.length > 1 ? ends.slice(0, -1).join(', ') + ' and ' + last : last;
}
function endsSentence(ends) {
  return ends.length ? 'This ' + endsPhrase(ends) + '.' : '';
}

// What moving the whole station, as the update does, would end: a running CQ, queued QSOs and a transmission on
// the air. The update confirms first (confirmRetune()) and then ends these with endQueueAndTx().
function retuneEnds() {
  var ids = Object.keys(queue);
  var calls = ids.filter(function (id) { return queue[id].dxcall !== 'CQ'; })
    .map(function (id) { return queue[id].dxcall; });
  var cq = ids.some(function (id) { return queue[id].dxcall === 'CQ'; });
  return endsClauses(calls, !!(txHud && txHud.active && !txHud.aborted), cq);
}
// Resolves true when it is safe to go ahead: nothing to end, or the operator said yes.
function confirmRetune(verb) {
  var ends = retuneEnds();
  if (!ends.length) return Promise.resolve(true);
  return askConfirm({ title: verb + '?', text: [endsSentence(ends)], ok: verb });
}
// Ends everything retuneEnds() names: the transmission on the air, and every queue entry, the CQ included.
function endQueueAndTx() {
  var stops = [authPostQuiet('/api/tx/cancel')];
  Object.keys(queue).forEach(function (id) {
    stops.push(authPostQuiet('/api/queue/cancel', id));
  });
  return Promise.all(stops);
}

// The in-page confirmation (#askSheet), for a change that ends something and the update's review. Resolves true on
// OK, false on Cancel, Escape or a tap outside the card. One at a time: a second ask while one is open is declined,
// which covers a field's change event firing as the dialog takes the focus.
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
      resolve(yes === true);
    };
  });
}

// ===================== A typed frequency refused =====================
// A refusal shows in a dialog, where the operator is looking, the drawer staying open with the typed value to fix
// (operator feedback 2026-09-28).
function refuseDockFreq(why) {
  alert(why);
}

// The phone keyboard's ✓ / Done acts like Set (operator request 2026-09-28). On iOS it sends no key event: it only
// closes the keyboard, so the input commits its edit (change) with no tap before it. Any tap -- Set, −, +, a decode
// -- reaches the page first, so a change right after a tap is left to that tap's own handler. `applied` stops a
// second apply when the confirmation or refusal dialog that Set or Enter opened takes the focus.
var lastTapMs = 0;

// A band's TX chip (TX / RX only). Making it receive only ends what is queued there, and a transmission on the air there,
// so that asks first; letting it transmit again asks nothing. Station's rx_only_bands, in one write.
function rxOnlyTap(band, toRxOnly) {
  if (!band) return;
  var off = toRxOnly ? rxBandOffEnds(queue, band.n) : { ids: [], ends: [] };
  var air = onAirChannel();
  var airHere = toRxOnly && !!air && khzToBand(air.dial_hz / 1000) === band;
  var ends = airHere ? off.ends.concat(['stops the transmission on the air']) : off.ends;
  var go = !ends.length ? Promise.resolve(true) : askConfirm({
    title: 'Make ' + band.name + ' receive only?', text: [endsSentence(ends)], ok: 'Receive only',
  });
  go.then(function (yes) {
    if (!yes) return;
    var stops = off.ids.map(function (id) { return authPostQuiet('/api/queue/cancel', id); });
    if (airHere) stops.push(authPostQuiet('/api/tx/cancel'));
    return Promise.all(stops).then(function () {
      // The busy text names what was asked, since a refusal is shown as it with "failed" ("Setting 20m to transmit
      // failed: …"): it read "Changing bands failed" for a chip that changes no band (bench, 2026-12-18).
      var w = ConfigUi.putConfigLine('rx_only_bands=' + rxOnlyValue(lastCfg, band.n, toRxOnly),
                                     'Setting ' + band.name + (toRxOnly ? ' receive only…' : ' to transmit…'), true);
      renderChannels(lastCfg);
      return w;
    });
  }).catch(function (e) { failMsg(String(e && e.message ? e.message : e)); })
    .then(function () { renderChannels(lastCfg); });
}

// parseActiveBands() lives in bands.js (shared with swr.html).

// One button per band, in Settings' grid: a checkbox for active_bands membership only. Band and frequency are in
// the radio drawer (webapp.md, Band and frequency). Once the main board has read the radio, only its bands are
// offered (radioBandSet()); a band saved in active_bands that the radio lacks is still shown, ticked and marked, so it
// is not dropped without the operator.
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

// What ran as app.html's script loaded, run from there at the same place.
function opBandInit() {
  // A band tap leaves the drawer open (bandTap()).
  document.getElementById('opBandGrid').onclick = function (ev) {
    var btn = ev.target.closest('.bandbtn');
    if (!btn || btn.disabled) return;
    bandTap(btn.dataset.i);
  };
  // Listening to: a chip, a band's + and a band's TX chip, by what was tapped. A chip in a band's line is that band's;
  // with one band, the radio's.
  document.getElementById('opListenChips').onclick = function (ev) {
    var btn = ev.target.closest('button');
    if (!btn || btn.disabled || ev.target.closest('#opPlusBox')) return;
    var line = btn.closest('.lsnline');
    var band = line ? BANDS.filter(function (b) { return String(b.n) === line.dataset.n; })[0] : radioBandChips(lastCfg).band;
    if (!band) return;
    if (btn.classList.contains('lsnchip')) {
      listenChipTap(band, btn.dataset.mode, parseFloat(btn.dataset.khz), btn.getAttribute('aria-pressed') === 'true');
    } else if (btn.classList.contains('lsnplus')) {
      plusTap(band);
    } else if (btn.classList.contains('lsntx')) {
      rxOnlyTap(band, btn.getAttribute('aria-pressed') === 'true');
    }
  };
  FREQ_MODES.forEach(function (mode) {
    document.getElementById(FREQ_ROWS[mode].input).addEventListener('input', function () { FREQ_ROWS[mode].dirty = true; });
  });

  // A band's + box: its mode, Set (Enter, the keyboard's Done), and Cancel (Escape), which closes it adding nothing.
  ['FT8', 'FT4'].forEach(function (m) {
    document.getElementById('opPlus' + m).onclick = function () {
      if (plusUi.mode !== m) plusEdited();
      plusUi.mode = m;
      renderPlusBox(lastCfg);
    };
  });
  var plusInput = document.getElementById('opPlusInput');
  document.getElementById('opPlusSet').onclick = applyPlusInput;
  document.getElementById('opPlusReplace').onclick = plusReplaceTap;
  document.getElementById('opPlusCancel').onclick = function () { closePlusBox(); renderListenChips(lastCfg); };
  plusInput.addEventListener('input', function () { plusUi.dirty = true; plusEdited(); renderPlusBox(lastCfg); });
  plusInput.addEventListener('focus', function () { plusUi.applied = null; });
  plusInput.addEventListener('keydown', function (ev) {
    if (ev.key === 'Enter') { ev.preventDefault(); applyPlusInput(); }
    else if (ev.key === 'Escape') { ev.preventDefault(); closePlusBox(); renderListenChips(lastCfg); }
  });
  plusInput.addEventListener('change', function () {
    if (!drawerOpen || !plusUi.dirty || !plusUi.n) return;
    if (Date.now() - lastTapMs < 600) return;
    if (this.value === plusUi.applied) return;
    applyPlusInput();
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

  ['pointerdown', 'touchstart'].forEach(function (type) {
    document.addEventListener(type, function () { lastTapMs = Date.now(); }, { capture: true, passive: true });
  });

  // A QMX's frequency rows: Set, Enter and the keyboard's Done apply; Escape puts the frequency back.
  FREQ_MODES.forEach(function (mode) {
    var r = FREQ_ROWS[mode];
    var input = document.getElementById(r.input);
    document.getElementById(r.set).onclick = function () { applyDockFreqInput(mode); };
    input.onkeydown = function (ev) {
      if (ev.key === 'Enter') {
        ev.preventDefault();
        applyDockFreqInput(mode);
      } else if (ev.key === 'Escape') {
        clearFreqDirty();
        syncFreqInput(lastCfg);
        this.blur();
      }
    };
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
