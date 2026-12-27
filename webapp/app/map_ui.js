// The Map tab (docs/architecture/webapp.md, The map): a map filling the tab, with independent layers (QSOs,
// decodes, POTA/SOTA spots and places, PSKReporter) over the bundled vector basemap. An area file as the others
// are (Build: The script by area), with one difference: app.html does not load it with the page. page.js's
// mapShown() adds its <script> the first time the tab is opened, then calls init() once and shown() each time
// the tab is shown, so a session that never opens the map never fetches this file or the basemap.
//
// It reads the page's globals (lastCfg, currentView, themePref, showCallInfo(), fmtKmBearing() and the helpers
// in helpers.js and bands.js) when called, never while loading. The theme, the callsign-grid cache and
// PSKReporter's stored spots are the page's own, so a grid learned from a decode or a spot heard while Operate
// was showing is on the map when it opens.
var MapUi = (function () {
'use strict';

var CALLSIGN_GRID_CACHE_KEY = 'microft8_callsign_grids_v1';
function loadCallsignGridCache() {
  try {
    var raw = localStorage.getItem(CALLSIGN_GRID_CACHE_KEY);
    return raw ? (JSON.parse(raw) || {}) : {};
  } catch (e) { return {}; }
}
// An entry is {grid, ts} (CallInfo.learnGrid(), op_cues.js's learnCallsignGrid()).
function cacheGridOf(entry) {
  return entry ? (typeof entry === 'string' ? entry : (entry.grid || '')) : '';
}
function cacheTsOf(entry) {
  return (entry && typeof entry === 'object' && entry.ts) ? entry.ts : null;
}

// A spot's band against the station's active bands (active_bands; none set means every band).
function activeBandFilter() {
  var parsed = parseActiveBands(lastCfg.active_bands);
  return function (band) { return !parsed.any || !!parsed.want[band.n]; };
}

// ===================== basemap =====================
var LOG_MAP_LAND_URL = 'ne_110m_land.json';
// The islands the 110m land leaves out, from Natural Earth's 1:50m land (webapp/tools/map_islands.py, which says
// what is taken): the 110m draws almost no island, so a station in the Canaries, Bermuda or Guam was a dot on open
// water (maintainer, 2026-12-26). Shapes only, drawn as land with the land; without the file the map is the 110m's.
var LOG_MAP_ISLANDS_URL = 'ne_50m_islands.json';
// An island under this many pixels across is not drawn, nor one outside the view: their points are three times the
// land's, and drawn whole they made a redraw four times as long (measured 2026-12-26, a phone's screen, the
// processor slowed four times: 233 ms against 55).
var LOG_MAP_ISLAND_MIN_PX = 2;
var LOG_MAP_COUNTRIES_URL = 'ne_110m_countries.json';
var LOG_MAP_US_STATES_URL = 'ne_110m_us_states.json';
// World's 24 largest lakes (Natural Earth ne_110m_lakes, same source/tier
// as the other three), including all 5 Great Lakes -- found missing
// 2026-09-22: neither the land layer nor the US-states layer carves lakes
// out at all (checked directly: only 1 of 127 land polygons has a hole,
// and Michigan is a single un-split Polygon), so without this layer the
// Great Lakes render as solid "land" color, making the real state borders
// that correctly trace their shoreline (Michigan, Ohio, New York, ...)
// look like they're cutting across nothing rather than around a lake.
// Drawn last, on top of land and every border, filled the same color as
// ocean -- a lake is exactly the same "not land" as the ocean is, just
// landlocked. Bundled like the rest of the basemap: geometry only, no
// properties (matching land.json's own "nothing but the shape" stripping;
// this data isn't used for anything but visual fill) -- 8,489 B for all 24.
var LOG_MAP_LAKES_URL = 'ne_110m_lakes.json';
// World's ~243 largest cities/capitals (Natural Earth ne_110m_populated_places,
// same public-domain source and 110m tier as the other three bundle files),
// stripped to name/rank/coordinates -- raw file is 654,324 B carrying ~130
// columns per city (population back to 1950, Wikidata IDs, name in a dozen
// languages...); stripped, this is 28,524 B. Bundled rather than fetched at
// runtime (operator-decided 2026-09-22) -- cheap enough that there was no
// real reason to make it depend on connectivity.
var LOG_MAP_PLACES_URL = 'ne_110m_places.json';
// Finer tier (7,342 places worldwide, ne_10m_populated_places, same stripping
// -- 867,595 B) fetched lazily, once, only once the operator has actually
// zoomed in far enough to want more than the bundled 243 -- never bundled,
// this is exactly the "more detail at runtime, if connected" case discussed
// 2026-09-22. Not same-origin: the app runs from the sidekick's own
// non-secure `http://micro-ft8.local` (docs/architecture/webapp.md (A non-secure origin)), so this has to come
// from somewhere that IS reachable, not from the bundle -- served from
// `micro-ft8.kalikstein.com` (our own site) rather than the vendor's raw
// GitHub content, so it comes with our own CORS header
// (`Access-Control-Allow-Origin: *`, which webapp/_headers sets on every
// static file) and Cloudflare's own asset caching, instead of depending on a
// third party's.
var LOG_MAP_PLACES_FINE_URL = 'https://micro-ft8.kalikstein.com/data/ne_10m_places.json';
var LOG_MAP_PLACES_FINE_ZOOM_MIN = 6; // comfortably before the bundled tier's own rank range (0-8) is exhausted at zoom 9, so the handoff feels smooth rather than a visible gap
var logMapIslands = [], logMapIslandsDrawn = 0;   // [{ rings, span, lon, lat }]: its longer side in degrees, and its middle
var logMapGeo = null, logMapCountriesGeo = null, logMapUsStatesGeo = null, logMapLakesGeo = null;
var logMapPlaces = [];         // [{name, rank, lat, lon}], flattened from the raw GeoJSON at load time
var logMapPlacesFine = null;   // same shape, only set once the finer tier has actually loaded
var logMapPlacesFineLoadState = 'idle'; // 'idle' | 'loading' | 'done' | 'error'
var logMapCountryLabels = [];  // [{name, lat, lon}], computed once when logMapCountriesGeo loads
var logMapCountryBBoxes = [];  // [{programPrefix, name, lonMin, lonMax, latMin, latMax}], same timing -- feeds the POI fetch trigger below
var logMapStateLabels = [];    // same, for logMapUsStatesGeo

var LOG_MAP_PALETTE = {
  light: { ocean: '#ffffff', land: '#ffffff', coast: '#000000', countryBorder: 'rgba(0,0,0,.55)', stateBorder: 'rgba(0,0,0,.3)', grid: 'rgba(0,0,0,.15)', gridLabel: 'rgba(0,0,0,.4)', path: 'rgba(0,0,0,.35)', own: '#ea580c', qso: '#1d4ed8', decode: '#7c3aed', spot: '#059669', psk: '#be185d', pskPath: 'rgba(190,24,93,.35)', queue: '#0e7490', queuePath: 'rgba(14,116,144,.6)', place: 'rgba(0,0,0,.55)', terminator: '#ca8a04' },
  dark: { ocean: '#000000', land: '#000000', coast: '#ffffff', countryBorder: 'rgba(255,255,255,.55)', stateBorder: 'rgba(255,255,255,.3)', grid: 'rgba(255,255,255,.15)', gridLabel: 'rgba(255,255,255,.4)', path: 'rgba(255,255,255,.35)', own: '#fb923c', qso: '#7aa2f7', decode: '#c4b5fd', spot: '#34d399', psk: '#f472b6', pskPath: 'rgba(244,114,182,.4)', queue: '#22d3ee', queuePath: 'rgba(34,211,238,.6)', place: 'rgba(255,255,255,.55)', terminator: '#fbbf24' }
};
function logMapDarkMode() {
  if (themePref === 'dark') return true;
  if (themePref === 'light') return false;
  return !!(window.matchMedia && window.matchMedia('(prefers-color-scheme: dark)').matches);
}
function logMapPalette() {
  return logMapDarkMode() ? LOG_MAP_PALETTE.dark : LOG_MAP_PALETTE.light;
}

// The app's own files, which the build names by their content (docs/architecture/webapp.md, Build): the
// browser's copy is used when it has one, so no `cache: 'no-store'` here.
async function fetchLogMapLayer(url) {
  try {
    var r = await fetch(url);
    if (!r.ok) throw new Error('HTTP ' + r.status);
    return await r.json();
  } catch (e) { return null; }
}
// Shoelace formula (signed area + centroid) over a single ring, treating
// lon/lat as flat x/y -- exactly what this map's equirectangular projection
// already does for everything else, so this is no more an approximation
// than the rest of the renderer, and plenty accurate for placing a text
// label (not used for anything geometric). Degenerate rings (near-zero
// area -- a sliver or a single repeated point) fall back to a plain vertex
// average rather than dividing by ~zero.
function ringCentroid(ring) {
  var a = 0, cx = 0, cy = 0;
  for (var i = 0; i < ring.length - 1; i++) {
    var x0 = ring[i][0], y0 = ring[i][1], x1 = ring[i + 1][0], y1 = ring[i + 1][1];
    var cross = x0 * y1 - x1 * y0;
    a += cross;
    cx += (x0 + x1) * cross;
    cy += (y0 + y1) * cross;
  }
  a *= 0.5;
  if (Math.abs(a) < 1e-9) {
    var sx = 0, sy = 0;
    ring.forEach(function (p) { sx += p[0]; sy += p[1]; });
    return { lon: sx / ring.length, lat: sy / ring.length, area: 0 };
  }
  return { lon: cx / (6 * a), lat: cy / (6 * a), area: Math.abs(a) };
}
// A feature's label point: the centroid of its single *largest* piece by
// area (exterior ring only -- a lake-sized hole is too small to matter for
// label placement, same "exterior ring only" simplification the land layer
// itself relies on). Largest, not first, matters for a MultiPolygon country
// or state (Hawaii, an island nation) -- otherwise whichever piece happens
// to be listed first in the data could put the label somewhere the
// mainland isn't.
function featureLabelPoint(feature) {
  var best = null;
  var polys = feature.geometry.type === 'Polygon' ? [feature.geometry.coordinates] : feature.geometry.coordinates;
  polys.forEach(function (poly) {
    var c = ringCentroid(poly[0]);
    if (!best || c.area > best.area) best = c;
  });
  return best;
}
function computeLabelPoints(geo) {
  if (!geo) return [];
  return geo.features.map(function (f) {
    var c = featureLabelPoint(f);
    // area carried through for drawLogMapPlaces()'s own collision-priority
    // ordering below -- a bigger region's name outranks a smaller one it
    // happens to overlap, same reasoning cities use their own rank for.
    return c ? { name: f.properties.name, lat: c.lat, lon: c.lon, area: c.area } : null;
  }).filter(Boolean);
}

// Bbox over every vertex (Polygon or MultiPolygon, via the same
// forEachRing() the border-drawing and terminator code already relies on)
// -- used only for the POI viewport-overlap check below, which tolerates a
// generous rectangle around a country's real (often non-rectangular) shape
// fine, since the cost of a false-positive overlap is one extra fetch, not
// a rendering error. Latitude is a plain min/max (never wraps); longitude
// is not a plain min/max -- a country that crosses the antimeridian
// (Russia, Fiji, ...) has its westernmost and easternmost points both near
// +-180, so naive min/max spans the entire globe (-180..180) instead of the
// narrow slice the country actually occupies, matching every view
// unconditionally (found live 2026-09-22: Russia's own program fetched for
// a view centered on Texas). Fixed with the standard trick for a circular
// domain: sort every vertex's longitude, find the largest *circular* gap
// between consecutive ones, and treat that gap as the country's own
// "outside" -- the bbox is everything else. Free for the ordinary
// non-crossing case (the largest gap is then just outside the plain
// min/max, giving the identical answer) and correct for the crossing case,
// where `wraps` (lonMin > lonMax) signals to bboxesOverlap() below that
// this box's real span goes *through* +-180 rather than in a straight line
// from lonMin to lonMax.
function featureBBox(geometry) {
  var lons = [], latMin = Infinity, latMax = -Infinity;
  forEachRing(geometry, function (ring) {
    ring.forEach(function (pt) {
      lons.push(pt[0]);
      if (pt[1] < latMin) latMin = pt[1];
      if (pt[1] > latMax) latMax = pt[1];
    });
  });
  lons.sort(function (a, b) { return a - b; });
  var maxGap = -1, gapAt = 0;
  for (var i = 0; i < lons.length; i++) {
    var gap = i + 1 < lons.length ? lons[i + 1] - lons[i] : (lons[0] + 360) - lons[i];
    if (gap > maxGap) { maxGap = gap; gapAt = i; }
  }
  var lonMin = lons[(gapAt + 1) % lons.length];
  var lonMax = lons[gapAt];
  return { lonMin: lonMin, lonMax: lonMax, latMin: latMin, latMax: latMax, wraps: lonMin > lonMax };
}
function computeCountryBBoxes(geo) {
  if (!geo) return [];
  return geo.features.map(function (f) {
    var b = featureBBox(f.geometry);
    b.programPrefix = CallInfo.countryCode(f.properties) || null;
    b.name = f.properties.name;
    return b;
  });
}

// The islands file as the map draws it: each island's rings and how many degrees across it is.
function islandShapes(geo) {
  return !geo ? [] : geo.features.map(function (f) {
    var ring = f.geometry.coordinates[0], x0 = 180, x1 = -180, y0 = 90, y1 = -90;
    ring.forEach(function (pt) {
      if (pt[0] < x0) x0 = pt[0];
      if (pt[0] > x1) x1 = pt[0];
      if (pt[1] < y0) y0 = pt[1];
      if (pt[1] > y1) y1 = pt[1];
    });
    return { rings: f.geometry.coordinates, span: Math.max(x1 - x0, y1 - y0), lon: (x0 + x1) / 2, lat: (y0 + y1) / 2 };
  });
}
// Those worth drawing at `scale`, in pixels a degree.
function islandsAtScale(islands, scale) {
  return islands.filter(function (s) { return s.span * scale >= LOG_MAP_ISLAND_MIN_PX; });
}
async function loadLogMapBasemap() {
  var note = document.getElementById('mapNote');
  note.textContent = 'loading basemap…';
  var results = await Promise.all([
    fetchLogMapLayer(LOG_MAP_LAND_URL),
    fetchLogMapLayer(LOG_MAP_COUNTRIES_URL),
    fetchLogMapLayer(LOG_MAP_US_STATES_URL),
    fetchLogMapLayer(LOG_MAP_PLACES_URL),
    fetchLogMapLayer(LOG_MAP_LAKES_URL),
    fetchLogMapLayer(LOG_MAP_ISLANDS_URL)
  ]);
  logMapGeo = results[0];
  logMapCountriesGeo = results[1];
  logMapUsStatesGeo = results[2];
  var placesGeo = results[3];
  logMapIslands = islandShapes(results[5]);
  logMapLakesGeo = results[4]; // optional overlay -- absence just means no lake fill, same as country/state borders' own degrade
  logMapPlaces = placesGeo ? placesGeo.features.map(function (f) {
    return { name: f.properties.name, rank: f.properties.rank, lon: f.geometry.coordinates[0], lat: f.geometry.coordinates[1] };
  }) : [];
  logMapCountryLabels = computeLabelPoints(logMapCountriesGeo);
  logMapCountryBBoxes = computeCountryBBoxes(logMapCountriesGeo);
  logMapStateLabels = computeLabelPoints(logMapUsStatesGeo);
  if (!logMapGeo) {
    note.textContent = 'basemap unavailable';
    return;
  }
  renderLogMap();
}

// force-cache (not no-store, unlike the map's other fetches off this origin): this
// file never changes without a new URL, so once the browser has it, prefer
// serving that copy over re-fetching -- this is the runtime-caching benefit
// LOG_MAP_PLACES_FINE_URL's own comment describes finally paying off.
async function loadLogMapPlacesFine() {
  if (logMapPlacesFineLoadState !== 'idle') return;
  logMapPlacesFineLoadState = 'loading';
  try {
    var r = await fetch(LOG_MAP_PLACES_FINE_URL, { cache: 'force-cache' });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    var geo = await r.json();
    logMapPlacesFine = geo.features.map(function (f) {
      return { name: f.properties.name, rank: f.properties.rank, lon: f.geometry.coordinates[0], lat: f.geometry.coordinates[1] };
    });
    logMapPlacesFineLoadState = 'done';
  } catch (e) {
    logMapPlacesFineLoadState = 'error'; // offline, or the operator's phone has no real internet on this join -- the bundled 243 keep working regardless, degrading visibly rather than blocking anything
  }
  renderLogMap();
}

var logMapCenterLon = 0, logMapCenterLat = 0, logMapCenterSet = false;
var logMapZoom = 1, logMapBaseScale = 1;
// Ceiling reintroduced at 150, operator-requested 2026-09-22, after a
// previous round removed it entirely (see git history on this line for that
// trail -- 16 -> 19 -> 24 -> 50 -> 75 -> none -> 150). There's still no
// rendering reason for a cap (hand-rolled vector canvas, not a tile
// pyramid), so 150 is purely a settled operator preference, not a technical
// limit -- every zoom-gated threshold below (state borders, grid squares,
// POI labels, ...) is an absolute logMapZoom value, unaffected by where the
// ceiling sits.
var LOG_MAP_MAX_ZOOM = 150;
var LOG_MAP_TAP_ZOOM_MIN = 4;
var LOG_MAP_LABEL_TAP_PAD_PX = 8;
var logMapPins = []; // rebuilt every render; hit-tested on tap -- {x,y,call,grid,lat,lon,source,...}

function computeLogMapBaseScale(w, h) { return Math.max(w / 360, h / 180); }
// logMapZoom is a *linear* multiplier here, not the doubling-per-level
// scheme a typical slippy map (Leaflet/Google/Mapbox) uses -- scale is
// directly proportional to logMapZoom, so going from e.g. 16 to 24 is only
// 1.5x more scale, not the ~256x a slippy map's zoom 16 -> 24 would be.
// Found live 2026-09-22 after raising a (since-removed) zoom cap several
// times in small steps that each read as "no different" on a real phone --
// the numbers were real, just small next to what the operator's mental
// model expected a "zoom level" to mean.
function logMapScale() { return logMapBaseScale * logMapZoom; }
function projectPoint(lon, lat, lonOffset, w, h) {
  var s = logMapScale();
  return { x: w / 2 + (lon + lonOffset - logMapCenterLon) * s, y: h / 2 - (lat - logMapCenterLat) * s };
}
function projectLonLat(lon, lat, w, h) { return projectPoint(lon, lat, 0, w, h); }
function unprojectXY(x, y, w, h) {
  var s = logMapScale();
  return { lon: logMapCenterLon + (x - w / 2) / s, lat: logMapCenterLat - (y - h / 2) / s };
}
// logMapCenterLat is no longer clamped at the poles (operator-requested
// 2026-09-22: "spin it around north and south the same way as east and
// west") -- it's wrapped into a bounded range purely to avoid unbounded
// float drift over a long session, the same reasoning LOG_MAP_WRAP_OFFSETS
// already applies to longitude, and by an exact multiple of 360 so the
// wrap can never change which vertical band a given pan position means
// (see computeVerticalBands()'s own comment for what "band" means here).
// The furthest out: the whole world across the canvas. Zoom 1 fills the canvas both ways
// (computeLogMapBaseScale()), which on a phone held upright is its height, a third of the world across; a
// canvas wider than 2:1 already shows it all at 1.
function logMapMinZoom(w, h) { return Math.min(1, (w / 360) / computeLogMapBaseScale(w, h)); }
function clampLogMapView(w, h) {
  logMapZoom = Math.max(logMapMinZoom(w, h), Math.min(LOG_MAP_MAX_ZOOM, logMapZoom));
  logMapCenterLat = ((logMapCenterLat + 360) % 720 + 720) % 720 - 360;
  logMapCenterLon = ((logMapCenterLon + 180) % 360 + 360) % 360 - 180;
}
function logMapZoomAt(clientX, clientY, newZoom) {
  var canvas = document.getElementById('mapCanvas');
  var rect = canvas.getBoundingClientRect();
  var x = clientX - rect.left, y = clientY - rect.top;
  var w = canvas.clientWidth, h = canvas.clientHeight;
  var before = unprojectXY(x, y, w, h);
  logMapZoom = newZoom;
  clampLogMapView(w, h);
  var after = projectLonLat(before.lon, before.lat, w, h);
  var s = logMapScale();
  logMapCenterLon += (after.x - x) / s;
  logMapCenterLat -= (after.y - y) / s;
  clampLogMapView(w, h);
}

var LOG_MAP_WRAP_OFFSETS = [-360, 0, 360];

// ---- vertical (pole-crossing) wraparound, operator-requested 2026-09-22 ----
// Longitude is a true cylinder: sliding the whole map sideways by exactly
// 360 degrees reproduces it identically, which is all LOG_MAP_WRAP_OFFSETS
// above has ever needed to do. Latitude is not a cylinder -- the poles are
// singular points, not a seam -- so continuing to pan past +-90 doesn't
// wrap back to the opposite pole, it goes *over* the pole and comes down
// the far side of the globe, 180 degrees around in longitude. That's a
// reflection, not a translation: true latitude, as a function of the pan
// position, is a triangle wave (up from -90 to 90, back down to -90, back
// up, ...), not a straight line past +-90.
//
// A "vertical band" is one on-screen copy of the world. `mirror: false` is
// the ordinary, never-crossed-a-pole orientation (`shift` is which 360-wide
// cycle of logMapCenterLat's own now-unbounded scale this copy sits in --
// see clampLogMapView's own comment); `mirror: true` is the pole-crossed
// orientation, where a feature's true latitude has to be *subtracted* from
// `shift` rather than added (going further "up" on screen now means going
// further *down* in true latitude, away from the pole just crossed), always
// paired with a 180 degree longitude flip. bandLat()/bandLon() apply
// whichever transform a given band calls for; every draw function below
// takes the current `bands` array (computed once per render by
// computeVerticalBands(), not per point -- true latitudes from this app's
// own data are always already in [-90,90], far smaller than the 360-degree
// period, so which band a point belongs to is a property of the *view*, not
// of the individual point) and loops it the same way it already loops
// LOG_MAP_WRAP_OFFSETS.
function bandLat(band, trueLat) {
  return band.mirror ? (band.shift - trueLat) : (trueLat + band.shift);
}
function bandLon(band, trueLon) {
  return trueLon + band.lonShift;
}
function bandProject(band, lat, lon, lonOffset, w, h) {
  return projectPoint(bandLon(band, lon), bandLat(band, lat), lonOffset, w, h);
}
// Every point this map ever draws or hit-tests funnels through here for the
// (band, lonOffset) pairs to try -- usually just 3 (the primary band alone,
// same as before pole-crossing existed at all); only when the current
// pan/zoom actually reaches a pole does a second band's worth of passes get
// added, so ordinary mid-latitude viewing costs exactly what it always did.
function forEachBandOffset(bands, cb) {
  bands.forEach(function (band) {
    LOG_MAP_WRAP_OFFSETS.forEach(function (lonOffset) { cb(band, lonOffset); });
  });
}
// The primary band (`mirror:false`) is always included. FamilyB(k) -- the
// mirrored band reached by crossing the north pole at the *top* of the
// primary band's own cycle, or the south pole at its *bottom* -- spans
// unrolled t in [90+360k, 270+360k] (derived from bandLat: t = shift -
// trueLat with shift = 180+360k, trueLat in [-90,90]). It's only worth a
// whole extra set of draw passes when that span actually overlaps the
// visible window; a 0.5 degree margin keeps the two bands from both being
// included over an infinitesimal, invisible sliver exactly at a pole
// (which is otherwise the common case at the default zoomed-all-the-way-out
// view, where the visible span reaches from pole to pole exactly).
function computeVerticalBands(halfHDeg) {
  var k0 = Math.round(logMapCenterLat / 360);
  var bands = [{ shift: 360 * k0, mirror: false, lonShift: 0 }];
  var loT = logMapCenterLat - halfHDeg, hiT = logMapCenterLat + halfHDeg;
  // Zoomed out past 1 (logMapMinZoom()) an upright phone shows more than one turn top to bottom, so the
  // bands are every one the window reaches, not only the primary's two neighbours.
  for (var k = Math.floor((loT - 270) / 360); k <= Math.ceil((hiT + 90) / 360); k++) {
    if (k !== k0 && -90 + 360 * k < hiT - 0.5 && 90 + 360 * k > loT + 0.5) {
      bands.push({ shift: 360 * k, mirror: false, lonShift: 0 });
    }
    if (90 + 360 * k < hiT - 0.5 && 270 + 360 * k > loT + 0.5) {
      bands.push({ shift: 180 + 360 * k, mirror: true, lonShift: 180 });
    }
  }
  return bands;
}

function drawLogMapBasemap(ctx, w, h, bands) {
  var pal = logMapPalette();
  ctx.fillStyle = pal.ocean;
  ctx.fillRect(0, 0, w, h);
  ctx.fillStyle = pal.land;
  ctx.strokeStyle = pal.coast;
  ctx.lineWidth = 1;
  var scale = logMapScale(), islands = islandsAtScale(logMapIslands, scale);
  logMapIslandsDrawn = 0;
  forEachBandOffset(bands, function (band, lonOffset) {
    ctx.beginPath();
    var trace = function (ring) {
      ring.forEach(function (pt, i) {
        var p = bandProject(band, pt[1], pt[0], lonOffset, w, h);
        if (i === 0) ctx.moveTo(p.x, p.y); else ctx.lineTo(p.x, p.y);
      });
      ctx.closePath();
    };
    logMapGeo.features.forEach(function (f) { f.geometry.coordinates.forEach(trace); });
    islands.forEach(function (s) {
      // Its middle within its own size of the view: this pass of the map shows it.
      var p = bandProject(band, s.lat, s.lon, lonOffset, w, h), r = s.span * scale;
      if (p.x < -r || p.x > w + r || p.y < -r || p.y > h + r) return;
      logMapIslandsDrawn++;
      s.rings.forEach(trace);
    });
    ctx.fill();
    if (pal.coast) ctx.stroke();
  });
}
function forEachRing(geometry, cb) {
  if (geometry.type === 'Polygon') {
    geometry.coordinates.forEach(cb);
  } else if (geometry.type === 'MultiPolygon') {
    geometry.coordinates.forEach(function (poly) { poly.forEach(cb); });
  }
}
function drawLogMapBorders(ctx, w, h, geo, color, bands) {
  if (!geo) return;
  ctx.strokeStyle = color;
  ctx.lineWidth = 1;
  forEachBandOffset(bands, function (band, lonOffset) {
    ctx.beginPath();
    geo.features.forEach(function (f) {
      forEachRing(f.geometry, function (ring) {
        ring.forEach(function (pt, i) {
          var p = bandProject(band, pt[1], pt[0], lonOffset, w, h);
          if (i === 0) ctx.moveTo(p.x, p.y); else ctx.lineTo(p.x, p.y);
        });
        ctx.closePath();
      });
    });
    ctx.stroke();
  });
}
var LOG_MAP_STATE_BORDER_ZOOM_MIN = 2;

// Filled the same color as ocean (a lake is "not land," same as the ocean
// is, just landlocked) and stroked like land's own coastline -- same
// treatment drawLogMapBasemap() gives the coastline, so a lake shore reads
// as the same kind of line as a real coastline rather than a different one.
// Drawn *after* every border above, deliberately: it should cut cleanly
// through both the land fill and any border-line artifact that happens to
// cross open water, not sit underneath them.
function drawLogMapLakes(ctx, w, h, bands) {
  if (!logMapLakesGeo) return;
  var pal = logMapPalette();
  ctx.fillStyle = pal.ocean;
  ctx.strokeStyle = pal.coast;
  ctx.lineWidth = 1;
  forEachBandOffset(bands, function (band, lonOffset) {
    ctx.beginPath();
    logMapLakesGeo.features.forEach(function (f) {
      forEachRing(f.geometry, function (ring) {
        ring.forEach(function (pt, i) {
          var p = bandProject(band, pt[1], pt[0], lonOffset, w, h);
          if (i === 0) ctx.moveTo(p.x, p.y); else ctx.lineTo(p.x, p.y);
        });
        ctx.closePath();
      });
    });
    ctx.fill();
    if (pal.coast) ctx.stroke();
  });
}

// ---- Places: country/US-state/city name labels, operator-requested
// 2026-09-22 ("if you're online [or, as scoped, bundled] I'd like to see
// city, state, etc. metadata on the map as I zoom in"). Country and state
// names cost nothing new to fetch -- ne_110m_countries.json/
// ne_110m_us_states.json already carry `name` (checked before proposing
// this at all: neither file needed a byte of new data, only a rendering
// addition -- featureLabelPoint() above). Only city names are genuinely new
// bundled data (LOG_MAP_PLACES_URL). ----
var LOG_MAP_PLACE_FONT_PX = 11;
var LOG_MAP_PLACE_FONT = LOG_MAP_PLACE_FONT_PX + 'px system-ui';
// Collision avoidance, operator-requested 2026-09-22 ("only show the names
// when there is enough whitespace around the names to be clean visually").
// A label's own box is its measured text width plus this padding on every
// side -- the padding *is* "enough whitespace": two labels are allowed to
// sit close, just not close enough that their padded boxes touch. Canvas
// text has no built-in hit-testing, so this is a small manual greedy
// placer: sort candidates by priority, place each one only if its box
// doesn't overlap any *already-placed* box, skip it silently otherwise (not
// gone -- panning or zooming to free up its space draws it again next
// render). Every skipped city's dot still draws regardless -- "no room for
// the name" isn't a reason to hide that a station is there at all.
var LOG_MAP_PLACE_LABEL_PAD_PX = 4;
// Cities are left-anchored (text starts just right of the dot it's naming);
// countries/states are centered on their own label point instead
// (operator-requested 2026-09-22: "center the text within its boundary") --
// a centroid is a boundary's own visual middle, so anchoring text there by
// its left edge instead of its center would run it off-center, and for a
// narrow country risk overflowing the boundary it's supposedly labeling.
function labelBox(x, y, textWidth, centered) {
  var halfH = LOG_MAP_PLACE_FONT_PX / 2 + LOG_MAP_PLACE_LABEL_PAD_PX;
  if (centered) {
    var halfW = textWidth / 2 + LOG_MAP_PLACE_LABEL_PAD_PX;
    return { x0: x - halfW, x1: x + halfW, y0: y - halfH, y1: y + halfH };
  }
  return { x0: x - LOG_MAP_PLACE_LABEL_PAD_PX, x1: x + textWidth + LOG_MAP_PLACE_LABEL_PAD_PX, y0: y - halfH, y1: y + halfH };
}
function boxesOverlap(a, b) {
  return a.x0 < b.x1 && a.x1 > b.x0 && a.y0 < b.y1 && a.y1 > b.y0;
}
function drawLogMapPlaces(ctx, w, h, bands, pal) {
  ctx.font = LOG_MAP_PLACE_FONT;
  ctx.textBaseline = 'middle';
  ctx.fillStyle = pal.place;

  // One shared placement pass across all three tiers, not three independent
  // ones -- otherwise a country's name could sit directly on top of a
  // city's with neither aware of the other. Priority order (drawn/placed
  // first, so it wins any collision): cities by their own importance rank
  // (the world's biggest cities are the most useful reference points, so
  // they should win over a country/state name they happen to overlap), then
  // countries and states by polygon area (a bigger region's name is more
  // load-bearing than a small one next to it).
  var placed = [];
  function tryPlace(text, x, y, centered) {
    var width = ctx.measureText(text).width;
    var box = labelBox(x, y, width, centered);
    for (var i = 0; i < placed.length; i++) {
      if (boxesOverlap(box, placed[i])) return false;
    }
    placed.push(box);
    ctx.textAlign = centered ? 'center' : 'left';
    ctx.fillText(text, x, y);
    return true;
  }

  // Cities: rank-gated by zoom, not just an on/off -- SCALERANK 0 is the
  // ~27 largest world cities/capitals (visible from the default zoomed-all-
  // the-way-out view already), rising to every bundled city (rank 8) once
  // zoomed in far enough that showing all 243 at once wouldn't just be a
  // wall of overlapping text even before collision avoidance gets involved.
  // Once the finer 7,342-place tier has finished loading (fetch triggered
  // by zoom alone, see renderLogMap()), it entirely replaces the bundled
  // list rather than merging with it -- it's Natural Earth's own superset
  // of the same source, so drawing both would just double up every major
  // city -- and its own rank range (0-10, versus the bundled tier's 0-8)
  // keeps revealing more as the operator zooms in past where the bundled
  // tier alone would have gone flat.
  var placesSource = logMapPlacesFine || logMapPlaces;
  var maxRank = Math.min(logMapPlacesFine ? 10 : 8, Math.floor(logMapZoom) - 1);
  var cityCandidates = [];
  placesSource.forEach(function (city) {
    if (city.rank > maxRank) return;
    forEachBandOffset(bands, function (band, lonOffset) {
      var p = bandProject(band, city.lat, city.lon, lonOffset, w, h);
      if (p.x < -20 || p.x > w + 20 || p.y < -20 || p.y > h + 20) return;
      cityCandidates.push({ name: city.name, x: p.x, y: p.y, rank: city.rank });
    });
  });
  cityCandidates.sort(function (a, b) { return a.rank - b.rank; });
  cityCandidates.forEach(function (c) {
    ctx.beginPath();
    ctx.arc(c.x, c.y, 2, 0, Math.PI * 2);
    ctx.fill();
    tryPlace(c.name, c.x + 4, c.y);
  });

  // Countries: unconditional while the layer is on, at any zoom -- a
  // country the operator has panned away from simply never lands in any
  // (band, lonOffset) combo tried below, so this doesn't need its own gate.
  var countryCandidates = [];
  logMapCountryLabels.forEach(function (c) {
    forEachBandOffset(bands, function (band, lonOffset) {
      var p = bandProject(band, c.lat, c.lon, lonOffset, w, h);
      if (p.x < 0 || p.x > w || p.y < 0 || p.y > h) return;
      countryCandidates.push({ name: c.name, x: p.x, y: p.y, area: c.area });
    });
  });
  countryCandidates.sort(function (a, b) { return b.area - a.area; });
  countryCandidates.forEach(function (c) { tryPlace(c.name, c.x, c.y, true); });

  // US states: gated to the same zoom threshold their own borders already
  // use (LOG_MAP_STATE_BORDER_ZOOM_MIN) -- labeling a border that isn't
  // drawn yet would be confusing, not helpful, chrome.
  if (logMapZoom >= LOG_MAP_STATE_BORDER_ZOOM_MIN) {
    var stateCandidates = [];
    logMapStateLabels.forEach(function (s) {
      forEachBandOffset(bands, function (band, lonOffset) {
        var p = bandProject(band, s.lat, s.lon, lonOffset, w, h);
        if (p.x < 0 || p.x > w || p.y < 0 || p.y > h) return;
        stateCandidates.push({ name: s.name, x: p.x, y: p.y, area: s.area });
      });
    });
    stateCandidates.sort(function (a, b) { return b.area - a.area; });
    stateCandidates.forEach(function (s) { tryPlace(s.name, s.x, s.y, true); });
  }
}

function subsolarPoint(date) {
  var start = Date.UTC(date.getUTCFullYear(), 0, 1);
  var dayOfYear = Math.floor((date.getTime() - start) / 86400000) + 1;
  var utcHours = date.getUTCHours() + date.getUTCMinutes() / 60 + date.getUTCSeconds() / 3600;
  var decl = 23.45 * Math.sin(toRad(360 / 365 * (284 + dayOfYear)));
  var B = toRad(360 / 365 * (dayOfYear - 81));
  var eqOfTimeMin = 9.87 * Math.sin(2 * B) - 7.53 * Math.cos(B) - 1.5 * Math.sin(B);
  var lon = -(utcHours - 12) * 15 - eqOfTimeMin / 4;
  lon = ((lon + 180) % 360 + 360) % 360 - 180;
  return { lat: decl, lon: lon };
}
function terminatorPoints(sub, n) {
  var latS = toRad(sub.lat);
  var pts = [];
  for (var i = 0; i <= n; i++) {
    var lon = -180 + (360 * i / n);
    var H = toRad(lon - sub.lon);
    var lat = Math.atan(-Math.cos(H) / Math.tan(latS)) * 180 / Math.PI;
    pts.push({ lon: lon, lat: lat });
  }
  return pts;
}
function drawLogMapTerminator(ctx, w, h, bands) {
  var sub = subsolarPoint(new Date());
  var pts = terminatorPoints(sub, 144);
  ctx.strokeStyle = logMapPalette().terminator;
  ctx.lineWidth = 1.5;
  ctx.setLineDash([5, 4]);
  forEachBandOffset(bands, function (band, lonOffset) {
    ctx.beginPath();
    var started = false, prevX = null;
    pts.forEach(function (pt) {
      var p = bandProject(band, pt.lat, pt.lon, lonOffset, w, h);
      if (prevX !== null && Math.abs(p.x - prevX) > w / 2) started = false;
      if (!started) { ctx.moveTo(p.x, p.y); started = true; } else { ctx.lineTo(p.x, p.y); }
      prevX = p.x;
    });
    ctx.stroke();
  });
  ctx.setLineDash([]);
}

// Grid squares/labels deliberately stay primary-band only (no
// computeVerticalBands() involvement) -- both are already gated to
// zoom>=4, where the visible span is at most 45 degrees, so a view that's
// both zoomed in that far *and* reaching a pole is a vanishingly rare
// combination not worth the extra complexity here. The existing
// Math.max(-90,...)/Math.min(90,...) clamps already give the right
// (if incomplete, past a pole) behaviour unchanged.
var LOG_MAP_SQUARE_LON = 2, LOG_MAP_SQUARE_LAT = 1;
var LOG_MAP_GRID_ZOOM_MIN = 4;
function drawLogMapGridSquares(ctx, w, h) {
  if (logMapZoom < LOG_MAP_GRID_ZOOM_MIN) return;
  var s = logMapScale();
  var halfWDeg = (w / 2) / s, halfHDeg = (h / 2) / s;
  var lonMin = logMapCenterLon - halfWDeg, lonMax = logMapCenterLon + halfWDeg;
  var latMin = Math.max(-90, logMapCenterLat - halfHDeg), latMax = Math.min(90, logMapCenterLat + halfHDeg);

  ctx.strokeStyle = logMapPalette().grid;
  ctx.lineWidth = 1;
  ctx.beginPath();
  var lonStart = Math.floor(lonMin / LOG_MAP_SQUARE_LON) * LOG_MAP_SQUARE_LON;
  for (var lon = lonStart; lon <= lonMax; lon += LOG_MAP_SQUARE_LON) {
    var p1 = projectLonLat(lon, latMin, w, h), p2 = projectLonLat(lon, latMax, w, h);
    ctx.moveTo(p1.x, p1.y); ctx.lineTo(p2.x, p2.y);
  }
  var latStart = Math.floor(latMin / LOG_MAP_SQUARE_LAT) * LOG_MAP_SQUARE_LAT;
  for (var lat = latStart; lat <= latMax; lat += LOG_MAP_SQUARE_LAT) {
    var p1 = projectLonLat(lonMin, lat, w, h), p2 = projectLonLat(lonMax, lat, w, h);
    ctx.moveTo(p1.x, p1.y); ctx.lineTo(p2.x, p2.y);
  }
  ctx.stroke();
}
function gridSquareLabel(lon, lat) {
  lon = ((lon + 180) % 360 + 360) % 360 - 180;
  var loShift = lon + 180, laShift = lat + 90;
  var fieldLon = Math.floor(loShift / 20), fieldLat = Math.floor(laShift / 10);
  var squareLon = Math.floor((loShift - fieldLon * 20) / LOG_MAP_SQUARE_LON);
  var squareLat = Math.floor((laShift - fieldLat * 10) / LOG_MAP_SQUARE_LAT);
  return String.fromCharCode(65 + fieldLon) + String.fromCharCode(65 + fieldLat) + squareLon + squareLat;
}
var LOG_MAP_LABEL_FONT_PX = 11.2;
var LOG_MAP_LABEL_FONT = LOG_MAP_LABEL_FONT_PX + 'px ui-monospace, monospace';
var LOG_MAP_LABEL_MAX_AREA_FRAC = 0.6;
var LOG_MAP_LABEL_DENSE_AREA_FRAC = 0.25;
function drawLogMapGridLabels(ctx, w, h) {
  if (logMapZoom < LOG_MAP_GRID_ZOOM_MIN) return;
  var s = logMapScale();
  var halfWDeg = (w / 2) / s, halfHDeg = (h / 2) / s;
  var lonMin = logMapCenterLon - halfWDeg, lonMax = logMapCenterLon + halfWDeg;
  var latMin = Math.max(-90, logMapCenterLat - halfHDeg), latMax = Math.min(90, logMapCenterLat + halfHDeg);

  var squareAreaPx = (LOG_MAP_SQUARE_LON * s) * (LOG_MAP_SQUARE_LAT * s);
  ctx.font = LOG_MAP_LABEL_FONT;
  var textArea = ctx.measureText('AA00').width * LOG_MAP_LABEL_FONT_PX;
  if (textArea >= LOG_MAP_LABEL_MAX_AREA_FRAC * squareAreaPx) return;
  var sparse = textArea >= LOG_MAP_LABEL_DENSE_AREA_FRAC * squareAreaPx;

  ctx.fillStyle = logMapPalette().gridLabel;
  ctx.textBaseline = 'top';
  var lonStart = Math.floor(lonMin / LOG_MAP_SQUARE_LON) * LOG_MAP_SQUARE_LON;
  var latStart = Math.floor(latMin / LOG_MAP_SQUARE_LAT) * LOG_MAP_SQUARE_LAT;
  var li = 0;
  for (var lon = lonStart; lon <= lonMax; lon += LOG_MAP_SQUARE_LON, li++) {
    var lj = 0;
    for (var lat = latStart; lat <= latMax; lat += LOG_MAP_SQUARE_LAT, lj++) {
      if (sparse && (li + lj) % 2 !== 0) continue;
      var p = projectLonLat(lon, lat + LOG_MAP_SQUARE_LAT, w, h);
      ctx.fillText(gridSquareLabel(lon, lat), p.x + 2, p.y + 2);
    }
  }
}

function greatCirclePoints(a, b, n) {
  var la1 = toRad(a.lat), lo1 = toRad(a.lon), la2 = toRad(b.lat), lo2 = toRad(b.lon);
  var dLat = la2 - la1, dLon = lo2 - lo1;
  var h = Math.sin(dLat / 2) ** 2 + Math.cos(la1) * Math.cos(la2) * Math.sin(dLon / 2) ** 2;
  var d = 2 * Math.atan2(Math.sqrt(h), Math.sqrt(1 - h));
  if (d < 1e-9) return [a, b];
  var pts = [];
  for (var i = 0; i <= n; i++) {
    var f = i / n;
    var A = Math.sin((1 - f) * d) / Math.sin(d), B = Math.sin(f * d) / Math.sin(d);
    var x = A * Math.cos(la1) * Math.cos(lo1) + B * Math.cos(la2) * Math.cos(lo2);
    var y = A * Math.cos(la1) * Math.sin(lo1) + B * Math.cos(la2) * Math.sin(lo2);
    var z = A * Math.sin(la1) + B * Math.sin(la2);
    pts.push({ lat: Math.atan2(z, Math.sqrt(x * x + y * y)) * 180 / Math.PI,
               lon: Math.atan2(y, x) * 180 / Math.PI });
  }
  return pts;
}
function drawGreatCirclePath(ctx, w, h, a, b, band, lonOffset) {
  var pts = greatCirclePoints(a, b, 32).map(function (p) { return bandProject(band, p.lat, p.lon, lonOffset, w, h); });
  ctx.beginPath();
  var started = false;
  pts.forEach(function (p, i) {
    if (i > 0 && Math.abs(p.x - pts[i - 1].x) > w / 2) started = false;
    if (!started) { ctx.moveTo(p.x, p.y); started = true; } else { ctx.lineTo(p.x, p.y); }
  });
  ctx.stroke();
}

// ===================== data layers (new: independent of the basemap
// above, one fetch/build function per toolbar toggle) =====================

// ---- QSOs: the log as far back as the time filter shows, read by page as the QSOs tab reads it
// (LogUi.readLogPages()), into map points. Never the whole log unless All time asks for it: each page is a
// request to the main board, which every other reader of the station waits behind, and a long log is hundreds
// of them. A showing reads what was logged since the last one, down to a QSO already held, then carries on
// back from the oldest row read while the filter reaches past it. A read that fails keeps what it has, and
// the next carries on from there. ----
var qsoLocations = [];      // [{call, grid, myGrid, ts, band}], newest first, deduped by grid at render
var qsoHeld = {};           // record id -> true, for every QSO read
var qsoLoadState = 'idle';  // 'idle' | 'loading' | 'loading:N' | 'loading:N/M' | 'done' | 'error'
var qsoBusy = false, qsoAgain = false;
var qsoStarted = false;     // a page has been read
var qsoCursor = '';         // the oldest row read, as the next page's `before`
var qsoOldestMs = null;     // that row's time
var qsoEnd = false;         // the log's oldest QSO is in
var qsoSeen = 0;
var QSO_PAGE = 10;          // rows a read asks for: one request (log_ui.js, LOG_ENTRY_FETCH)
var QSO_PAGES_A_DRAW = 4;   // pages read between drawings of a long read
var QSO_PAGE_GAP_MS = 100;  // between pages, for the station's other readers
function qsoLocationsOf(rows) {
  var locs = [];
  rows.forEach(function (q) {
    qsoHeld[q.id] = true;
    var qGrid = (q.grid || '').toUpperCase(), qMyGrid = (q.my_grid || '').toUpperCase();
    if (qGrid && qMyGrid && gridToLatLon(qGrid) && gridToLatLon(qMyGrid)) {
      locs.push({ call: q.call, grid: qGrid, myGrid: qMyGrid, ts: LogUi.qsoEpochMs(q.date || '', q.time),
                  band: String(q.band || '').toLowerCase() });
    }
    // A logged QSO's grid is at least as good as a decode's, and the QSOs tab may never have listed this one.
    CallInfo.learnGrid(q.call, q.grid);
  });
  return locs;
}
// Whether the time filter shows QSOs older than the oldest read: `windowMs` null is All time.
function qsoReadWanted(end, oldestMs, windowMs, now) {
  if (end) return false;
  if (windowMs == null || oldestMs == null || isNaN(oldestMs)) return true;
  return oldestMs >= now - windowMs;
}
async function loadQsoLocations() {
  if (qsoBusy) { qsoAgain = true; return; }
  qsoBusy = true;
  try {
    do {
      qsoAgain = false;
      if (qsoStarted) {
        var fresh = await LogUi.readLogPages('', '', 0, qsoHeld);
        if (fresh.rows.length) {
          qsoLocations = qsoLocationsOf(fresh.rows).concat(qsoLocations);
          qsoSeen += fresh.rows.length;
          renderLogMap();
        }
      }
      for (var pages = 0; qsoReadWanted(qsoEnd, qsoOldestMs, mapTimeWindowMs, Date.now()); pages++) {
        if (pages) await new Promise(function (r) { setTimeout(r, QSO_PAGE_GAP_MS); });
        var got = await LogUi.readLogPages('', qsoCursor, QSO_PAGE, null);
        qsoStarted = true;
        qsoLocations = qsoLocations.concat(qsoLocationsOf(got.rows));
        qsoSeen += got.rows.length;
        qsoEnd = got.end;
        if (got.rows.length) {
          var last = got.rows[got.rows.length - 1];
          qsoCursor = got.cursor;
          qsoOldestMs = LogUi.qsoEpochMs(last.date || '', last.time);
        }
        qsoLoadState = 'loading:' + qsoSeen + (mapTimeWindowMs == null && got.total != null ? '/' + got.total : '');
        if (pages % QSO_PAGES_A_DRAW === QSO_PAGES_A_DRAW - 1) renderLogMap(); else updateMapNote();
      }
    } while (qsoAgain);
    qsoLoadState = 'done';
  } catch (e) {
    qsoLoadState = 'error';
  } finally {
    qsoBusy = false;
  }
  renderLogMap();
  updateMapNote();
}



// ---- Decodes: every station heard whose grid is known, where the callsign->grid cache says it is
// (localStorage), dated and banded by its newest decode (callinfo.js, heardLast()): read when the tab is shown
// with the layer on, and again as stations are heard while the map is on screen (decodesChanged()). A call the
// cache knows from before heardLast() was kept is dated by the cache and is on no band. No path drawn (unlike
// QSOs): a decode isn't a completed contact, just "heard from roughly here". ----
var decodeLocations = []; // [{call, grid, ts, band}]
function decodeLocationsOf(cache, last) {
  return Object.keys(cache)
    .map(function (call) {
      var entry = cache[call], heard = last[call];
      var band = heard && heard[1] ? khzToBand(heard[1]) : null;
      return { call: call, grid: cacheGridOf(entry).toUpperCase(), ts: heard ? heard[0] : cacheTsOf(entry),
               band: band ? band.name : '' };
    })
    .filter(function (d) { return d.grid && gridToLatLon(d.grid); });
}
function loadDecodeLocations() {
  decodeLocations = decodeLocationsOf(loadCallsignGridCache(), CallInfo.heardLast());
}
function decodesChanged() {
  if (!layerState.decodes || !mapOnScreen()) return;
  loadDecodeLocations();
  renderLogMap();
  updateMapNote();
}

// ---- POTA/SOTA spots (docs/architecture/webapp.md, Tools: online-required; SOTA's is its api-db2
// endpoint), as map pins: a data layer of the map, not a list. ----
var POTA_ACTIVATOR_URL = 'https://api.pota.app/spot/activator';
var SOTA_SPOTS_URL = 'https://api-db2.sota.org.uk/api/spots/50/all/all';
var spotLocations = []; // [{call, grid, lat, lon, program, ref, name, band, ts, points}] -- band is its BANDS entry (bands.js); points only ever set for SOTA
var spotLoadState = 'idle'; // 'idle' | 'loading' | 'done' | 'error'
async function loadSpotLocations() {
  spotLoadState = 'loading';
  updateMapNote();
  var potaRows = [], sotaRows = [], anyOk = false;
  try {
    var pr = await fetch(POTA_ACTIVATOR_URL, { cache: 'no-store' });
    var pj = await pr.json();
    potaRows = pj.map(function (s) {
      var khz = parseFloat(s.frequency);
      return { program: 'POTA', call: s.activator, ref: s.reference, name: s.parkName || s.name,
               band: khzToBand(khz), mode: s.mode, grid: (s.grid6 || s.grid4 || '').toUpperCase(),
               lat: null, lon: null, ts: s.spotTime };
    });
    anyOk = true;
  } catch (e) { /* POTA down this tick -- SOTA half may still be good */ }
  try {
    var sr = await fetch(SOTA_SPOTS_URL, { cache: 'no-store' });
    var sj = await sr.json();
    sotaRows = sj.filter(function (s) { return s.summitCode && s.summitCode !== 'DEPRECATED'; })
      .map(function (s) {
        var khz = s.frequency * 1000;
        return { program: 'SOTA', call: s.activatorCallsign, ref: s.summitCode, name: s.summitName,
                 band: khzToBand(khz), mode: s.mode, grid: null,
                 lat: s.latitude, lon: s.longitude, ts: s.timeStamp, points: s.points };
      });
    anyOk = true;
  } catch (e) { /* SOTA down this tick -- POTA half may still be good */ }
  if (anyOk) {
    var ft8Valid = potaRows.concat(sotaRows).filter(function (r) {
      return r.mode && r.mode.toUpperCase() === 'FT8' &&
             ((r.grid && gridToLatLon(r.grid)) || (r.lat != null && r.lon != null));
    });
    // Field-found 2026-09-22: opportunistic callsign->grid learning from
    // every FT8 spot, regardless of the operator's own active-band filter
    // below -- a spot's callsign+location pairing is just as trustworthy on
    // a band this station doesn't use, so caching shouldn't be narrowed by
    // what's merely relevant to draw. POTA already reports the activator's
    // own grid; SOTA gives real summit coordinates instead, so the summit's
    // grid is computed from those directly.
    ft8Valid.forEach(function (r) {
      var grid = r.grid || (r.lat != null && r.lon != null ? latLonToGrid(r.lat, r.lon) : null);
      if (grid) CallInfo.learnGrid(r.call, grid);
    });
    var inBand = activeBandFilter();
    spotLocations = ft8Valid.filter(function (r) { return r.band && inBand(r.band); });
    spotLoadState = 'done';
  } else {
    spotLoadState = 'error';
  }
  updateMapNote();
  if (layerState.pota !== 'off' || layerState.sota !== 'off') renderLogMap();
}

// ---- POTA/SOTA static locations (operator-requested 2026-09-22): every
// known park/summit, not just currently-active ones, folded into the same
// POTA/SOTA layer as the live spots above -- one toggle, one mental model.
// Both full databases are far too large to bundle or even fetch in one
// shot (measured: POTA US alone is ~1.15 MB stripped for one country; all
// ~172,000 SOTA summits worldwide would be ~13.6 MB) -- loaded
// region-by-region, driven by the current viewport, using each API's own
// natural chunking rather than a tiling scheme invented for this: POTA
// bulk-per-country, SOTA bulk-per-region-within-association. Zoom-gated the
// same way grid squares/state borders are (LOG_MAP_POI_ZOOM_MIN) -- no
// fetching or drawing at world/continent zoom, where the volume would be
// huge and the result too dense to read anyway.
var LOG_MAP_POI_ZOOM_MIN = 3;
// Separate, much tighter gate for the name/ref *text* (LOG_MAP_POI_ZOOM_MIN
// above only gates the dots/triangles themselves) -- operator-requested
// 2026-09-22, after raising LOG_MAP_MAX_ZOOM further: "don't show the
// POTA/SOTA names until at least zoom level 17". Dots stay useful (and
// count-capped by poiMaxVisible below) all the way down to zoom 3; text
// only earns its keep once the operator has zoomed in close enough that a
// crowded region has actually separated out.
var LOG_MAP_POI_LABEL_ZOOM_MIN = 17;
// The target cap on how many in-viewport POTA/SOTA static locations draw at
// once, spread evenly across the viewport via an adaptive grid rather than
// ranked by any single point (see the "Static POTA/SOTA locations" comment
// in renderLogMap() for the full picture, including why distance-from-
// center ranking was tried and rejected first). Was a live toolbar input
// (#mapPoiMaxInput) for one round of on-device tuning; operator settled on
// 40 and asked for the control removed 2026-09-22 ("keep that as a variable
// in code, but not expose the UI to it anymore") -- a plain constant again,
// not dead code, since nothing else in this file's dev-control lifecycle
// (the zoom badge, the cluster-max input before it) has stuck around after
// its tuning round ended. lastPoiCapStats is read-only state the render
// loop writes every frame purely for the note-bar readout -- null whenever
// the POI layer didn't run at all this frame (layer off, or too zoomed out
// to fetch).
var poiMaxVisible = 40;
var lastPoiCapStats = null; // {shown, total} | null
var poiPotaPrograms = {};   // programPrefix -> 'loading' | 'done' | 'error'
var poiPotaParks = [];      // accumulated across every loaded program: [{ref, name, lat, lon}]
var poiSotaAssociations = null; // loaded once: [{associationCode, minLat, maxLat, minLong, maxLong, ...}]
var poiSotaAssocState = 'idle'; // 'idle' | 'loading' | 'done' | 'error'
var poiSotaAssocDetail = {};    // association code -> region list (with each region's own bbox), once loaded
var poiSotaRegions = {};        // "assoc/region" -> 'loading' | 'done' | 'error'
var poiSotaSummits = [];        // accumulated: [{ref, name, lat, lon, points}]

// `b` (always the current view) never wraps; `a` might (a country's own
// box -- see featureBBox()'s own comment). A wrapping box's real span is
// two pieces, [lonMin,180] and [-180,lonMax], so `b` overlaps it if `b`
// reaches into *either* piece, not by the single-range test below.
function bboxesOverlap(a, b) {
  var lonOverlap = a.wraps
    ? (b.lonMax > a.lonMin || b.lonMin < a.lonMax)
    : (a.lonMin < b.lonMax && a.lonMax > b.lonMin);
  return lonOverlap && a.latMin < b.latMax && a.latMax > b.latMin;
}
// null once the current pan has crossed a pole (logMapCenterLat far outside
// [-90,90]) -- a geographic bbox stops meaning one unambiguous thing there,
// and it's a rare enough view to just skip POI fetching in, the same scope
// limit the grid overlay and terminator already accept.
function currentViewBBox(w, h) {
  if (Math.round(logMapCenterLat / 360) !== 0) return null;
  var s = logMapScale();
  var halfWDeg = (w / 2) / s, halfHDeg = (h / 2) / s;
  return {
    lonMin: logMapCenterLon - halfWDeg, lonMax: logMapCenterLon + halfWDeg,
    latMin: Math.max(-90, logMapCenterLat - halfHDeg), latMax: Math.min(90, logMapCenterLat + halfHDeg)
  };
}

async function fetchPotaProgram(prefix) {
  if (poiPotaPrograms[prefix]) return;
  poiPotaPrograms[prefix] = 'loading';
  try {
    var r = await fetch('https://api.pota.app/program/parks/' + encodeURIComponent(prefix), { cache: 'no-store' });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    var rows = await r.json();
    rows.forEach(function (p) {
      if (p.latitude == null || p.longitude == null) return;
      poiPotaParks.push({ ref: p.reference, name: p.name, lat: p.latitude, lon: p.longitude });
    });
    poiPotaPrograms[prefix] = 'done';
  } catch (e) {
    poiPotaPrograms[prefix] = 'error'; // that one country's parks just don't show -- every other program keeps working
  }
  renderLogMap();
}

async function fetchSotaAssociations() {
  if (poiSotaAssocState !== 'idle') return;
  poiSotaAssocState = 'loading';
  try {
    var r = await fetch('https://api-db2.sota.org.uk/api/associations/', { cache: 'no-store' });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    poiSotaAssociations = await r.json();
    poiSotaAssocState = 'done';
  } catch (e) {
    poiSotaAssocState = 'error'; // no SOTA summits at all this session -- POTA parks are unaffected
  }
  renderLogMap();
}

async function fetchSotaAssocDetail(code) {
  if (poiSotaAssocDetail[code]) return;
  poiSotaAssocDetail[code] = 'loading';
  try {
    var r = await fetch('https://api-db2.sota.org.uk/api/associations/' + encodeURIComponent(code), { cache: 'no-store' });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    var detail = await r.json();
    poiSotaAssocDetail[code] = detail.regions || [];
  } catch (e) {
    poiSotaAssocDetail[code] = []; // that one association's summits just don't show
  }
  renderLogMap();
}

async function fetchSotaRegion(assoc, region) {
  var key = assoc + '/' + region;
  if (poiSotaRegions[key]) return;
  poiSotaRegions[key] = 'loading';
  try {
    var r = await fetch('https://api-db2.sota.org.uk/api/regions/' + encodeURIComponent(assoc) + '/' + encodeURIComponent(region), { cache: 'no-store' });
    if (!r.ok) throw new Error('HTTP ' + r.status);
    var detail = await r.json();
    (detail.summits || []).forEach(function (s) {
      if (s.latitude == null || s.longitude == null) return;
      poiSotaSummits.push({ ref: s.summitCode, name: s.name, lat: s.latitude, lon: s.longitude, points: s.points });
    });
    poiSotaRegions[key] = 'done';
  } catch (e) {
    poiSotaRegions[key] = 'error';
  }
  renderLogMap();
}

// Called every render (cheap: every check below is a no-op once a given
// program/association/region has already been requested) rather than only
// on pan/zoom-end, since renderLogMap() already runs on every interaction
// tick and a debounce would just be a second timer duplicating that.
function triggerPoiFetches(w, h) {
  if (logMapZoom < LOG_MAP_POI_ZOOM_MIN) return;
  var view = currentViewBBox(w, h);
  if (!view) return;

  // Each half gated by its own toggle now that POTA and SOTA are
  // independent layers (operator-requested 2026-09-22) -- an operator who
  // only wants SOTA shouldn't pay for POTA's per-country fetches (and vice
  // versa) just because they're both zoomed in far enough. And within a
  // program, this whole (heavy) static-location fetch only runs in 'all'
  // state -- 'spots' mode is deliberately lighter, live activity only, so
  // it must not trigger the same per-country/per-region walk 'all' does.
  if (layerState.pota === 'all') {
    // Which bundled countries overlap the view -> that country's own
    // program. The country's ISO code (CallInfo.countryCode(), which
    // replaces Natural Earth's '-99' and 'CN-TW' placeholders) doubles as
    // POTA's programPrefix for nearly all bundled countries (measured
    // 2026-09-22); a program that does not exist just 404s and silently
    // never loads, same as any other unreachable program.
    logMapCountryBBoxes.forEach(function (c) {
      if (!c.programPrefix || poiPotaPrograms[c.programPrefix]) return;
      if (bboxesOverlap(c, view)) fetchPotaProgram(c.programPrefix);
    });
  }
  if (layerState.sota !== 'all') return;

  // SOTA: associations list first (once, cheap -- every association's own
  // bbox, no summits yet), then overlapping associations' region lists
  // (each region's own bbox), then overlapping regions' actual summits.
  if (poiSotaAssocState === 'idle') { fetchSotaAssociations(); return; }
  if (poiSotaAssocState !== 'done') return;
  poiSotaAssociations.forEach(function (a) {
    var abox = { lonMin: a.minLong, lonMax: a.maxLong, latMin: a.minLat, latMax: a.maxLat };
    if (!bboxesOverlap(abox, view)) return;
    var regions = poiSotaAssocDetail[a.associationCode];
    if (regions === undefined) { fetchSotaAssocDetail(a.associationCode); return; }
    if (regions === 'loading' || !regions.forEach) return;
    regions.forEach(function (rgn) {
      var rbox = { lonMin: rgn.minLong, lonMax: rgn.maxLong, latMin: rgn.minLat, latMax: rgn.maxLat };
      if (!bboxesOverlap(rbox, view)) return;
      fetchSotaRegion(a.associationCode, rgn.regionCode);
    });
  });
}

// ===================== toolbar / layer state =====================

// "Over the last..." recency filter, shared across every layer rather than
// one per layer -- operator-requested 2026-09-22, to cut down a map that's
// otherwise every QSO ever worked, every callsign ever decoded, and every
// currently-active spot all shown at once. null means "All time" (no
// filter, the previous unfiltered behaviour, and the default -- unfiltered
// is the least surprising first view). Persisted the same way themePref
// is (localStorage, applies live even if it fails to persist).
// A location with no known timestamp (a QSO whose ADIF time field failed to
// parse, or a Decodes entry cached by a build before ts existed) is treated
// as "outside every bounded window" rather than "always visible" -- the
// filter's whole point is recency, and an unknown age can't honestly claim
// to be recent; it still shows under "All time", which has no age claim to
// make.
var MAP_TIME_WINDOW_KEY = 'microft8_map_time_window_v1';
// 7 days until the operator chooses: All time reads the whole log from the station (loadQsoLocations()), so
// it is a choice and not where a browser starts. A stored '' is that choice.
var MAP_TIME_WINDOW_DEFAULT_MS = 604800000;
var mapTimeWindowMs = MAP_TIME_WINDOW_DEFAULT_MS;
function loadMapTimeWindow() {
  try {
    var v = localStorage.getItem(MAP_TIME_WINDOW_KEY);
    if (v === '') mapTimeWindowMs = null;
    else if (v) { var n = parseInt(v, 10); if (n > 0) mapTimeWindowMs = n; }
  } catch (e) { /* the default stands */ }
}
function saveMapTimeWindow() {
  try { localStorage.setItem(MAP_TIME_WINDOW_KEY, mapTimeWindowMs == null ? '' : String(mapTimeWindowMs)); }
  catch (e) { /* applies live even if not persisted */ }
}
// Other's number and unit as a length, 0 for none: a whole number of the unit, 1 or more, to a year.
var MAP_TIME_UNITS_MS = [86400000, 3600000, 60000], MAP_TIME_OTHER_MAX_MS = 366 * 86400000;
function mapWindowMsOf(n, unitMs) {
  var count = Math.floor(Number(n)), unit = Number(unitMs);
  if (!(count >= 1) || MAP_TIME_UNITS_MS.indexOf(unit) < 0) return 0;
  return Math.min(count * unit, MAP_TIME_OTHER_MAX_MS);
}
// A length as Other shows it: the largest unit it is a whole number of ("90 minutes", "3 hours", "2 days").
function mapWindowParts(ms) {
  for (var i = 0; i < MAP_TIME_UNITS_MS.length; i++) {
    if (ms >= MAP_TIME_UNITS_MS[i] && ms % MAP_TIME_UNITS_MS[i] === 0) return { n: ms / MAP_TIME_UNITS_MS[i], unitMs: MAP_TIME_UNITS_MS[i] };
  }
  return { n: Math.max(1, Math.round(ms / 60000)), unitMs: 60000 };
}
function withinMapTimeWindow(ts) {
  if (mapTimeWindowMs == null) return true;
  if (ts == null || isNaN(ts)) return false;
  return ts >= Date.now() - mapTimeWindowMs;
}
// ---- "On <band>": one band or all of them, across the same layers the time filter covers (maintainer,
// 2026-12-26: watching where one band is open). Kept as the time window is. A location on no known band shows
// only under all bands. The menu lists the bands the layers that are on hold within the time window, in band
// order, and the chosen one while it is chosen. ----
var MAP_BAND_KEY = 'microft8_map_band_v1';
var mapBand = '';
function loadMapBand() {
  try { mapBand = localStorage.getItem(MAP_BAND_KEY) || ''; } catch (e) { /* all bands */ }
}
function saveMapBand() {
  try { localStorage.setItem(MAP_BAND_KEY, mapBand); } catch (e) { /* applies live even if not persisted */ }
}
function onMapBand(name) { return !mapBand || name === mapBand; }
function spotBandName(r) { return r.band ? r.band.name : ''; }
function inWindowQsos() { return qsoLocations.filter(function (l) { return withinMapTimeWindow(l.ts); }); }
function inWindowDecodes() { return decodeLocations.filter(function (d) { return withinMapTimeWindow(d.ts); }); }
function inWindowSpots() {
  return spotLocations.filter(function (r) {
    // Live spots show in *either* non-off state ('spots' and 'all' both
    // want them) -- only the static-location fetch/render below cares
    // about the distinction between the two.
    return withinMapTimeWindow(parseUtcIso(r.ts)) && (r.program === 'POTA' ? layerState.pota : layerState.sota) !== 'off';
  });
}
function inWindowPskSpots() {
  var state = PskrLive.state();
  return state ? state.spots.filter(function (sp) { return withinMapTimeWindow(sp.t); }) : [];
}
function mapBandsPresent() {
  var seen = {};
  if (mapBand) seen[mapBand] = true;
  if (layerState.qsos) inWindowQsos().forEach(function (l) { if (l.band) seen[l.band] = true; });
  if (layerState.decodes) inWindowDecodes().forEach(function (d) { if (d.band) seen[d.band] = true; });
  if (layerState.psk) inWindowPskSpots().forEach(function (sp) { if (sp.band) seen[sp.band] = true; });
  inWindowSpots().forEach(function (r) { if (r.band) seen[r.band.name] = true; });
  var known = BANDS.map(function (b) { return b.name; }).filter(function (n) { return seen[n]; });
  var other = Object.keys(seen).filter(function (n) { return known.indexOf(n) < 0; }).sort();
  return known.concat(other);
}
function refreshMapBandMenu() {
  var sel = document.getElementById('mapBandSelect');
  if (!sel) return;
  var want = [''].concat(mapBandsPresent());
  var have = Array.prototype.map.call(sel.options, function (o) { return o.value; });
  if (want.join('|') !== have.join('|')) {
    sel.innerHTML = '';
    want.forEach(function (n) {
      var o = document.createElement('option');
      o.value = n;
      o.textContent = n || 'all bands';
      sel.appendChild(o);
    });
  }
  sel.value = mapBand;
}
function visibleQsoLocations() { return inWindowQsos().filter(function (l) { return onMapBand(l.band); }); }
function visibleDecodeLocations() { return inWindowDecodes().filter(function (d) { return onMapBand(d.band); }); }
// One per receiver: its newest spot in the time window (the stored spots are newest first).
function visiblePskReceivers() {
  var state = PskrLive.state(), byRx = {};
  if (!state) return [];
  state.spots.forEach(function (sp) {
    if (byRx[sp.rx] || !withinMapTimeWindow(sp.t) || !onMapBand(sp.band)) return;
    var grid = sp.grid.slice(0, 6), pt = gridToLatLon(grid);
    if (pt) byRx[sp.rx] = { call: sp.rx, grid: grid, pt: pt };
  });
  return Object.keys(byRx).map(function (k) { return byRx[k]; });
}
// Per-program toggle applied here, not at each call site -- both the note
// text and the render pass want "whichever programs are currently on," and
// folding it into the one shared filter keeps that one definition instead
// of two places that could drift.
function visibleSpotLocations() {
  return inWindowSpots().filter(function (r) { return onMapBand(spotBandName(r)); });
}


// Only QSOs is on when the map opens; every other layer starts off
// (operator decision 2026-10-08). Decodes, spots and Places crowd the first
// view, and the spot feeds cost a fetch on cellular, so each waits for its
// own tap.
// pota/sota split from one combined toggle into two, operator-requested
// 2026-09-22, then each given a third state the same day: 'off' -> 'spots'
// (live activations only, cheap) -> 'all' (also every known static
// location, the heavy per-country/per-region fetch) -> back to 'off'.
// 'spots' exists specifically so an operator can see current activity
// without paying for the static-location fetch/render at all.
var layerState = { qsos: true, decodes: false, pota: 'off', sota: 'off', places: false, grid: false, psk: false, queue: false };
function setLayerBtn(id, on) {
  document.getElementById(id).classList.toggle('on', on);
}
// label is the button's own base text ("POTA"/"SOTA"); the state itself
// appends to it so the three states are distinguishable by text, not only
// by color -- a filled pill alone can't tell 'spots' and 'all' apart.
function setPoiLayerBtn(id, label, state) {
  var btn = document.getElementById(id);
  btn.classList.toggle('on', state !== 'off');
  btn.textContent = state === 'off' ? label : label + ': ' + (state === 'spots' ? 'Spots' : 'All');
}
function cyclePoiState(state) {
  return state === 'off' ? 'spots' : state === 'spots' ? 'all' : 'off';
}
function refreshLayerBtns() {
  setLayerBtn('layerQsos', layerState.qsos);
  setLayerBtn('layerDecodes', layerState.decodes);
  setPoiLayerBtn('layerPota', 'POTA', layerState.pota);
  setPoiLayerBtn('layerSota', 'SOTA', layerState.sota);
  setLayerBtn('layerPlaces', layerState.places);
  setLayerBtn('layerGrid', layerState.grid);
  setLayerBtn('layerPsk', layerState.psk);
  setLayerBtn('layerQueue', layerState.queue);
}

function updateMapNote() {
  var note = document.getElementById('mapNote');
  var parts = [];
  if (layerState.qsos) {
    if (qsoLoadState === 'done') {
      var n = uniqueGridCount(visibleQsoLocations());
      parts.push(n + ' QSO grid' + (n === 1 ? '' : 's'));
    } else if (qsoLoadState.indexOf('loading') === 0) parts.push('QSOs: ' + qsoLoadState.replace('loading:', 'loading '));
    else if (qsoLoadState === 'error') parts.push(qsoStarted ? 'QSOs: ' + qsoSeen + ' read, then no reply from the station' : 'QSOs unavailable');
  }
  if (layerState.pota !== 'off' || layerState.sota !== 'off') {
    if (spotLoadState === 'done') {
      var sn = visibleSpotLocations().length;
      parts.push(sn + ' spot' + (sn === 1 ? '' : 's'));
    } else if (spotLoadState === 'loading') parts.push('spots: loading…');
    else if (spotLoadState === 'error') parts.push('spots unavailable');
  }
  // POI cap readout -- reports how many of the in-viewport candidates
  // actually got drawn against poiMaxVisible, so "142 of 1,830 POIs" stays
  // legible feedback about the settled cap even with its tuning control
  // gone, not just a silently-truncated map.
  if (layerState.psk) {
    var pskStatus = PskrLive.status(), pskState = PskrLive.state();
    if (!pskState) parts.push('PSKReporter: no call set');
    else {
      var pn = visiblePskReceivers().length;
      var pskNote = { connecting: 'connecting', offline: 'offline', unreachable: 'unreachable', refused: 'refused' }[pskStatus];
      parts.push(pn + ' station' + (pn === 1 ? '' : 's') + ' heard ' + pskState.call + (pskNote ? ' (PSKReporter ' + pskNote + ')' : ''));
    }
  }
  if (layerState.queue) {
    var qs = queueStations(), qn = qs.filter(function (q) { return !q.pt; }).length;
    parts.push(qs.length ? qs.length + ' queued' + (qn ? ', ' + qn + ' with no grid yet' : '') : 'nothing queued');
  }
  if (lastPoiCapStats) {
    parts.push(lastPoiCapStats.shown + ' of ' + lastPoiCapStats.total + ' POI' + (lastPoiCapStats.total === 1 ? '' : 's'));
  }
  if (logMapZoom >= LOG_MAP_TAP_ZOOM_MIN) parts.push('tap a station for info');
  else if (logMapPins.some(function (p) { return p.call && p.labelBox; })) parts.push('tap a callsign for info');
  note.textContent = parts.join(' · ');
  refreshMapBandMenu();
}
function uniqueGridCount(locs) {
  var seen = {};
  locs.forEach(function (l) { seen[l.grid] = true; });
  return Object.keys(seen).length;
}

// ===================== render =====================
// Draws only while the tab is the one showing: a layer that finishes loading, a spot or the minute's timer
// behind another tab draws nothing, and shown() redraws when the tab comes back.
function renderLogMap() {
  var canvas = document.getElementById('mapCanvas');
  if (!logMapGeo || !mapOnScreen()) return;
  var cssW = canvas.clientWidth, cssH = canvas.clientHeight;
  if (!cssW || !cssH) return;
  var dpr = window.devicePixelRatio || 1;
  canvas.width = cssW * dpr;
  canvas.height = cssH * dpr;
  var ctx = canvas.getContext('2d');
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

  logMapBaseScale = computeLogMapBaseScale(cssW, cssH);
  if (!logMapCenterSet) {
    var own = lastCfg.grid ? gridToLatLon(lastCfg.grid) : null;
    logMapCenterLon = own ? own.lon : 0;
    logMapCenterLat = own ? own.lat : 0;
    logMapCenterSet = true;
  }
  clampLogMapView(cssW, cssH);
  var bands = computeVerticalBands((cssH / 2) / logMapScale());
  // Unconditional on layerState.places (operator-decided 2026-09-22) -- the
  // fetch happens purely off zoom, the same trigger every other zoom-gated
  // reveal on this map uses, regardless of whether Places is currently
  // toggled on; flipping it on later should already have the finer tier
  // warm rather than needing its own fetch at that point.
  if (logMapZoom >= LOG_MAP_PLACES_FINE_ZOOM_MIN && logMapPlacesFineLoadState === 'idle') loadLogMapPlacesFine();

  var pal = logMapPalette();
  drawLogMapBasemap(ctx, cssW, cssH, bands);
  drawLogMapBorders(ctx, cssW, cssH, logMapCountriesGeo, pal.countryBorder, bands);
  if (logMapZoom >= LOG_MAP_STATE_BORDER_ZOOM_MIN) {
    drawLogMapBorders(ctx, cssW, cssH, logMapUsStatesGeo, pal.stateBorder, bands);
  }
  drawLogMapLakes(ctx, cssW, cssH, bands);
  if (layerState.grid) {
    drawLogMapGridSquares(ctx, cssW, cssH);
    drawLogMapGridLabels(ctx, cssW, cssH);
  }
  drawLogMapTerminator(ctx, cssW, cssH, bands);
  if (layerState.places) drawLogMapPlaces(ctx, cssW, cssH, bands, pal);

  logMapPins = [];

  // QSOs: dedupe by grid (one pin/path per unique grid, not per QSO -- a
  // repeat contact with the same station shouldn't multiply the ink), path
  // drawn from the QSO's own my_grid since that can differ QSO to QSO
  // (portable/mobile operation) even though it's usually the operator's
  // current grid.
  // Callsigns beside station dots (the QSOs here, placed after the Queue's below): [{pin, text, x, y}], in the
  // order they are offered room, the newest QSO first.
  var callLabelCandidates = [];
  var visibleQsos = layerState.qsos ? visibleQsoLocations() : [];
  if (visibleQsos.length) {
    var byGrid = {};
    visibleQsos.forEach(function (loc) {
      if (!byGrid[loc.grid]) byGrid[loc.grid] = { grid: loc.grid, myGrid: loc.myGrid, calls: {}, lastCall: loc.call };
      byGrid[loc.grid].calls[loc.call] = true;   // lastCall stays the first seen: the list is newest first
    });
    var uniqueGrids = Object.keys(byGrid).map(function (g) { return byGrid[g]; });

    ctx.strokeStyle = pal.path;
    ctx.lineWidth = 1;
    // The path and the pin below share the same resolved point (b computed
    // once here) so a QSO's line and its dot always end at the same place.
    uniqueGrids.forEach(function (g) {
      var a = gridToLatLon(g.myGrid), b = gridToLatLon(g.grid);
      if (!a || !b) return;
      g._pt = b;
      forEachBandOffset(bands, function (band, lonOffset) { drawGreatCirclePath(ctx, cssW, cssH, a, b, band, lonOffset); });
    });

    ctx.fillStyle = pal.qso;
    uniqueGrids.forEach(function (g) {
      var b = g._pt;
      if (!b) return;
      forEachBandOffset(bands, function (band, lonOffset) {
        var p = bandProject(band, b.lat, b.lon, lonOffset, cssW, cssH);
        if (p.x < -20 || p.x > cssW + 20 || p.y < -20 || p.y > cssH + 20) return;
        ctx.beginPath();
        ctx.arc(p.x, p.y, 3, 0, Math.PI * 2);
        ctx.fill();
        var qsoPin = { x: p.x, y: p.y, call: g.lastCall, grid: g.grid, lat: b.lat, lon: b.lon, source: 'QSO' };
        logMapPins.push(qsoPin);
        callLabelCandidates.push({ pin: qsoPin, text: g.lastCall, x: p.x + 6, y: p.y });
      });
    });
  }

  // Decodes: pins only, no path -- "heard roughly here", not a worked
  // contact. Slightly smaller than a QSO pin so the two are visually
  // distinct even at a glance, not just by (also different) color.
  var visibleDecodes = layerState.decodes ? visibleDecodeLocations() : [];
  if (visibleDecodes.length) {
    ctx.fillStyle = pal.decode;
    var seenGrid = {};
    visibleDecodes.forEach(function (d) { seenGrid[d.grid] = d; }); // last call wins per grid, same dedupe reasoning as QSOs
    Object.keys(seenGrid).forEach(function (grid) {
      var d = seenGrid[grid];
      var b = gridToLatLon(grid);
      if (!b) return;
      forEachBandOffset(bands, function (band, lonOffset) {
        var p = bandProject(band, b.lat, b.lon, lonOffset, cssW, cssH);
        if (p.x < -20 || p.x > cssW + 20 || p.y < -20 || p.y > cssH + 20) return;
        ctx.beginPath();
        ctx.arc(p.x, p.y, 2.5, 0, Math.PI * 2);
        ctx.fill();
        logMapPins.push({ x: p.x, y: p.y, call: d.call, grid: grid, lat: b.lat, lon: b.lon, source: 'Decode' });
      });
    });
  }

  // PSKReporter: stations that reported hearing us (docs/architecture/webapp.md, Who hears me). One per receiver,
  // with a path from our own grid like a QSO's; a diamond, so it reads apart from a QSO's dot by shape too.
  var visiblePsk = layerState.psk ? visiblePskReceivers() : [];
  if (visiblePsk.length) {
    var ownPt = lastCfg.grid ? gridToLatLon(lastCfg.grid) : null;
    if (ownPt) {
      ctx.strokeStyle = pal.pskPath;
      ctx.lineWidth = 1;
      visiblePsk.forEach(function (r) {
        forEachBandOffset(bands, function (band, lonOffset) { drawGreatCirclePath(ctx, cssW, cssH, ownPt, r.pt, band, lonOffset); });
      });
    }
    ctx.fillStyle = pal.psk;
    visiblePsk.forEach(function (r) {
      forEachBandOffset(bands, function (band, lonOffset) {
        var p = bandProject(band, r.pt.lat, r.pt.lon, lonOffset, cssW, cssH);
        if (p.x < -20 || p.x > cssW + 20 || p.y < -20 || p.y > cssH + 20) return;
        ctx.beginPath();
        ctx.moveTo(p.x, p.y - 4); ctx.lineTo(p.x + 4, p.y); ctx.lineTo(p.x, p.y + 4); ctx.lineTo(p.x - 4, p.y);
        ctx.closePath();
        ctx.fill();
        logMapPins.push({ x: p.x, y: p.y, call: r.call, grid: r.grid, lat: r.pt.lat, lon: r.pt.lon, source: 'PSKReporter' });
      });
    });
  }

  // Queue: each queued station whose grid is known, with a path from our own grid and its call beside it. The
  // one the sequencer puts first is drawn larger with a ring, its path heavier. Drawn over the layers above, so
  // the station being worked is never under a decode's dot.
  queueDrawnSig = layerState.queue ? queueSig() : '';
  var visibleQueue = layerState.queue ? queueStations().filter(function (q) { return !!q.pt; }) : [];
  var callLabelPlaced = [];   // the boxes of the callsigns drawn so far: a queued station's always, then what fits
  if (visibleQueue.length) {
    var queueOwn = lastCfg.grid ? gridToLatLon(lastCfg.grid) : null;
    // The lead last, so its dot and label are on top.
    visibleQueue.sort(function (a, b) { return (a.lead ? 1 : 0) - (b.lead ? 1 : 0); });
    ctx.font = 'bold ' + LOG_MAP_PLACE_FONT;
    ctx.textBaseline = 'middle';
    ctx.textAlign = 'left';
    visibleQueue.forEach(function (q) {
      if (queueOwn) {
        ctx.strokeStyle = pal.queuePath;
        ctx.lineWidth = q.lead ? 2.5 : 1;
        forEachBandOffset(bands, function (band, lonOffset) { drawGreatCirclePath(ctx, cssW, cssH, queueOwn, q.pt, band, lonOffset); });
      }
      forEachBandOffset(bands, function (band, lonOffset) {
        var p = bandProject(band, q.pt.lat, q.pt.lon, lonOffset, cssW, cssH);
        if (p.x < -20 || p.x > cssW + 20 || p.y < -20 || p.y > cssH + 20) return;
        var r = q.lead ? 5 : 3.5;
        ctx.fillStyle = pal.queue;
        ctx.beginPath();
        ctx.arc(p.x, p.y, r, 0, Math.PI * 2);
        ctx.fill();
        if (q.lead) {
          ctx.strokeStyle = pal.queue;
          ctx.lineWidth = 1.5;
          ctx.beginPath();
          ctx.arc(p.x, p.y, r + 4, 0, Math.PI * 2);
          ctx.stroke();
        }
        // The call on the map's own ground first, so it reads over a coast, a path or other dots.
        // To the dot's right, or its left where the right would run off the map's edge.
        var tw = ctx.measureText(q.call).width, tgap = r + (q.lead ? 7 : 4);
        var tx = p.x + tgap + tw + 2 > cssW ? p.x - tgap - tw : p.x + tgap;
        ctx.fillStyle = pal.ocean;
        ctx.globalAlpha = 0.8;
        ctx.fillRect(tx - 2, p.y - 7, tw + 4, 14);
        ctx.globalAlpha = 1;
        ctx.fillStyle = pal.queue;
        ctx.fillText(q.call, tx, p.y);
        var queueBox = { x0: tx - 2, x1: tx + tw + 2, y0: p.y - 7, y1: p.y + 7 };
        callLabelPlaced.push(queueBox);
        logMapPins.push({ x: p.x, y: p.y, call: q.call, grid: q.grid, lat: q.pt.lat, lon: q.pt.lon, source: 'Queue', lead: q.lead,
                          labelBox: queueBox });
      });
    });
    ctx.lineWidth = 1;
  }

  // A QSO's callsign beside its dot, where there is room: the newest first, never over a queued station's call
  // or another's already drawn, and never the call the Queue layer already wrote at that dot. A dense log at
  // world zoom shows a few; zooming in shows more. Its box is the pin's labelBox, so the text takes a tap too.
  if (callLabelCandidates.length) {
    ctx.font = LOG_MAP_PLACE_FONT;
    ctx.textBaseline = 'middle';
    ctx.textAlign = 'left';
    var queuedCalls = {};
    visibleQueue.forEach(function (q) { queuedCalls[q.call] = true; });
    callLabelCandidates.forEach(function (c) {
      if (queuedCalls[c.text]) return;
      var cw = ctx.measureText(c.text).width;
      if (c.x + cw + 2 > cssW) c.x = c.pin.x - 6 - cw;   // off the map's right edge: to the dot's left instead
      var box = labelBox(c.x, c.y, cw, false);
      for (var i = 0; i < callLabelPlaced.length; i++) {
        if (boxesOverlap(box, callLabelPlaced[i])) return;
      }
      callLabelPlaced.push(box);
      ctx.fillStyle = pal.ocean;
      ctx.globalAlpha = 0.75;
      ctx.fillRect(c.x - 1, c.y - 6, cw + 2, 12);
      ctx.globalAlpha = 1;
      ctx.fillStyle = pal.qso;
      ctx.fillText(c.text, c.x, c.y);
      c.pin.labelBox = box;
    });
  }

  // Spots: POTA carries a grid; SOTA carries raw lat/lon -- project whichever
  // this spot actually has (loadSpotLocations() already filtered out rows
  // with neither).
  //
  // poiLabelCandidates collects name/ref text for both the live triangles
  // below and the static dots further down, placed in one shared pass after
  // both loops -- see that pass's own comment for why it's collision-checked
  // rather than drawn unconditionally.
  var poiLabelCandidates = [];
  var visibleSpots = visibleSpotLocations(); // already per-program filtered by layerState.pota/sota
  if (visibleSpots.length) {
    ctx.fillStyle = pal.spot;
    visibleSpots.forEach(function (r) {
      // POTA carries a grid; SOTA carries real lat/lon directly.
      var pt = r.grid ? gridToLatLon(r.grid) : (r.lat != null ? { lat: r.lat, lon: r.lon } : null);
      if (!pt) return;
      forEachBandOffset(bands, function (band, lonOffset) {
        var p = bandProject(band, pt.lat, pt.lon, lonOffset, cssW, cssH);
        if (p.x < -20 || p.x > cssW + 20 || p.y < -20 || p.y > cssH + 20) return;
        ctx.beginPath();
        ctx.moveTo(p.x, p.y - 4); ctx.lineTo(p.x + 4, p.y + 3); ctx.lineTo(p.x - 4, p.y + 3);
        ctx.closePath();
        ctx.fill();
        var spotPin = { x: p.x, y: p.y, call: r.call, grid: r.grid, lat: pt.lat, lon: pt.lon,
                         source: r.program, ref: r.ref, name: r.name, band: r.band, ts: r.ts, points: r.points };
        logMapPins.push(spotPin);
        if (r.name && r.ref) poiLabelCandidates.push({ text: r.name + ' (' + r.ref + ')', x: p.x + 6, y: p.y, pin: spotPin });
      });
    });
  }

  // Static POTA/SOTA locations: every known park/summit the viewport has
  // pulled in so far -- skipped for any ref that's currently an active spot
  // (already drawn as the filled triangle above), so a currently-active
  // park/summit never gets two markers at the same point.
  //
  // Real-density problem found live 2026-09-22: POTA's ~13,000 US parks and
  // SOTA's mountain-dense summit lists (New Mexico's alone rendered as a
  // solid green mass even at zoom 8) mean *no* zoom threshold on its own
  // keeps this legible. Three approaches tried and dropped the same day
  // before this one -- see git history on this comment for the full account
  // of each if it matters again: a fixed-size spatial-grid dot cap (one dot
  // per screen cell, silently dropping the rest); marker clustering on top
  // of it (count-labeled circles, adaptive cell size) -- operator: "I don't
  // like it"; then a plain visible-count cap sorted nearest-to-center --
  // operator: "your center clustering of the POIs to show is wrong ...
  // choose ones as even spread across the view as possible". **Settled on
  // an adaptive spatial grid again, but without clustering's circles/counts
  // and without the fixed 14px the map started from**: bucket the
  // viewport into cells and keep one representative POI per cell
  // (first-candidate-wins, same as the very first approach), but size the
  // cell so the resulting occupied-cell count lands at poiMaxVisible --
  // starting from an analytic guess (cell area = viewport area /
  // poiMaxVisible, so a uniform density lands close on the first try) and
  // growing from there (bounded) when real density is uneven enough that
  // the guess still overshoots in a dense sub-region. A grid is what makes
  // "even spread" the natural outcome, not a side effect to engineer for --
  // distance-from-center ranking (the previous round) always biases toward
  // the middle by construction; a grid samples the whole viewport by
  // construction. The cap is still the only *number* the operator tunes;
  // how the cap is spent is this algorithm's job, not a second knob.
  var LOG_MAP_POI_GRID_MAX_GROWTH = 10;
  if ((layerState.pota === 'all' || layerState.sota === 'all') && logMapZoom >= LOG_MAP_POI_ZOOM_MIN) {
    triggerPoiFetches(cssW, cssH);
    var activeRefs = {};
    visibleSpots.forEach(function (r) { activeRefs[r.ref] = true; });

    // totalSeen is identical across every cellPx tried below (it counts
    // every viewport-visible candidate once, before any dedup), so it only
    // needs computing on the first call and is reused for the "N of M"
    // readout rather than a second full scan.
    var poiTotalSeen = null;
    var bucketPoisAtCellPx = function (cellPx) {
      var cells = {}, cellCount = 0, seen = 0;
      var bucketPoi = function (poi, program) {
        if (activeRefs[poi.ref]) return;
        forEachBandOffset(bands, function (band, lonOffset) {
          var p = bandProject(band, poi.lat, poi.lon, lonOffset, cssW, cssH);
          if (p.x < -10 || p.x > cssW + 10 || p.y < -10 || p.y > cssH + 10) return;
          seen++;
          var cellKey = Math.floor(p.x / cellPx) + ',' + Math.floor(p.y / cellPx);
          if (cells[cellKey]) return; // first-candidate-wins -- one representative per cell is what makes the result spread evenly rather than merely counted
          cells[cellKey] = { x: p.x, y: p.y, poi: poi, program: program };
          cellCount++;
        });
      };
      if (layerState.pota === 'all') poiPotaParks.forEach(function (poi) { bucketPoi(poi, 'POTA'); });
      if (layerState.sota === 'all') poiSotaSummits.forEach(function (poi) { bucketPoi(poi, 'SOTA'); });
      if (poiTotalSeen === null) poiTotalSeen = seen;
      return { cells: cells, cellCount: cellCount };
    };

    var poiCellPx = Math.max(8, Math.sqrt((cssW * cssH) / Math.max(1, poiMaxVisible)));
    var poiResult = bucketPoisAtCellPx(poiCellPx);
    var poiGrowSteps = 0;
    while (poiResult.cellCount > poiMaxVisible && poiGrowSteps < LOG_MAP_POI_GRID_MAX_GROWTH) {
      poiCellPx *= 1.5; // gentler than doubling -- the analytic starting guess is usually already close
      poiResult = bucketPoisAtCellPx(poiCellPx);
      poiGrowSteps++;
    }

    ctx.strokeStyle = pal.spot;
    ctx.lineWidth = 1.5;
    Object.keys(poiResult.cells).forEach(function (key) {
      var cell = poiResult.cells[key];
      ctx.beginPath();
      ctx.arc(cell.x, cell.y, 2.5, 0, Math.PI * 2);
      ctx.stroke();
      var poiPin = { x: cell.x, y: cell.y, name: cell.poi.name, lat: cell.poi.lat, lon: cell.poi.lon,
                      source: cell.program, ref: cell.poi.ref, points: cell.poi.points };
      logMapPins.push(poiPin);
      if (cell.poi.name && cell.poi.ref) poiLabelCandidates.push({ text: cell.poi.name + ' (' + cell.poi.ref + ')', x: cell.x + 5, y: cell.y, pin: poiPin });
    });
    lastPoiCapStats = { shown: poiResult.cellCount, total: poiTotalSeen };
  } else {
    lastPoiCapStats = null; // layer off or too zoomed out to fetch at all -- nothing for the readout to report
  }

  // POI labels, operator-requested 2026-09-22 ("if there is enough
  // whitespace ... show the POTA/SOTA name and ID"), gated separately from
  // the dots/triangles themselves at LOG_MAP_POI_LABEL_ZOOM_MIN (17) --
  // "don't show the POTA/SOTA names until at least zoom level 17",
  // operator-tightened the same day after LOG_MAP_MAX_ZOOM was raised
  // further. Below that, dots still draw (LOG_MAP_POI_ZOOM_MIN, much
  // lower) but carry no text -- tap-to-inspect still names one on demand.
  // Same greedy collision-avoidance placer Places uses
  // (labelBox()/boxesOverlap()): a candidate draws only if its padded box
  // clears every label already placed this pass, first-candidate-wins,
  // skipped (not hidden -- the marker itself always draws) rather than
  // truncated when there's no room. Its own placement pass, not merged with
  // drawLogMapPlaces()'s -- that function's `placed` list is local to its
  // own call and runs earlier, so threading it through here for the rare
  // Place/POI overlap isn't worth the coupling.
  //
  // The placed box is stashed on the candidate's own pin (c.pin.labelBox)
  // so handleLogMapTap() can hit-test the text too, not just the dot --
  // operator-requested 2026-09-22 ("is the text related to the poi also
  // clickable? If not, it should be"). Only ever set below when a label
  // actually draws this frame -- every pin is a fresh object built earlier
  // in this same render (logMapPins is reset at the top of renderLogMap()),
  // so a skipped-for-space label simply leaves labelBox undefined rather
  // than needing to be cleared from a stale previous render.
  if (logMapZoom >= LOG_MAP_POI_LABEL_ZOOM_MIN && poiLabelCandidates.length) {
    ctx.font = LOG_MAP_PLACE_FONT;
    ctx.textBaseline = 'middle';
    ctx.textAlign = 'left';
    ctx.fillStyle = pal.spot;
    var poiPlaced = [];
    poiLabelCandidates.forEach(function (c) {
      var width = ctx.measureText(c.text).width;
      var box = labelBox(c.x, c.y, width, false);
      for (var i = 0; i < poiPlaced.length; i++) {
        if (boxesOverlap(box, poiPlaced[i])) return;
      }
      poiPlaced.push(box);
      ctx.fillText(c.text, c.x, c.y);
      if (c.pin) c.pin.labelBox = box;
    });
  }

  var ownPt = lastCfg.grid ? gridToLatLon(lastCfg.grid) : null;
  if (ownPt) {
    forEachBandOffset(bands, function (band, lonOffset) {
      var p = bandProject(band, ownPt.lat, ownPt.lon, lonOffset, cssW, cssH);
      if (p.x < -20 || p.x > cssW + 20 || p.y < -20 || p.y > cssH + 20) return;
      ctx.fillStyle = pal.own;
      ctx.beginPath();
      ctx.arc(p.x, p.y, 5, 0, Math.PI * 2);
      ctx.fill();
    });
  }

  updateMapNote();
}

// ---- tap-to-inspect: a station's pin opens the callsign card every tab opens
// (showCallInfo()); a park or summit with nobody on it has no call, and gets
// a lighter popup: what the pin carries, and its distance and bearing from
// the station's grid. ----
// Official reference page -- POTA/SOTA only, the two programs this map
// actually sources locations from. A SOTA summit code is itself two path
// segments ("W7O/CC-001" == association/summit) -- see callinfo.js's own
// officialLink() for why the "/" can't just be encodeURIComponent'd away
// with the rest of the string (found live 2026-09-22: %2F doesn't route).
function officialPoiLink(program, ref) {
  if (program === 'POTA') return 'https://pota.app/#/park/' + encodeURIComponent(ref);
  if (program === 'SOTA') return 'https://www.sotadata.org.uk/en/summit/' + ref.split('/').map(encodeURIComponent).join('/');
  return '';
}
function showMapPopup(pin) {
  // A real operator callsign (QSO/Decode/an active spot) gets the shared
  // card (operator-requested 2026-09-22: "a common experience any time we
  // select a callsign anywhere in the web app") -- the map's own lighter
  // #mapPopup is only for a static POTA/SOTA location, which has no
  // operator/callsign to show a callsign card *for* at all.
  if (pin.call) {
    // A receiver's own grid from its spot is a reliable pairing for the shared cache (callinfo.js, learnGrid()).
    if (pin.source === 'PSKReporter') CallInfo.learnGrid(pin.call, pin.grid);
    showCallInfo(pin.call);
    return;
  }
  document.getElementById('mapPopupCall').textContent = pin.name || '(unknown)';
  var body = '<div>' + esc(pin.source) + (pin.ref ? ' · ' + esc(pin.ref) : '') +
    (pin.source === 'SOTA' && pin.points != null ? ' · ' + esc(pin.points) + ' pts' : '') + '</div>';
  var distBearing = '';
  if (lastCfg.grid && pin.lat != null && pin.lon != null) {
    var a = gridToLatLon(lastCfg.grid);
    if (a) { var gc = greatCircle(a, { lat: pin.lat, lon: pin.lon }); distBearing = fmtKmBearing(gc.km, gc.bearing); }
  }
  if (distBearing) body += '<div>' + esc(distBearing) + '</div>';
  var link = officialPoiLink(pin.source, pin.ref);
  if (link) body += '<a class=ci-link href="' + esc(link) + '" target=_blank rel=noopener>' +
    esc(pin.source === 'POTA' ? 'View park on POTA' : 'View summit on SOTA') + ' →</a>';
  document.getElementById('mapPopupBody').innerHTML = body;
  document.getElementById('mapPopup').hidden = false;
}
// Tap hit-radius raised 14 -> 22px, operator-reported 2026-09-22 ("we lost
// the ability for the POIs to be clickable to their detail view"). Traced
// this specifically, not just assumed: showMapPopup()/the tap-to-pin match
// itself is unchanged and confirmed still correct with a precisely-aimed
// tap. The even-spread round just above this one is what actually moved --
// POIs used to be dense enough that a near-miss tap still landed within 14px
// of *something*; spread out (by that round's own design), an imprecise tap
// on an isolated dot now often lands on nothing. 22px doesn't change *which*
// pin wins a tap near two candidates (still nearest-within-range), only how
// forgiving "in range" is.
function handleLogMapTap(clientX, clientY) {
  // Zoomed out past LOG_MAP_TAP_ZOOM_MIN the dots are too close to tell apart by a finger, so only a station
  // whose callsign is written beside it takes a tap there: the text says which one it is.
  var named = logMapZoom < LOG_MAP_TAP_ZOOM_MIN;
  var rect = document.getElementById('mapCanvas').getBoundingClientRect();
  var x = clientX - rect.left, y = clientY - rect.top;
  var best = null, bestD = 22;
  logMapPins.forEach(function (p) {
    if (named && !(p.call && p.labelBox)) return;
    var d = Math.hypot(p.x - x, p.y - y);
    if (d < bestD) { bestD = d; best = p; }
  });
  // Fall back to a POI's drawn name/ref label, not just its dot -- operator-
  // requested 2026-09-22 ("is the text related to the poi also clickable?
  // If not, it should be"). A label can sit 5-6px past the dot radius plus
  // its own text width, well outside bestD above, so this is a genuinely
  // separate hit test (a rectangle, not a distance), tried only when the
  // dot search missed -- a dot tap should never be shadowed by a nearby
  // label's box.
  if (!best) {
    logMapPins.forEach(function (p) {
      var box = p.labelBox;
      if (named && !p.call) return;
      // A finger is wider than 11 px text: the box takes a tap LOG_MAP_LABEL_TAP_PAD_PX beyond the text.
      if (box && x >= box.x0 - LOG_MAP_LABEL_TAP_PAD_PX && x <= box.x1 + LOG_MAP_LABEL_TAP_PAD_PX &&
          y >= box.y0 - LOG_MAP_LABEL_TAP_PAD_PX && y <= box.y1 + LOG_MAP_LABEL_TAP_PAD_PX) best = p;
    });
  }
  if (best) showMapPopup(best);
}

// ---- gesture handling: identical to the original Log-tab map (single-
// finger drag pans, two-finger pinch zooms anchored at the pinch midpoint,
// a tap under DRAG_CLAIM_PX inspects a pin). The stopPropagation() calls are
// kept from the original, where a tab gesture competed for touches; they are
// harmless here. ----
//
// Real bug found and fixed 2026-09-22, operator-reported from an actual
// iPhone ("tapping POTA POIs is definitely still not working ... is there a
// difference for a phone tap vs a mouse click?") -- yes, genuinely: touch
// and mouse are two separate handler sets below with their own state, and
// every tap verification up to this point (this session and earlier ones,
// per this row's own "not provable by an agent: real touchscreen" caveats)
// only ever exercised the mouse path, which never fires a single
// intermediate move event for a synthetic click -- so it could never have
// caught what was actually wrong with *movement tracking* on a real finger.
// dragMoved/mouseMoved used to *accumulate* `|dx|+|dy|` across every
// move tick -- that measures total path length, not how far the finger
// actually ended up from where it started. A real touchscreen reports
// several move events even for a finger that never leaves a ~3px spot
// (capacitive sensor noise), and summing that noise tick over tick can
// blow past DRAG_CLAIM_PX (10px) well before the finger has gone anywhere
// -- exactly the class of bug a synthetic mouse click (zero move events,
// so the old accumulator could never even engage) could never surface.
// Fixed by tracking a start point and measuring straight-line displacement
// from it at release time instead of summing per-tick deltas -- correct
// for "did this drag" regardless of how many noisy samples arrived along
// the way.
function initGestures() {
  var canvas = document.getElementById('mapCanvas');
  var DRAG_CLAIM_PX = 10;
  var dragging = false, lastX = 0, lastY = 0, startX = 0, startY = 0;
  var pinchStartDist = 0, pinchStartZoom = 1;

  function touchDist(t1, t2) { return Math.hypot(t2.clientX - t1.clientX, t2.clientY - t1.clientY); }
  function netMoved(x, y) { return Math.hypot(x - startX, y - startY); }
  function panBy(dx, dy, w, h) {
    var s = logMapScale();
    logMapCenterLon -= dx / s;
    logMapCenterLat += dy / s;
    clampLogMapView(w, h);
  }

  canvas.addEventListener('touchstart', function (e) {
    e.stopPropagation();
    if (e.touches.length === 1) {
      dragging = true;
      startX = lastX = e.touches[0].clientX; startY = lastY = e.touches[0].clientY;
    } else if (e.touches.length === 2) {
      dragging = false;
      pinchStartDist = touchDist(e.touches[0], e.touches[1]);
      pinchStartZoom = logMapZoom;
    }
  }, { passive: true });

  canvas.addEventListener('touchmove', function (e) {
    e.stopPropagation();
    e.preventDefault();
    var w = canvas.clientWidth, h = canvas.clientHeight;
    if (e.touches.length === 1 && dragging) {
      var dx = e.touches[0].clientX - lastX, dy = e.touches[0].clientY - lastY;
      lastX = e.touches[0].clientX; lastY = e.touches[0].clientY;
      panBy(dx, dy, w, h);
      renderLogMap();
    } else if (e.touches.length === 2 && pinchStartDist > 0) {
      var d = touchDist(e.touches[0], e.touches[1]);
      var midX = (e.touches[0].clientX + e.touches[1].clientX) / 2;
      var midY = (e.touches[0].clientY + e.touches[1].clientY) / 2;
      logMapZoomAt(midX, midY, pinchStartZoom * (d / pinchStartDist));
      renderLogMap();
    }
  }, { passive: false });

  // A tap cancels the mouse events the browser would make up from it: they land where the finger was, and once the
  // tap has opened a station's card, a backdrop over the whole page, that is the backdrop, which closed the card in
  // the same tap (bench, 2026-12-12). Not passive, so that it can.
  canvas.addEventListener('touchend', function (e) {
    e.stopPropagation();
    if (dragging && e.changedTouches.length === 1 &&
        netMoved(e.changedTouches[0].clientX, e.changedTouches[0].clientY) < DRAG_CLAIM_PX) {
      e.preventDefault();
      handleLogMapTap(e.changedTouches[0].clientX, e.changedTouches[0].clientY);
    }
    dragging = false;
    pinchStartDist = 0;
  }, { passive: false });

  var mouseDown = false;
  canvas.addEventListener('mousedown', function (e) {
    mouseDown = true; startX = lastX = e.clientX; startY = lastY = e.clientY;
  });
  window.addEventListener('mousemove', function (e) {
    if (!mouseDown) return;
    var dx = e.clientX - lastX, dy = e.clientY - lastY;
    lastX = e.clientX; lastY = e.clientY;
    panBy(dx, dy, canvas.clientWidth, canvas.clientHeight);
    renderLogMap();
  });
  window.addEventListener('mouseup', function (e) {
    if (mouseDown && netMoved(e.clientX, e.clientY) < DRAG_CLAIM_PX) handleLogMapTap(e.clientX, e.clientY);
    mouseDown = false;
  });
  canvas.addEventListener('wheel', function (e) {
    e.preventDefault();
    logMapZoomAt(e.clientX, e.clientY, logMapZoom * (e.deltaY < 0 ? 1.2 : 1 / 1.2));
    renderLogMap();
  }, { passive: false });
}

// ===================== where the map opens =====================
// A grid link (a decode row's, the callsign card's) opens the map framed on that grid square: its zoom is fitted
// to the square's own extent, so a 4-character and a 6-character grid are framed with the same margin.
function frameGrid(grid) {
  var bbox = gridToBBox(grid), center = gridToLatLon(grid);
  if (!bbox || !center) return;
  var canvas = document.getElementById('mapCanvas');
  var w = canvas.clientWidth, h = canvas.clientHeight;
  logMapCenterLon = center.lon;
  logMapCenterLat = center.lat;
  logMapCenterSet = true;
  // The square fills about 55% of whichever of the width and the height binds, so what is around it shows.
  var baseScale = computeLogMapBaseScale(w, h);
  var fitFrac = 0.55;
  var zoomForLon = (w * fitFrac) / ((bbox.lonMax - bbox.lonMin) * baseScale);
  var zoomForLat = (h * fitFrac) / ((bbox.latMax - bbox.latMin) * baseScale);
  logMapZoom = Math.min(zoomForLon, zoomForLat);
  clampLogMapView(w, h);
}
// The return from geo.html (the locate button): the phone's position, close in. Whether the station's grid
// should follow it is asked by SettingsUi.handleGeoReturn(), as for Settings' Set from GPS.
function centreOn(lat, lon) {
  if (!isFinite(lat) || !isFinite(lon)) return;
  logMapCenterLon = lon;
  logMapCenterLat = lat;
  logMapCenterSet = true;
  logMapZoom = Math.max(logMapZoom, 12);
}

// PSKReporter's listener is the page's one (tools_ui.js starts it): it listens for the map while the tab shows
// with the layer on, and tells the map when a spot arrives.
function pskWanted() { return mapOnScreen() && layerState.psk; }
function pskChanged() {
  if (!pskWanted()) return;
  renderLogMap();
  updateMapNote();
}

// ---- The Queue layer (docs/architecture/webapp.md, The map): where the stations in Operate's queue are.
// The queue is the page's (op_queue.js, queueMapStations()); a station's place is the callsign-grid cache's.
// It is what is being worked now, so neither "Over the last" nor "On" filters it.
function queueStations() {
  return queueMapStations().map(function (q) {
    var grid = CallInfo.cachedGrid(q.call);
    return { call: q.call, lead: q.lead, grid: grid, pt: grid ? gridToLatLon(grid) : null };
  });
}
// The queue is re-sent every second whether or not it changed (op_queue.js), so the map is redrawn only when
// what it would draw is different: a call, its grid, or which one leads.
var queueDrawnSig = '';
function queueSig() {
  return queueStations().map(function (q) { return q.call + '/' + q.grid + (q.lead ? '*' : ''); }).join(' ');
}
function queueChanged() {
  if (!layerState.queue || !mapOnScreen()) return;
  if (queueSig() === queueDrawnSig) return;
  renderLogMap();
}

// Once, when the file has loaded (page.js, mapShown()): the handlers, the timers and the basemap.
function init() {
  if (window.matchMedia) {
    window.matchMedia('(prefers-color-scheme: dark)').addEventListener('change', function () { renderLogMap(); });
  }

  loadMapTimeWindow();
  // The menu's lengths, or Other: a number and a unit of the operator's own (maintainer, 2026-12-26: the menu
  // steps from 1 hour to 6). A stored length the menu does not list opens as Other.
  var mapTimeSelectEl = document.getElementById('mapTimeSelect');
  var mapTimeOtherEl = document.getElementById('mapTimeOther');
  var mapTimeNEl = document.getElementById('mapTimeN'), mapTimeUnitEl = document.getElementById('mapTimeUnit');
  var listed = mapTimeWindowMs == null ? '' : String(mapTimeWindowMs);
  var isListed = Array.prototype.some.call(mapTimeSelectEl.options, function (o) { return o.value === listed; });
  mapTimeSelectEl.value = isListed ? listed : 'other';
  mapTimeOtherEl.hidden = isListed;
  var asOther = mapWindowParts(isListed && mapTimeWindowMs == null ? MAP_TIME_WINDOW_DEFAULT_MS : mapTimeWindowMs);
  mapTimeNEl.value = asOther.n;
  mapTimeUnitEl.value = String(asOther.unitMs);
  function mapTimeApply(ms) {
    mapTimeWindowMs = ms;
    saveMapTimeWindow();
    if (layerState.qsos) loadQsoLocations();  // a longer window reaches further back in the log
    renderLogMap();
    updateMapNote();
  }
  function mapTimeOtherApply() {
    var ms = mapWindowMsOf(mapTimeNEl.value, mapTimeUnitEl.value);
    if (ms) mapTimeApply(ms);  // an empty or bad number leaves the window as it was
  }
  mapTimeSelectEl.onchange = function () {
    var other = mapTimeSelectEl.value === 'other';
    mapTimeOtherEl.hidden = !other;
    if (!other) { mapTimeApply(mapTimeSelectEl.value ? parseInt(mapTimeSelectEl.value, 10) : null); return; }
    // Other starts from the length in force, so choosing it changes nothing until a number is typed.
    var parts = mapWindowParts(mapTimeWindowMs == null ? MAP_TIME_WINDOW_DEFAULT_MS : mapTimeWindowMs);
    mapTimeNEl.value = parts.n;
    mapTimeUnitEl.value = String(parts.unitMs);
    mapTimeOtherApply();
    mapTimeNEl.focus();
  };
  mapTimeNEl.oninput = mapTimeOtherApply;
  mapTimeUnitEl.onchange = mapTimeOtherApply;

  loadMapBand();
  var mapBandSelectEl = document.getElementById('mapBandSelect');
  refreshMapBandMenu();
  mapBandSelectEl.onchange = function () {
    mapBand = mapBandSelectEl.value;
    saveMapBand();
    renderLogMap();
    updateMapNote();
  };

  document.getElementById('layerQsos').onclick = function () {
    layerState.qsos = !layerState.qsos;
    refreshLayerBtns();
    if (layerState.qsos) loadQsoLocations();
    renderLogMap();
  };
  document.getElementById('layerDecodes').onclick = function () {
    layerState.decodes = !layerState.decodes;
    refreshLayerBtns();
    if (layerState.decodes) loadDecodeLocations(); // cheap, re-read every toggle-on so a fresh Operate session shows up
    renderLogMap();
  };
  // Live spot data itself stays one shared fetch (both feeds are cheap and
  // there's no reason to duplicate the request) -- only the toggle, the
  // render-time filter, and the static-location fetch trigger are actually
  // split per program. Either button can be the one that first triggers it,
  // and either non-off state ('spots' or 'all') wants it loaded.
  document.getElementById('layerPota').onclick = function () {
    layerState.pota = cyclePoiState(layerState.pota);
    refreshLayerBtns();
    if (layerState.pota !== 'off' && spotLoadState === 'idle') loadSpotLocations();
    renderLogMap();
  };
  document.getElementById('layerSota').onclick = function () {
    layerState.sota = cyclePoiState(layerState.sota);
    refreshLayerBtns();
    if (layerState.sota !== 'off' && spotLoadState === 'idle') loadSpotLocations();
    renderLogMap();
  };
  // No load-on-toggle needed -- unlike the three above, Places' data is
  // bundled (operator-chosen 2026-09-22: cheap enough at ~28 KB for the
  // world's major cities, plus country/US-state names already sitting in
  // data the map loads anyway) and fetched once, alongside the rest
  // of the basemap, never lazily. Toggling is pure rendering on/off.
  document.getElementById('layerPlaces').onclick = function () {
    layerState.places = !layerState.places;
    refreshLayerBtns();
    renderLogMap();
  };
  // Also no load-on-toggle -- the grid overlay is pure math (Maidenhead
  // arithmetic on whatever's currently in view), no data to fetch at all.
  document.getElementById('layerGrid').onclick = function () {
    layerState.grid = !layerState.grid;
    refreshLayerBtns();
    renderLogMap();
  };
  // PSKReporter: while the tab shows with the layer on, the page's listener listens for it (pskWanted()), so the
  // map keeps filling. Turning it off stops listening unless a transmission still wants it.
  document.getElementById('layerPsk').onclick = function () {
    layerState.psk = !layerState.psk;
    refreshLayerBtns();
    PskrLive.tick();
    renderLogMap();
    updateMapNote();
  };
  document.getElementById('layerQueue').onclick = function () {
    layerState.queue = !layerState.queue;
    refreshLayerBtns();
    renderLogMap();
  };
  refreshLayerBtns();

  window.addEventListener('resize', function () { renderLogMap(); });
  // The terminator drifts, and what is older than the time window falls off the map as it is watched: every
  // minute, and every slot under a window of an hour or less, where a minute late is a tenth of the window.
  var mapTicks = 0;
  setInterval(function () {
    mapTicks++;
    if (mapTicks % 4 && !(mapTimeWindowMs != null && mapTimeWindowMs <= 3600000)) return;
    renderLogMap();
    updateMapNote();
  }, 15000);

  document.getElementById('mapPopupClose').onclick = function () {
    document.getElementById('mapPopup').hidden = true;
  };
  initGestures();

  // geo_handoff.js leaves for geo.html only once the host answers; the return is app.html#map with ?lat=&lon=,
  // which the hash route hands to shown() as `at`.
  document.getElementById('mapLocateBtn').onclick = function () {
    MicroFT8Geo.handoff(location.origin + location.pathname + '#map', function (t) {
      document.getElementById('mapNote').textContent = t;
    }, 'No internet right now, so your location cannot be read.');
  };

  loadLogMapBasemap(); // draws as soon as the basemap is in; the data layers follow
}

// Each time the tab is shown. `opts`, from a link that opened it (page.js, openMap()): layer 'psk' turns the
// PSKReporter layer on, grid frames that square, at {lat, lon} centres on that point. With none, the map is as
// it was left. The station's grid, unit and theme may have changed while another tab showed, so it is redrawn.
function shown(opts) {
  opts = opts || {};
  if (opts.layer === 'psk' && !layerState.psk) {
    layerState.psk = true;
    refreshLayerBtns();
  }
  if (opts.grid) frameGrid(opts.grid);
  if (opts.at) centreOn(opts.at.lat, opts.at.lon);
  if (layerState.decodes) loadDecodeLocations();
  if (layerState.qsos) loadQsoLocations();
  PskrLive.tick();
  renderLogMap();
  updateMapNote();
}

return {
  init: init, shown: shown, render: renderLogMap, pskWanted: pskWanted, pskChanged: pskChanged,
  decodesChanged: decodesChanged, queueChanged: queueChanged, decodeLocationsOf: decodeLocationsOf, mapWindowMsOf: mapWindowMsOf, mapWindowParts: mapWindowParts,
  band: function () { return mapBand; }, timeWindowMs: function () { return mapTimeWindowMs; },
  visibleDecodes: function () { return visibleDecodeLocations(); }, visibleQsos: function () { return visibleQsoLocations(); },
  // For the browser tests and the site's captures (webapp/tools/site_shots.mjs): whether the basemap is in,
  // where the view is, the layers, and the pins as last drawn.
  drawn: function () { return !!logMapGeo; },
  islands: function () { return { held: logMapIslands.length, drawn: logMapIslandsDrawn }; },
  islandShapes: islandShapes, islandsAtScale: islandsAtScale,
  xy: function (lon, lat) { var c = document.getElementById('mapCanvas'); return projectLonLat(lon, lat, c.clientWidth, c.clientHeight); },
  pins: function () { return logMapPins; },
  view: function () { return { lon: logMapCenterLon, lat: logMapCenterLat, zoom: logMapZoom }; },
  layers: function () { return layerState; },
  qsoLoadState: function () { return qsoLoadState; }, qsoReadWanted: qsoReadWanted
};
})();
