#!/usr/bin/env node
// Settings › Station's Comment, Standard or Custom (docs/architecture/webapp.md, Settings › Station), in two
// browsers on one simulated station: a new station shows Standard and what it logs; Custom opens the text and
// writes nothing until it changes; the other browser follows; Standard puts it back; and the line under it names
// the radio in use.
'use strict';
const { run, check, until } = require('./harness');

const STANDARD = 'micro-FT8 / /Radio';

run(async (st) => {
  const A = await st.browser('A');
  const B = await st.browser('B');
  const comment = async () => (await st.station()).comment1;
  const shows = async (p) => ({ choice: await p.inputValue('#comment_sel'), text: await p.isVisible('#comment1'),
                                line: await p.textContent('#commentHint') });
  const reload = (p) => p.evaluate(() => ConfigUi.loadConfig());

  await A.settings('station');
  let s = await shows(A);
  check('a new station shows Standard, with no text to edit', s.choice === '' && !s.text, s);
  check('and what a QSO will carry', s.line === 'Logged as: micro-FT8 / QMX', s.line);

  await A.selectOption('#comment_sel', '*');
  s = await shows(A);
  check('Custom shows the text, the comment as it is', s.choice === '*' && s.text
    && (await A.inputValue('#comment1')) === STANDARD, s);
  await reload(A);
  s = await shows(A);
  check('and stays through a read of the settings', s.choice === '*' && s.text, s);
  check('having written nothing', (await comment()) === STANDARD, await comment());

  await A.fill('#comment1', 'TNX QSO');
  await A.evaluate(() => document.getElementById('comment1').blur());
  check('typed text is the station\'s', await until(async () => (await comment()) === 'TNX QSO', 5000), await comment());
  await B.settings('station');
  await reload(B);
  s = await shows(B);
  check('B shows Custom and the text', s.choice === '*' && s.text && (await B.inputValue('#comment1')) === 'TNX QSO', s);
  check('with no line, since it is logged as it reads', !(await B.isVisible('#commentHint')), s.line);

  await B.selectOption('#comment_sel', '');
  check('Standard puts the station\'s own back', await until(async () => (await comment()) === STANDARD, 5000), await comment());
  check('B shows Standard again', await until(async () => {
    const b = await shows(B);
    return b.choice === '' && !b.text && b.line === 'Logged as: micro-FT8 / QMX';
  }, 5000), await shows(B));
  await reload(A);
  s = await shows(A);
  check('and so does A', s.choice === '' && !s.text, s);

  // The radio changes: the stored comment does not, and the line does.
  await st.put('radio=6\n');
  await reload(A);
  s = await shows(A);
  check('on an HL2 Standard is logged as HL2', s.choice === '' && s.line === 'Logged as: micro-FT8 / HL2', s);
  check('with the same comment stored', (await comment()) === STANDARD, await comment());

  // A browser that is not paired cannot change it.
  const C = await st.browser('C', { paired: false });
  await C.settings('station');
  await C.selectOption('#comment_sel', '*');
  await C.fill('#comment1', 'NOT MINE');
  await C.evaluate(() => document.getElementById('comment1').blur());
  check('a browser not paired is refused, with a toast', await until(async () =>
    (await C.toasts()).some((t) => /button on the sidekick/i.test(t)), 5000), await C.toasts());
  check('the station unchanged', (await comment()) === STANDARD, await comment());
});
