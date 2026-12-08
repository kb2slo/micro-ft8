// Small helpers app.html's script and its area files share (docs/architecture/webapp.md, Build: The script by
// area): escaping, durations and ages, UTC times and the day file's name, frequencies, reports, and the grid
// and great-circle maths. Plain functions, like
// bands.js's: none reads the page or a global of app.html's, so a node test loads the file whole.
// callinfo.js keeps copies of its own of some of these.

function esc(s) {
  return String(s == null ? '' : s).replace(/[&<>"]/g, function (c) {
    return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c];
  });
}

function fmtHzMHz(hz) { return (hz / 1e6).toFixed(4).replace(/0+$/, '').replace(/\.$/, '.0'); }

// "14:02:45z", or "14:02:52.5z" for an FT4 period that starts on the half second.
function fmtUtcSecs(ms) {
  var d = new Date(ms), pad = function (v) { return String(v).padStart(2, '0'); };
  var tenth = Math.round(d.getUTCMilliseconds() / 100);
  return pad(d.getUTCHours()) + ':' + pad(d.getUTCMinutes()) + ':' + pad(d.getUTCSeconds()) +
    (tenth ? '.' + tenth : '') + 'z';
}

// Coarse human duration -- the two largest non-zero units (days/hours,
// hours/minutes, minutes/seconds, or bare seconds). Shared shape for any
// "how long" readout; fmtAgo below is the only caller today. Seconds drop
// out past the 5-minute mark -- below that, a ticking "3m 45s" is the point
// (a QSO or decode that just happened); above it, the second digit is noise
// nobody reads and just churns the DOM on every refresh.
function fmtDuration(totalSeconds) {
  var s = Math.max(0, Math.floor(totalSeconds));
  var d = Math.floor(s / 86400); s -= d * 86400;
  var h = Math.floor(s / 3600); s -= h * 3600;
  var m = Math.floor(s / 60); s -= m * 60;
  if (d > 0) return d + 'd ' + h + 'h';
  if (h > 0) return h + 'h ' + m + 'm';
  if (m > 0) return totalSeconds > 300 ? m + 'm' : m + 'm ' + s + 's';
  return s + 's';
}

// Relative "how long ago" for a timestamp. Recomputed at render time and
// again on every tick() while its view is on screen (refreshVisibleAgo(),
// app.html) so it keeps counting up instead of freezing at whatever it read
// when the row last rendered.
function fmtAgo(ts) {
  var secs = (Date.now() - ts) / 1000;
  return secs < 1 ? 'just now' : fmtDuration(secs) + ' ago';
}

// NOAA's time_tag, POTA's spotTime and SOTA's timeStamp are UTC with no offset, and only SOTA's carries a
// trailing Z. Date.parse() reads an offset-less string as local time, so each goes through this.
function parseUtcIso(s) {
  if (!s) return NaN;
  return Date.parse(/Z$/.test(s) ? s : s + 'Z');
}

function utcDayFile() {
  var t = new Date();
  return t.getUTCFullYear() + String(t.getUTCMonth() + 1).padStart(2, '0') +
         String(t.getUTCDate()).padStart(2, '0') + '.adi';
}

function fmtRst(v) {
  return (v === -99 || v == null) ? '—' : (v > 0 ? '+' + v : String(v));
}

// Maidenhead -> lat/lon (center of the square), then great-circle distance
// and initial bearing. Standard formulas, no external data -- unlike a
// callsign->DXCC lookup, a grid square's own characters already encode its
// position exactly, so this needs nothing beyond the two grids on the row.
function gridToLatLon(grid) {
  if (!grid || grid.length < 4) return null;
  var g = grid.toUpperCase();
  var A = 'A'.charCodeAt(0), Z0 = '0'.charCodeAt(0);
  var fl = g.charCodeAt(0) - A, fu = g.charCodeAt(1) - A;
  var sl = g.charCodeAt(2) - Z0, su = g.charCodeAt(3) - Z0;
  if (fl < 0 || fl > 17 || fu < 0 || fu > 17 || sl < 0 || sl > 9 || su < 0 || su > 9) return null;
  var lon = fl * 20 - 180 + sl * 2;
  var lat = fu * 10 - 90 + su * 1;
  if (g.length >= 6) {
    var tl = g.charCodeAt(4) - A, tu = g.charCodeAt(5) - A;
    if (tl >= 0 && tl <= 23 && tu >= 0 && tu <= 23) {
      lon += tl * (2 / 24) + (2 / 24) / 2;
      lat += tu * (1 / 24) + (1 / 24) / 2;
      return { lat: lat, lon: lon };
    }
  }
  lon += 1;   // center of the 4-char (2 deg lon x 1 deg lat) square
  lat += 0.5;
  return { lat: lat, lon: lon };
}

// The square's extent, where gridToLatLon() gives its centre: a 4-character square is about 15 times the area
// of a 6-character one, so the map frames each by its own size (map_ui.js, frameGrid()).
function gridToBBox(grid) {
  if (!grid || grid.length < 4) return null;
  var g = grid.toUpperCase();
  var A = 'A'.charCodeAt(0), Z0 = '0'.charCodeAt(0);
  var fl = g.charCodeAt(0) - A, fu = g.charCodeAt(1) - A;
  var sl = g.charCodeAt(2) - Z0, su = g.charCodeAt(3) - Z0;
  if (fl < 0 || fl > 17 || fu < 0 || fu > 17 || sl < 0 || sl > 9 || su < 0 || su > 9) return null;
  var lonMin = fl * 20 - 180 + sl * 2, latMin = fu * 10 - 90 + su * 1;
  var lonSpan = 2, latSpan = 1;
  if (g.length >= 6) {
    var tl = g.charCodeAt(4) - A, tu = g.charCodeAt(5) - A;
    if (tl >= 0 && tl <= 23 && tu >= 0 && tu <= 23) {
      lonMin += tl * (2 / 24);
      latMin += tu * (1 / 24);
      lonSpan = 2 / 24;
      latSpan = 1 / 24;
    }
  }
  return { lonMin: lonMin, lonMax: lonMin + lonSpan, latMin: latMin, latMax: latMin + latSpan };
}

// Inverse of gridToLatLon() -- a real lat/lon (from GPS, operator-requested
// 2026-09-23) to a
// full 6-character Maidenhead locator. 6, not 4: GPS is far more precise
// than even a 6-character square (~9 km) needs, so there's no reason to
// throw resolution away. Lowercase subsquare letters, the same convention
// every grid string already flowing through this app uses.
function latLonToGrid(lat, lon) {
  var lonShift = ((lon + 180) % 360 + 360) % 360;
  var latShift = lat + 90;
  var fieldLon = Math.floor(lonShift / 20), fieldLat = Math.floor(latShift / 10);
  var sqLon = Math.floor((lonShift - fieldLon * 20) / 2), sqLat = Math.floor((latShift - fieldLat * 10) / 1);
  var subLon = Math.floor((lonShift - fieldLon * 20 - sqLon * 2) / (2 / 24));
  var subLat = Math.floor((latShift - fieldLat * 10 - sqLat * 1) / (1 / 24));
  return String.fromCharCode(65 + fieldLon) + String.fromCharCode(65 + fieldLat) +
    String(sqLon) + String(sqLat) +
    String.fromCharCode(97 + subLon) + String.fromCharCode(97 + subLat);
}

function toRad(d) { return d * Math.PI / 180; }

function greatCircle(a, b) {
  var R = 6371; // km
  var dLat = toRad(b.lat - a.lat), dLon = toRad(b.lon - a.lon);
  var la1 = toRad(a.lat), la2 = toRad(b.lat);
  var h = Math.sin(dLat / 2) ** 2 + Math.cos(la1) * Math.cos(la2) * Math.sin(dLon / 2) ** 2;
  var km = R * 2 * Math.atan2(Math.sqrt(h), Math.sqrt(1 - h));
  var y = Math.sin(dLon) * Math.cos(la2);
  var x = Math.cos(la1) * Math.sin(la2) - Math.sin(la1) * Math.cos(la2) * Math.cos(dLon);
  var bearing = (Math.atan2(y, x) * 180 / Math.PI + 360) % 360;
  return { km: km, bearing: bearing };
}
