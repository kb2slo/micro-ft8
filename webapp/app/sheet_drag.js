// Drag a sheet shut by its header (docs/architecture/webapp.md, Sheets close by a drag): the gesture a phone's
// own sheets have. A finger down on the header, moved down, and the sheet follows it; let go past a third of
// the sheet's height, or with a flick, and it closes; short of that it goes back. One place for the rule and the
// pointer handling, so every sheet that takes it feels the same. What moving and closing mean is the sheet's:
// a card slides, the radio drawer's height shrinks.
//
// SheetDrag.attach(handle, opts): handle is the element a drag starts on. opts:
//   height()      the sheet's height in px as the drag starts
//   enabled()     false: this is not a sheet now (a drawer that is shut, a card laid out as a dialog)
//   skip(target)  true for a control in the header that keeps its own press (Stop TX, the close button)
//   move(dy)      the finger is dy px below where it went down, 0 or more
//   end(close)    it was let go: close, or go back
// A mouse is left alone: it has the close button, and a press that moves must stay a click there.
var SheetDrag = (function () {
'use strict';

var START_PX = 6;          // less than this is a tap that wobbled
var CLOSE_PART = 1 / 3;    // let go this far down the sheet's height: it closes
var CLOSE_MAX_PX = 160;    // or this far, on a tall sheet
var FLICK_PX_MS = 0.5;     // or moving down this fast, having gone FLICK_MIN_PX
var FLICK_MIN_PX = 24;

// Whether a drag let go dy px down a sheet of `height` px, moving `velocity` px/ms downward, closes it. Pure.
function closes(dy, height, velocity) {
  if (!(dy > 0)) return false;
  if (dy >= Math.min(CLOSE_MAX_PX, height * CLOSE_PART)) return true;
  return dy >= FLICK_MIN_PX && velocity >= FLICK_PX_MS;
}

function attach(handle, opts) {
  var drag = null;   // {id, y0, height, on, dy, marks: [[t, y]]}
  function stop(ev, cancelled) {
    if (!drag || ev.pointerId !== drag.id) return;
    var d = drag;
    drag = null;
    if (!d.on) return;
    var first = d.marks[0], last = d.marks[d.marks.length - 1];
    var v = last[0] > first[0] ? (last[1] - first[1]) / (last[0] - first[0]) : 0;
    // The press that follows a drag is not a tap on the header.
    var eat = function (e) { e.stopPropagation(); e.preventDefault(); };
    handle.addEventListener('click', eat, true);
    setTimeout(function () { handle.removeEventListener('click', eat, true); }, 350);
    opts.end(!cancelled && closes(d.dy, d.height, v));
  }
  handle.addEventListener('pointerdown', function (ev) {
    if (drag || ev.pointerType === 'mouse' || !ev.isPrimary) return;
    if (opts.enabled && !opts.enabled()) return;
    if (opts.skip && opts.skip(ev.target)) return;
    drag = { id: ev.pointerId, y0: ev.clientY, height: opts.height(), on: false, dy: 0, marks: [[ev.timeStamp, ev.clientY]] };
  });
  handle.addEventListener('pointermove', function (ev) {
    if (!drag || ev.pointerId !== drag.id) return;
    var dy = ev.clientY - drag.y0;
    if (!drag.on) {
      if (dy < START_PX) return;
      drag.on = true;
      try { handle.setPointerCapture(ev.pointerId); } catch (e) { /* the pointer is gone: its up will not come */ }
    }
    drag.dy = Math.max(0, dy);
    // The speed at letting go is over the last 100 ms of the drag, not all of it.
    drag.marks.push([ev.timeStamp, ev.clientY]);
    while (drag.marks.length > 2 && ev.timeStamp - drag.marks[0][0] > 100) drag.marks.shift();
    opts.move(drag.dy);
  });
  handle.addEventListener('pointerup', function (ev) { stop(ev, false); });
  handle.addEventListener('pointercancel', function (ev) { stop(ev, true); });
}

return { attach: attach, closes: closes };
})();
