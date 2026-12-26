#!/usr/bin/env node
// QSOs whose first read of the log got no reply reads it again (docs/architecture/webapp.md, QSOs), in a
// browser on one simulated station: opened while the station's log cannot be read, the tab says so; once it
// can, the tab's own timer brings the list, with nobody leaving the tab or loading the page again.
'use strict';
const { run, check, until } = require('./harness');

run(async (st) => {
  const total = async () => (await (await fetch(st.origin + '/api/log/entries?take=1')).json()).total;
  check('the simulator logs its QSO', await until(async () => (await total()) >= 1, 60000), await total());

  let away = true;   // the station's log does not answer
  let refused = 0;
  const A = await st.browser('A', {
    clock: true,
    route: (ctx) => ctx.route(st.origin + '/api/log/entries**', (r) => {
      if (!away) return r.fallback();
      refused++;
      return r.abort();
    }),
  });
  const list = () => A.textContent('#logList');
  await A.evaluate(() => showView('log'));
  check('opened with no reply, QSOs says so', await until(async () => /no reply from sidekick/.test(await list()), 10000), await list());
  check('and shows no QSO', (await A.$$('#logList .frow')).length === 0);

  // Still no reply at the tab's next look: it asked again, and still says so.
  const before = refused;
  await A.clock.fastForward(9000);
  check('it asks again while there is no reply', await until(() => refused > before, 10000), refused - before);
  check('and still says so', /no reply from sidekick/.test(await list()), await list());

  away = false;
  await until(async () => !(await A.evaluate(() => LogUi.logLoading())), 10000);
  await A.clock.fastForward(9000);
  const rows = await until(async () => (await A.$$('#logList .frow')).length >= 1, 10000);
  check('the log answers: the list comes by itself', rows, await list());
  check('without the no-reply line', !/no reply from sidekick/.test(await list()), await list());
  check('under its summary line', await until(async () => /^1 QSO · /.test((await A.textContent('#logSummary')) || ''), 10000),
    await A.textContent('#logSummary'));
});
