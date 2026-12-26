#!/usr/bin/env node
// A station is called from its callsign card (docs/architecture/webapp.md, the callsign card: Call), in one
// browser on a simulated station: the card of a station the simulator heard has a Call button saying where and
// how long ago; the tap names one of that station's own heard decodes to the station, whose queue then holds
// it, and the card goes; the station's own card has no such button; and a row heard on a channel the station
// does not listen to is refused with the reason.
'use strict';
const { run, check, until, CYCLE_MS } = require('./harness');

run(async (st) => {
  const sent = [];
  const A = await st.browser('A', {
    route: (ctx) => ctx.route(st.origin + '/api/queue/reply', (r) => { sent.push(r.request().postData()); return r.fallback(); }),
  });
  await A.evaluate(() => showView('operate'));
  const heardOf = async (call) => (await (await fetch(st.origin + '/api/heard?take=50&call=' + call)).json()).decodes || [];

  // The station the simulator works (host_mock/test_qso.json), once that QSO is logged and out of the queue, and
  // once its last messages to us are an exchange that is over: the row to call from is then its CQ, as it would
  // be for a station worked an hour ago.
  const call = 'N6HAN';
  const total = async () => (await (await fetch(st.origin + '/api/log/entries?take=1')).json()).total;
  check('the simulator logs its QSO', await until(async () => (await total()) >= 1, 60000), await total());
  const free = await until(() => A.evaluate(async (c) => {
    if (queuedCalls().indexOf(c) >= 0) return null;
    const j = await (await fetch('/api/heard?take=10&call=' + c)).json();
    const pick = CallInfo.heardCallPick(j.decodes || [], lastCfg.call, Date.now());
    return pick && /^CQ /.test(pick.x) ? pick.x : null;
  }, call), 60000);
  check('its exchange with us is over, and it is out of the queue', !!free, free);
  if (!free) return;

  await A.evaluate((c) => showCallInfo(c), call);
  const shown = await until(() => A.evaluate(() => {
    const row = document.getElementById('ciCall'), btn = document.getElementById('ciCallBtn');
    return row && !row.hidden && btn ? { text: row.textContent, disabled: btn.disabled } : null;
  }), 10000);
  check('its card has a Call button', !!shown && !shown.disabled, shown);
  check('saying where and how long ago it was heard', !!shown && /^Call20m FT8 · heard .+ ago$/.test(shown.text), shown && shown.text);
  if (!shown) return;

  await A.click('#ciCallBtn');
  const queued = await until(() => A.evaluate((c) => queuedCalls().indexOf(c) >= 0, call), CYCLE_MS);
  check('the station queues it', !!queued, call);
  const ids = (await heardOf(call)).map((r) => String(r.s));
  check('from one of its own heard decodes, by its id', sent.length === 1 && ids.indexOf(String(sent[0])) >= 0, { sent, ids: ids.slice(0, 5) });
  check('and the card goes', await until(() => A.evaluate(() => document.getElementById('callInfoModal').hidden), 10000),
        await A.evaluate(() => (document.getElementById('ciCall') || {}).textContent));

  // The station's own call: nothing to call.
  await A.evaluate(() => showCallInfo(lastCfg.call));
  await until(() => A.evaluate(() => /Heard|No decodes/.test(document.getElementById('ciHeard').textContent) &&
    !/reading/.test(document.getElementById('ciHeard').textContent)), 10000);
  check('the station\'s own card has no Call', await A.evaluate(() => !document.getElementById('ciCall')));
  await A.evaluate(() => CallInfo.hide());

  // A row heard where the station does not listen: refused, and why.
  const why = await A.evaluate(() => [cardCallRefusal({ s: 1, sl: 75, fq: 7047500 }), cardCallRefusal({ s: 1, sl: 150, fq: 14074000 })]);
  check('a row heard off the channels listened to is refused', why[0] === 'Not listening on 40m FT4 now', why[0]);
  check('one heard on a channel listened to is not', why[1] === '', why[1]);
});
