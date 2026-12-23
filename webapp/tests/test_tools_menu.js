#!/usr/bin/env node
// Tools' menu (docs/architecture/webapp.md, Tools): runs tools_ui.js's own toolsMenuModel(), which says
// what each row reads under its name and when it turns amber: for a running sweep and for Listen, since having no
// internet is ordinary on a summit. Also holds app.html's markup to the model: every page has a row and a
// Back, and SWR sweep's row and Listen's are links to their own pages.
'use strict';
const vm = require('vm');
const fs = require('fs');
const path = require('path');
const assert = require('assert');

const src = fs.readFileSync(path.join(__dirname, '..', 'app', 'app.html'), 'utf8');
// tools_ui.js loaded whole: loading it only defines, so it needs no page.
const ctx = { parseUtcIso: (s) => Date.parse(/Z$/.test(s) ? s : s + 'Z') };
vm.createContext(ctx);
vm.runInContext(fs.readFileSync(path.join(__dirname, '..', 'app', 'tools_ui.js'), 'utf8'), ctx);
const model = (over) => ctx.ToolsUi.toolsMenuModel(Object.assign({
  call: 'KB2SLO', hearsStatus: 'listening', stations: 14, wxLoaded: true, sfi: 148.4, kp: 2, wxAgo: '6m ago', sweep: false, listen: false,
}, over || {}));
const row = (r) => [r.text, r.tone, r.glyph];

// Everything reachable, nothing running: every row quiet.
const m = model();
assert.deepStrictEqual(row(m.hears), ['14 stations · last hour', '', '']);
assert.deepStrictEqual(row(m.wx), ['SFI 148 · K 2 · 6m ago', '', '']);
assert.deepStrictEqual(row(m.swr), ['Tune an antenna · keys the radio', '', '']);
assert.deepStrictEqual(row(m.listen), ['Voice and CW by ear · stops FT8', '', '']);

// Who hears me: the count, or why there is none. A source that cannot be reached says so over a count that
// can no longer grow, and is never amber.
assert.strictEqual(model({ stations: 1 }).hears.text, '1 station · last hour');
assert.strictEqual(model({ stations: 0 }).hears.text, 'Listening · none in the last hour');
assert.strictEqual(model({ stations: 0, hearsStatus: 'connecting' }).hears.text, 'Connecting…');
assert.strictEqual(model({ stations: 3, hearsStatus: 'connecting' }).hears.text, '3 stations · last hour', 'the stored copy counts while it connects');
for (const st of ['offline', 'unreachable']) assert.deepStrictEqual(row(model({ hearsStatus: st }).hears), ['Can’t reach PSKReporter', '', ''], st);
assert.deepStrictEqual(row(model({ hearsStatus: 'refused' }).hears), ['PSKReporter refused the connection', '', '']);
assert.deepStrictEqual(row(model({ call: '' }).hears), ['Set your call in Settings', '', '']);
assert.strictEqual(model({ call: undefined }).hears.text, 'Stations that report hearing you', 'no config read yet says nothing of the call');

// Band conditions: the solar flux and K-index, with their age; a value never shows without one.
assert.strictEqual(model({ kp: null }).wx.text, 'SFI 148 · 6m ago');
assert.strictEqual(model({ sfi: null, kp: 2.33 }).wx.text, 'K 2.3 · 6m ago');
assert.deepStrictEqual(row(model({ sfi: null, kp: null, wxAgo: '' }).wx), ['Can’t reach solar.w5mmw.net', '', '']);
assert.strictEqual(model({ sfi: null, kp: null, wxAgo: '', wxLoaded: false }).wx.text, 'Loading…');

// The page's model, from solar.json as solar.w5mmw.net writes it: a verdict is Good, Fair or Poor or is not shown as
// one, a figure the file has none for is left out, and a unit is added once.
const cx = (j) => JSON.parse(JSON.stringify(ctx.ToolsUi.condxModel(j)));
const SOLAR = {
  schema_version: 2, observed_utc: '2026-12-21T17:30:00Z',
  current: {
    solarflux: { value: 82.0, display: '82', units: 'SFU' }, sunspots: { value: 36, display: '36', units: null },
    aindex: { value: 6, display: '6', units: null }, kindex: { value: 1.0, display: '1', units: null },
    xray: { value: null, display: 'B1.5', units: null }, solarwind: { value: 368.8, display: '368.8', units: 'km/s' },
    magneticfield: { value: -3.6, display: '-3.6 nT', units: 'nT' }, geomagfield: { value: 0, display: 'Quiet', units: 'G-scale' },
    signalnoise: { value: null, display: 'S0-S1', units: null }, muf: { value: null, display: '--', units: 'MHz' },
  },
  bands: [
    { name: '80m-40m', day: { conditions: 'Fair', class: 'status fair' }, night: { conditions: 'Good', class: 'status good' } },
    { name: '30m-20m', day: { conditions: 'Good' }, night: { conditions: 'Poor' } },
  ],
};
const got = cx(SOLAR);
assert.deepStrictEqual(got.bands, [{ name: '80–40 m', day: 'Fair', night: 'Good' }, { name: '30–20 m', day: 'Good', night: 'Poor' }]);
assert.deepStrictEqual(got.rows, [['Solar flux (SFI)', '82 SFU'], ['Sunspots', '36'], ['A-index', '6'], ['K-index', '1'], ['X-ray', 'B1.5'],
  ['Solar wind', '368.8 km/s'], ['Bz', '-3.6 nT'], ['Geomagnetic field', 'Quiet'], ['Noise', 'S0-S1']]);
assert.deepStrictEqual([got.sfi, got.kp, got.at], [82, 1, Date.parse('2026-12-21T17:30:00Z')]);
// The file's shape is its author's to change: nothing odd becomes a verdict or a figure.
const odd = cx({ observed_utc: 'soon', current: { solarflux: { value: '82', display: '--' }, kindex: { value: NaN, display: 7 } },
  bands: [{ name: '17m-15m', day: { conditions: '<b>Great</b>' }, night: null }, { name: 5 }, null] });
assert.deepStrictEqual(odd.bands, [{ name: '17–15 m', day: '', night: '' }]);
assert.deepStrictEqual([odd.rows, odd.sfi, odd.kp, odd.at], [[], null, null, null], 'an unreadable time is no time');
for (const junk of [null, 'x', [], {}, { bands: [] }, { current: {} }, { bands: 'Good' }]) assert.strictEqual(ctx.ToolsUi.condxModel(junk), null, JSON.stringify(junk));

// SWR sweep: the one row that wants the operator, while a carrier is going out.
assert.deepStrictEqual(row(model({ sweep: true }).swr), ['Sweep running', 'amber', '!']);
// Listen: amber while it has the radio, since FT8 is stopped until it lets go.
assert.deepStrictEqual(row(model({ listen: true }).listen), ['Listening · FT8 is stopped', 'amber', '!']);

// The markup: a row for every page and a page for every row but SWR sweep's and Listen's, which are links to swr.html and listen.html;
// each page with a Back and a title.
const section = src.slice(src.indexOf('<section id=view-tools>'), src.indexOf('<section id=view-settings>'));
const rows = [...section.matchAll(/class=navrow data-page=(\w+)/g)].map((x) => x[1]);
const pages = [...section.matchAll(/class="setpage sub" data-page=(\w+)/g)].map((x) => x[1]);
assert.deepStrictEqual(rows, ['hears', 'wx', 'swr', 'listen']);
assert.deepStrictEqual(pages, ['hears', 'wx']);
assert(/<a id=toolsSwrLink class=navrow data-page=swr href=swr\.html>/.test(section), 'SWR sweep opens its own page');
assert(/<a id=toolsListenLink class=navrow data-page=listen href=listen\.html>/.test(section), 'Listen opens its own page');
// Listen is experimental: its row sits under a heading that says so, and a line that it stops FT8.
assert(/<p class=navhd>Experimental<\/p>\s*<p class=navnote>[^<]*Listen stops FT8 while it runs\.<\/p>\s*<a id=toolsListenLink /.test(section),
  'Listen is under the Experimental heading');
pages.forEach((p) => assert(section.includes('id=toolsp-' + p + ' '), 'page id for ' + p));
assert.strictEqual((section.match(/class=setback>&lsaquo; Tools</g) || []).length, pages.length);
assert.strictEqual((section.match(/<h2 tabindex=-1>/g) || []).length, pages.length);
assert.deepStrictEqual(Object.keys(m).sort(), rows.slice().sort(), 'the model and the menu name the same rows');

console.log('test_tools_menu: ok');
